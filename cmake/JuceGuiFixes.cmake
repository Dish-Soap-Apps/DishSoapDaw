# Local GUI fixes for the pinned JUCE 8.0.13 sources. Keep these
# replacements explicit and fail closed when upgrading JUCE: never silently
# ship without them, and never rewrite an unfamiliar upstream implementation.
# Native regression targets: DishSoapAccessibilitySmoke and DishSoapNativeEditorSmoke.
function(dishsoap_patch_juce_literal path before after)
    file(READ "${path}" contents)
    string(FIND "${contents}" "${after}" already_patched)
    if(NOT already_patched EQUAL -1)
        return()
    endif()
    string(FIND "${contents}" "${before}" original)
    if(original EQUAL -1)
        message(FATAL_ERROR "JUCE GUI patch no longer matches ${path}; review the upstream change")
    endif()
    string(REPLACE "${before}" "${after}" contents "${contents}")
    file(WRITE "${path}" "${contents}")
endfunction()

# getAreaCoveredBy() returns unscaled peer units. Compare in component-local
# units instead so visible right/bottom controls are not filtered out at >100%.
dishsoap_patch_juce_literal(
    "${juce_SOURCE_DIR}/modules/juce_gui_basics/accessibility/juce_AccessibilityHandler.cpp"
    "peer->getAreaCoveredBy (comp).getIntersection (peer->getComponent().getLocalBounds())"
    "peer->getComponent().getLocalArea (&comp, comp.getLocalBounds()).getIntersection (peer->getComponent().getLocalBounds())")

# kdialog save dialogs: when the suggested file does not exist yet but its
# folder does, JUCE passed only the folder, so Export and a first Save opened
# with an empty Name field. kdialog takes a path to a new file and fills in
# its name; open dialogs keep starting in the folder.
dishsoap_patch_juce_literal(
    "${juce_SOURCE_DIR}/modules/juce_gui_basics/native/juce_FileChooser_linux.cpp"
    "        else if (owner.startingFile.getParentDirectory().exists())\n        {\n            startPath = owner.startingFile.getParentDirectory();\n        }"
    "        else if (owner.startingFile.getParentDirectory().exists())\n        {\n            startPath = isSave ? owner.startingFile : owner.startingFile.getParentDirectory();\n        }")

# Cocoa accessibility speaks native screen points; JUCE getScreenBounds() and
# text interfaces speak logical (interface-zoomed) coordinates. Convert at the
# boundary, in both directions, using JUCE's existing screen conversion helper.
set(dishsoap_mac_accessibility "${juce_SOURCE_DIR}/modules/juce_gui_basics/native/accessibility/juce_Accessibility_mac.mm")
dishsoap_patch_juce_literal("${dishsoap_mac_accessibility}"
    "handler->getChildAt (roundToIntPoint (flippedScreenPoint (point)))"
    "handler->getChildAt (detail::ScalingHelpers::unscaledScreenPosToScaled (roundToIntPoint (flippedScreenPoint (point))))")
dishsoap_patch_juce_literal("${dishsoap_mac_accessibility}"
    "makeCGRect (handler->getComponent().getScreenBounds())"
    "makeCGRect (detail::ScalingHelpers::scaledScreenPosToUnscaled (handler->getComponent().getScreenBounds()))")
dishsoap_patch_juce_literal("${dishsoap_mac_accessibility}"
    "auto screenPoint = roundToIntPoint (flippedScreenPoint (position));"
    "auto screenPoint = detail::ScalingHelpers::unscaledScreenPosToScaled (roundToIntPoint (flippedScreenPoint (position)));"
)
dishsoap_patch_juce_literal("${dishsoap_mac_accessibility}"
    "makeCGRect (textInterface->getTextBounds (nsRangeToJuce (range)).getBounds())"
    "makeCGRect (detail::ScalingHelpers::scaledScreenPosToUnscaled (textInterface->getTextBounds (nsRangeToJuce (range)).getBounds()))")
unset(dishsoap_mac_accessibility)

# NSView frame notifications are in unscaled peer coordinates once attached.
# Feeding those straight back into logical component bounds creates an endless
# AU editor resize feedback loop whenever interface scale differs from 100%.
# Before a peer exists the view's natural size is already in component units.
dishsoap_patch_juce_literal(
    "${juce_SOURCE_DIR}/modules/juce_gui_extra/native/juce_NSViewComponent_mac.mm"
    "setBounds (Rectangle<int> ((int) r.size.width, (int) r.size.height));"
    "const auto scale = getPeer() != nullptr ? (double) getPeer()->getComponent().getDesktopScaleFactor() : 1.0;\n        setBounds (Rectangle<int> (roundToInt (r.size.width / scale), roundToInt (r.size.height / scale)));")

# Constraint-based AU editors need their own native layout coordinates, not
# direct resizing into the interface-scaled peer. Preserve dynamic AU sizes.
file(READ "${CMAKE_CURRENT_LIST_DIR}/juce/AudioUnitViewHost.inc" dishsoap_au_view_host)
string(STRIP "${dishsoap_au_view_host}" dishsoap_au_view_host)
dishsoap_patch_juce_literal(
    "${juce_SOURCE_DIR}/modules/juce_audio_processors/format_types/juce_AudioUnitPluginFormat.mm"
    "struct AutoResizingNSViewComponent final : public ViewComponentBaseClass,\n                                               private AsyncUpdater\n    {\n        void childBoundsChanged (Component*) override  { triggerAsyncUpdate(); }\n        void handleAsyncUpdate() override              { resizeToFitView(); }\n    };"
    "${dishsoap_au_view_host}")
unset(dishsoap_au_view_host)

include("${CMAKE_CURRENT_LIST_DIR}/JuceGenericEditorFixes.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/JuceDragDropFixes.cmake")
