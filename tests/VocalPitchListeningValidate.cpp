#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

#include <array>
#include <cmath>
#include <iostream>
#include <set>
#include <utility>

namespace
{
    struct Result
    {
        bool valid = false;
        bool accepted = false;
        juce::String error;
    };

    bool validDecision (const juce::String& value)
    {
        return value == "pass" || value == "review" || value == "fail";
    }

    bool verifyRendererContract (const juce::var& manifest,
                                 juce::String& error)
    {
        const auto* root = manifest.getDynamicObject();
        const int protocol = root != nullptr
            ? (int) root->getProperty ("renderer_protocol") : 0;
        if (protocol <= 0)
        {
            error = "Listening manifest has no renderer protocol.";
            return false;
        }
        if (protocol < 6) return true;

        const auto* renderer = root->getProperty ("renderer").getDynamicObject();
        const auto* policies = root->getProperty ("policies").getDynamicObject();
        const auto* metrics = root->getProperty (
            "belt_backend_metrics").getDynamicObject();
        const auto* conservative = policies != nullptr
            ? policies->getProperty ("conservative").getDynamicObject() : nullptr;
        const auto* strong = policies != nullptr
            ? policies->getProperty ("strong").getDynamicObject() : nullptr;
        const auto close = [] (double left, double right)
        {
            return std::isfinite (left) && std::abs (left - right) < 1.0e-9;
        };
        const auto policyMatches = [&close] (
            const juce::DynamicObject* policy, double center,
            double drift, double modulation, double transition)
        {
            return policy != nullptr
                && close ((double) policy->getProperty ("center"), center)
                && close ((double) policy->getProperty ("drift"), drift)
                && close ((double) policy->getProperty ("modulation"), modulation)
                && close ((double) policy->getProperty ("transition"), transition);
        };
        const auto* detector = strong != nullptr
            ? strong->getProperty ("vibrato_detector").getDynamicObject()
            : nullptr;
        if (protocol == 7)
        {
            if (renderer == nullptr
                || ! close ((double) renderer->getProperty (
                        "pitch_analysis_window_ms"), 32.0)
                || ! close ((double) renderer->getProperty (
                        "pitch_interval_ms"), 8.0)
                || (int) renderer->getProperty ("control_block_samples") != 96
                || ! close ((double) renderer->getProperty (
                        "parameter_smoothing_ms"), 22.0)
                || ! close ((double) renderer->getProperty (
                        "protection_crossfade_ms"), 10.0)
                || ! close ((double) renderer->getProperty (
                        "minimum_transition_ms"), 5.0)
                || ! close ((double) renderer->getProperty (
                        "maximum_transition_ms"), 80.0)
                || renderer->getProperty ("target_snap").toString()
                    != "nearest-semitone"
                || ! policyMatches (conservative, 0.35, 0.90, 1.00, 0.50)
                || strong == nullptr
                || ! close ((double) strong->getProperty ("center"), 1.00)
                || ! close ((double) strong->getProperty ("default_drift"), 0.65)
                || ! close ((double) strong->getProperty (
                        "default_modulation"), 0.85)
                || ! close ((double) strong->getProperty ("vibrato_drift"), 0.45)
                || ! close ((double) strong->getProperty (
                        "vibrato_modulation"), 1.00)
                || ! close ((double) strong->getProperty ("transition"), 1.00)
                || detector == nullptr
                || ! close ((double) detector->getProperty (
                        "minimum_duration_seconds"), 0.35)
                || (int) detector->getProperty ("minimum_curve_points") != 24
                || ! close ((double) detector->getProperty (
                        "minimum_residual_rms_semitones"), 0.50)
                || ! close ((double) detector->getProperty (
                        "minimum_periodicity"), 0.60)
                || ! close ((double) detector->getProperty (
                        "minimum_rate_hz"), 4.0)
                || ! close ((double) detector->getProperty (
                        "maximum_rate_hz"), 7.5))
            {
                error = "Renderer protocol 7 contract does not match its audited settings.";
                return false;
            }
            return true;
        }
        const double focusQuality = metrics != nullptr
            ? (double) metrics->getProperty ("focus_quality_ratio") : 0.0;
        const double focusLegacy = metrics != nullptr
            ? (double) metrics->getProperty ("focus_legacy_ratio") : 0.0;
        const double focusReduction = metrics != nullptr
            ? (double) metrics->getProperty ("focus_reduction") : 0.0;
        const double tailQuality = metrics != nullptr
            ? (double) metrics->getProperty ("tail_quality_ratio") : 0.0;
        const double tailLegacy = metrics != nullptr
            ? (double) metrics->getProperty ("tail_legacy_ratio") : 0.0;
        const double tailReduction = metrics != nullptr
            ? (double) metrics->getProperty ("tail_reduction") : 0.0;
        if (protocol != 6 || renderer == nullptr
            || ! close ((double) renderer->getProperty (
                    "pitch_analysis_window_ms"), 120.0)
            || ! close ((double) renderer->getProperty (
                    "pitch_interval_ms"), 30.0)
            || (int) renderer->getProperty ("control_block_samples") != 96
            || ! close ((double) renderer->getProperty (
                    "parameter_smoothing_ms"), 22.0)
            || ! close ((double) renderer->getProperty (
                    "protection_crossfade_ms"), 10.0)
            || ! close ((double) renderer->getProperty (
                    "minimum_transition_ms"), 5.0)
            || ! close ((double) renderer->getProperty (
                    "maximum_transition_ms"), 80.0)
            || renderer->getProperty ("target_snap").toString()
                != "nearest-semitone"
            || ! policyMatches (conservative, 0.35, 0.90, 1.00, 0.50)
            || ! policyMatches (strong, 1.00, 0.45, 0.60, 1.00)
            || metrics == nullptr
            || ! close ((double) metrics->getProperty ("high_band_hz"), 8000.0)
            || ! close ((double) metrics->getProperty (
                    "focus_start_seconds"), 3.55)
            || ! close ((double) metrics->getProperty (
                    "focus_end_seconds"), 4.15)
            || ! close ((double) metrics->getProperty (
                    "tail_start_seconds"), 4.35)
            || ! close ((double) metrics->getProperty (
                    "tail_end_seconds"), 5.05)
            || ! std::isfinite (focusQuality) || focusQuality <= 0.0
            || ! std::isfinite (focusLegacy) || focusLegacy <= 0.0
            || ! std::isfinite (tailQuality) || tailQuality <= 0.0
            || ! std::isfinite (tailLegacy) || tailLegacy <= 0.0
            || ! close (focusReduction, 1.0 - focusQuality / focusLegacy)
            || ! close (tailReduction, 1.0 - tailQuality / tailLegacy)
            || focusReduction < 0.15 || tailReduction < 0.10)
        {
            error = "Renderer protocol 6 contract does not match its audited settings.";
            return false;
        }
        return true;
    }

    Result validateDecisions (const juce::var& manifest, const juce::var& results)
    {
        Result outcome;
        const auto* manifestObject = manifest.getDynamicObject();
        const auto* resultObject = results.getDynamicObject();
        if (manifestObject == nullptr || resultObject == nullptr
            || (int) manifestObject->getProperty ("schema") != 2
            || (int) resultObject->getProperty ("schema") != 2
            || manifestObject->getProperty ("feature").toString()
                != "vocal-pitch-correction"
            || resultObject->getProperty ("feature").toString()
                != "vocal-pitch-correction")
        {
            outcome.error = "Unsupported listening manifest or results schema.";
            return outcome;
        }
        const auto sessionId = manifestObject->getProperty ("session_id").toString();
        if (sessionId.length() != 64 || ! sessionId.containsOnly ("0123456789abcdef")
            || resultObject->getProperty ("sessionId").toString() != sessionId)
        {
            outcome.error = "Listening results do not match this rendered session.";
            return outcome;
        }
        const auto completedAt = resultObject->getProperty ("completedAt").toString();
        if (completedAt.isEmpty()
            || juce::Time::fromISO8601 (completedAt).toMilliseconds() <= 0)
        {
            outcome.error = "Listening results have no valid completion time.";
            return outcome;
        }
        const auto* expected = manifestObject->getProperty ("techniques").getArray();
        const auto* decisions = resultObject->getProperty ("results").getArray();
        if (expected == nullptr || decisions == nullptr || expected->isEmpty()
            || expected->size() > 32 || decisions->size() != expected->size())
        {
            outcome.error = "Listening results do not contain the required techniques.";
            return outcome;
        }

        bool accepted = true;
        int suitableTechniques = 0;
        std::set<juce::String> seen;
        for (const auto& expectedItem : *expected)
        {
            const auto* expectedObject = expectedItem.getDynamicObject();
            if (expectedObject == nullptr)
            {
                outcome.error = "Malformed technique manifest.";
                return outcome;
            }
            const auto technique = expectedObject->getProperty ("technique").toString();
            const auto safety = expectedObject->getProperty ("safety").toString();
            if (technique.isEmpty() || ! seen.insert (technique).second
                || (safety != "suitable" && safety != "review" && safety != "unsuitable"))
            {
                outcome.error = "Invalid or duplicate technique in manifest.";
                return outcome;
            }
            const juce::DynamicObject* match = nullptr;
            for (const auto& decision : *decisions)
                if (const auto* candidate = decision.getDynamicObject();
                    candidate != nullptr
                    && candidate->getProperty ("technique").toString() == technique)
                {
                    if (match != nullptr)
                    {
                        outcome.error = "Duplicate listening decision for " + technique + ".";
                        return outcome;
                    }
                    match = candidate;
                }
            if (match == nullptr || match->getProperty ("safety").toString() != safety)
            {
                outcome.error = "Missing or mismatched listening decision for " + technique + ".";
                return outcome;
            }
            const auto conservative = match->getProperty ("conservative").toString();
            const auto strong = match->getProperty ("strong").toString();
            const auto comments = match->getProperty ("comments").toString();
            if (! validDecision (conservative) || ! validDecision (strong)
                || comments.getNumBytesAsUTF8() > 20000)
            {
                outcome.error = "Invalid decision or oversized comments for " + technique + ".";
                return outcome;
            }
            if (safety == "suitable")
            {
                ++suitableTechniques;
                accepted = accepted && conservative == "pass" && strong == "pass";
            }
        }
        if (suitableTechniques == 0)
        {
            outcome.error = "Listening manifest contains no supported techniques.";
            return outcome;
        }

        const auto* timingExpected = manifestObject->getProperty ("timing_trials").getArray();
        const auto* timingDecisions = resultObject->getProperty ("timingResults").getArray();
        if (timingExpected == nullptr || timingDecisions == nullptr
            || timingExpected->isEmpty() || timingExpected->size() > 16
            || timingDecisions->size() != timingExpected->size())
        {
            outcome.error = "Listening results do not contain the required timing trials.";
            return outcome;
        }
        std::set<juce::String> timingIds;
        for (const auto& expectedItem : *timingExpected)
        {
            const auto* expectedObject = expectedItem.getDynamicObject();
            if (expectedObject == nullptr)
            {
                outcome.error = "Malformed timing-trial manifest.";
                return outcome;
            }
            const auto id = expectedObject->getProperty ("id").toString();
            const auto technique = expectedObject->getProperty ("technique").toString();
            const auto safety = expectedObject->getProperty ("safety").toString();
            if (id.isEmpty() || ! id.containsOnly ("abcdefghijklmnopqrstuvwxyz0123456789-")
                || ! timingIds.insert (id).second || seen.count (technique) != 1
                || safety != "suitable")
            {
                outcome.error = "Invalid timing trial in manifest.";
                return outcome;
            }
            const juce::DynamicObject* match = nullptr;
            for (const auto& decision : *timingDecisions)
                if (const auto* candidate = decision.getDynamicObject();
                    candidate != nullptr && candidate->getProperty ("id").toString() == id)
                {
                    if (match != nullptr)
                    {
                        outcome.error = "Duplicate timing decision for " + id + ".";
                        return outcome;
                    }
                    match = candidate;
                }
            if (match == nullptr
                || match->getProperty ("technique").toString() != technique
                || match->getProperty ("safety").toString() != safety
                || ! validDecision (match->getProperty ("decision").toString())
                || match->getProperty ("comments").toString().getNumBytesAsUTF8() > 20000)
            {
                outcome.error = "Missing or invalid timing decision for " + id + ".";
                return outcome;
            }
            accepted = accepted && match->getProperty ("decision").toString() == "pass";
        }
        outcome.valid = true;
        outcome.accepted = accepted;
        return outcome;
    }

    bool verifyRenderedFiles (const juce::var& manifest, const juce::File& root,
                              juce::String& error)
    {
        const auto* object = manifest.getDynamicObject();
        const auto* files = object != nullptr ? object->getProperty ("files").getArray() : nullptr;
        const auto* techniques = object != nullptr
            ? object->getProperty ("techniques").getArray() : nullptr;
        const auto* timingTrials = object != nullptr
            ? object->getProperty ("timing_trials").getArray() : nullptr;
        if (files == nullptr || files->isEmpty() || files->size() > 100)
        {
            error = "Session manifest has no bounded rendered-file list.";
            return false;
        }
        if (techniques == nullptr || techniques->isEmpty() || techniques->size() > 32
            || timingTrials == nullptr || timingTrials->isEmpty() || timingTrials->size() > 16)
        {
            error = "Session manifest has no bounded evidence definitions.";
            return false;
        }
        std::set<juce::String> expectedEvidence;
        for (const auto& item : *techniques)
        {
            const auto* entry = item.getDynamicObject();
            const auto technique = entry != nullptr
                ? entry->getProperty ("technique").toString() : juce::String();
            if (technique.isEmpty()) { error = "Malformed technique evidence."; return false; }
            for (const auto* role : { "source", "conservative", "strong",
                                      "conservative_stereo", "strong_stereo" })
                expectedEvidence.insert ("pitch|" + technique + "|" + role);
        }
        for (const auto& item : *timingTrials)
        {
            const auto* entry = item.getDynamicObject();
            const auto id = entry != nullptr
                ? entry->getProperty ("id").toString() : juce::String();
            const auto technique = entry != nullptr
                ? entry->getProperty ("technique").toString() : juce::String();
            if (id.isEmpty() || technique.isEmpty())
            {
                error = "Malformed timing evidence.";
                return false;
            }
            expectedEvidence.insert ("timing|" + id + "|" + technique + "|timing_rendered");
            expectedEvidence.insert ("timing|" + id + "|" + technique + "|timing_stereo");
        }
        std::set<juce::String> names;
        for (const auto& item : *files)
        {
            const auto* entry = item.getDynamicObject();
            if (entry == nullptr) { error = "Malformed rendered-file entry."; return false; }
            const auto name = entry->getProperty ("file").toString();
            const auto expectedHash = entry->getProperty ("sha256").toString();
            const auto expectedBytes = (juce::int64) entry->getProperty ("bytes");
            const auto technique = entry->getProperty ("technique").toString();
            const auto trial = entry->getProperty ("trial").toString();
            const auto role = entry->getProperty ("role").toString();
            const auto evidenceKey = trial.isEmpty()
                ? "pitch|" + technique + "|" + role
                : "timing|" + trial + "|" + technique + "|" + role;
            if (name.isEmpty() || juce::File::isAbsolutePath (name)
                || name.containsAnyOf ("/\\")
                || ! names.insert (name).second || expectedHash.length() != 64
                || ! expectedHash.containsOnly ("0123456789abcdef") || expectedBytes <= 0
                || expectedEvidence.erase (evidenceKey) != 1)
            {
                error = "Unsafe or malformed rendered-file entry.";
                return false;
            }
            const auto file = root.getChildFile (name);
            if (! file.existsAsFile() || file.getSize() != expectedBytes
                || juce::SHA256 (file).toHexString() != expectedHash)
            {
                error = "Rendered audio does not match the session manifest: " + name;
                return false;
            }
        }
        if (! expectedEvidence.empty())
        {
            error = "Session manifest is missing required pitch or timing evidence.";
            return false;
        }
        return true;
    }

    bool verifySessionIdentity (const juce::var& manifest, juce::String& error)
    {
        const auto* original = manifest.getDynamicObject();
        if (original == nullptr)
        {
            error = "Malformed session manifest.";
            return false;
        }
        const auto expected = original->getProperty ("session_id").toString();
        auto canonicalManifest = manifest.clone();
        auto* canonicalObject = canonicalManifest.getDynamicObject();
        canonicalObject->removeProperty ("session_id");
        const auto canonical = juce::JSON::toString (canonicalManifest, false);
        const juce::SHA256 actual (
            canonical.toRawUTF8(), (size_t) canonical.getNumBytesAsUTF8());
        if (expected.length() != 64 || expected != actual.toHexString())
        {
            error = "Session manifest identity does not match its contents.";
            return false;
        }
        return true;
    }

    juce::var makeSelfTestManifest()
    {
        juce::var manifest (new juce::DynamicObject());
        auto* object = manifest.getDynamicObject();
        object->setProperty ("schema", 2);
        object->setProperty ("feature", "vocal-pitch-correction");
        object->setProperty ("renderer_protocol", 7);
        object->setProperty ("session_id", juce::String::repeatedString ("a", 64));
        juce::var renderer (new juce::DynamicObject());
        auto* rendererObject = renderer.getDynamicObject();
        rendererObject->setProperty ("pitch_analysis_window_ms", 32.0);
        rendererObject->setProperty ("pitch_interval_ms", 8.0);
        rendererObject->setProperty ("control_block_samples", 96);
        rendererObject->setProperty ("parameter_smoothing_ms", 22.0);
        rendererObject->setProperty ("protection_crossfade_ms", 10.0);
        rendererObject->setProperty ("minimum_transition_ms", 5.0);
        rendererObject->setProperty ("maximum_transition_ms", 80.0);
        rendererObject->setProperty ("target_snap", "nearest-semitone");
        object->setProperty ("renderer", renderer);
        juce::var policies (new juce::DynamicObject());
        juce::var conservative (new juce::DynamicObject());
        conservative.getDynamicObject()->setProperty ("center", 0.35);
        conservative.getDynamicObject()->setProperty ("drift", 0.90);
        conservative.getDynamicObject()->setProperty ("modulation", 1.00);
        conservative.getDynamicObject()->setProperty ("transition", 0.50);
        policies.getDynamicObject()->setProperty ("conservative", conservative);
        juce::var strong (new juce::DynamicObject());
        auto* strongObject = strong.getDynamicObject();
        strongObject->setProperty ("center", 1.00);
        strongObject->setProperty ("default_drift", 0.65);
        strongObject->setProperty ("default_modulation", 0.85);
        strongObject->setProperty ("vibrato_drift", 0.45);
        strongObject->setProperty ("vibrato_modulation", 1.00);
        strongObject->setProperty ("transition", 1.00);
        juce::var detector (new juce::DynamicObject());
        auto* detectorObject = detector.getDynamicObject();
        detectorObject->setProperty ("minimum_duration_seconds", 0.35);
        detectorObject->setProperty ("minimum_curve_points", 24);
        detectorObject->setProperty ("minimum_residual_rms_semitones", 0.50);
        detectorObject->setProperty ("minimum_periodicity", 0.60);
        detectorObject->setProperty ("minimum_rate_hz", 4.0);
        detectorObject->setProperty ("maximum_rate_hz", 7.5);
        strongObject->setProperty ("vibrato_detector", detector);
        policies.getDynamicObject()->setProperty ("strong", strong);
        object->setProperty ("policies", policies);
        juce::Array<juce::var> techniques;
        for (const auto& pair : { std::pair { "straight", "suitable" },
                                  std::pair { "vocal-fry", "unsuitable" } })
        {
            juce::var item (new juce::DynamicObject());
            item.getDynamicObject()->setProperty ("technique", pair.first);
            item.getDynamicObject()->setProperty ("safety", pair.second);
            techniques.add (std::move (item));
        }
        object->setProperty ("techniques", techniques);
        juce::Array<juce::var> timingTrials;
        juce::var trial (new juce::DynamicObject());
        trial.getDynamicObject()->setProperty ("id", "straight-move");
        trial.getDynamicObject()->setProperty ("technique", "straight");
        trial.getDynamicObject()->setProperty ("safety", "suitable");
        timingTrials.add (std::move (trial));
        object->setProperty ("timing_trials", timingTrials);
        return manifest;
    }

    juce::var makeSelfTestResults (const juce::String& strongDecision,
                                   const juce::String& timingDecision = "pass")
    {
        juce::var results (new juce::DynamicObject());
        auto* object = results.getDynamicObject();
        object->setProperty ("schema", 2);
        object->setProperty ("feature", "vocal-pitch-correction");
        object->setProperty ("sessionId", juce::String::repeatedString ("a", 64));
        object->setProperty ("completedAt", "2026-08-09T12:00:00.000Z");
        juce::Array<juce::var> decisions;
        for (const auto& values : {
                 std::array<juce::String, 4> { "straight", "suitable", "pass", strongDecision },
                 std::array<juce::String, 4> { "vocal-fry", "unsuitable", "fail", "review" } })
        {
            juce::var item (new juce::DynamicObject());
            auto* decision = item.getDynamicObject();
            decision->setProperty ("technique", values[0]);
            decision->setProperty ("safety", values[1]);
            decision->setProperty ("conservative", values[2]);
            decision->setProperty ("strong", values[3]);
            decision->setProperty ("comments", "self-test");
            decisions.add (std::move (item));
        }
        object->setProperty ("results", decisions);
        juce::Array<juce::var> timingResults;
        juce::var timing (new juce::DynamicObject());
        auto* timingObject = timing.getDynamicObject();
        timingObject->setProperty ("id", "straight-move");
        timingObject->setProperty ("technique", "straight");
        timingObject->setProperty ("safety", "suitable");
        timingObject->setProperty ("decision", timingDecision);
        timingObject->setProperty ("comments", "self-test");
        timingResults.add (std::move (timing));
        object->setProperty ("timingResults", timingResults);
        return results;
    }
}

int main (int argc, char** argv)
{
    if (argc > 1 && juce::String::fromUTF8 (argv[1]) == "--self-test")
    {
        const auto manifest = makeSelfTestManifest();
        const auto accepted = validateDecisions (manifest, makeSelfTestResults ("pass"));
        const auto unresolved = validateDecisions (manifest, makeSelfTestResults ("review"));
        const auto timingUnresolved = validateDecisions (
            manifest, makeSelfTestResults ("pass", "review"));
        auto mismatched = makeSelfTestResults ("pass");
        mismatched.getDynamicObject()->setProperty ("sessionId", juce::String::repeatedString ("b", 64));
        const auto rejected = validateDecisions (manifest, mismatched);
        juce::String rendererError;
        const bool rendererAccepted = verifyRendererContract (
            manifest, rendererError);
        auto wrongRenderer = manifest.clone();
        wrongRenderer.getDynamicObject()->getProperty ("renderer")
            .getDynamicObject()->setProperty ("pitch_analysis_window_ms", 120.0);
        const bool rendererRejected = ! verifyRendererContract (
            wrongRenderer, rendererError);
        auto wrongDetector = manifest.clone();
        wrongDetector.getDynamicObject()->getProperty ("policies")
            .getDynamicObject()->getProperty ("strong")
            .getDynamicObject()->getProperty ("vibrato_detector")
            .getDynamicObject()->setProperty ("minimum_periodicity", 0.0);
        const bool detectorRejected = ! verifyRendererContract (
            wrongDetector, rendererError);
        if (! accepted.valid || ! accepted.accepted || ! unresolved.valid || unresolved.accepted
            || ! timingUnresolved.valid || timingUnresolved.accepted || rejected.valid
            || ! rendererAccepted || ! rendererRejected || ! detectorRejected)
            return 1;
        std::cout << "Vocal listening result validator self-test passed.\n";
        return 0;
    }
    if (argc > 1 && juce::String::fromUTF8 (argv[1]) == "--verify-session")
    {
        const juce::File manifestFile = argc > 2
            ? juce::File (juce::String::fromUTF8 (argv[2]))
            : juce::File (DISHSOAP_VOCAL_AUDITION_DIR)
                .getChildFile ("session-manifest.json");
        if (! manifestFile.existsAsFile())
        {
            std::cerr << "Missing session manifest.\n";
            return 2;
        }
        const auto manifest = juce::JSON::parse (manifestFile);
        juce::String error;
        if (! verifyRendererContract (manifest, error)
            || ! verifySessionIdentity (manifest, error)
            || ! verifyRenderedFiles (manifest, manifestFile.getParentDirectory(), error))
        {
            std::cerr << error << '\n';
            return 4;
        }
        std::cout << "Vocal listening session manifest and rendered audio are intact.\n";
        return 0;
    }
    if (argc < 2)
    {
        std::cerr << "Usage: VocalPitchListeningValidate <results.json> [session-manifest.json]\n";
        return 2;
    }
    const juce::File resultsFile (juce::String::fromUTF8 (argv[1]));
    const juce::File manifestFile = argc > 2
        ? juce::File (juce::String::fromUTF8 (argv[2]))
        : juce::File (DISHSOAP_VOCAL_AUDITION_DIR).getChildFile ("session-manifest.json");
    if (! resultsFile.existsAsFile() || ! manifestFile.existsAsFile())
    {
        std::cerr << "Missing listening results or session manifest.\n";
        return 2;
    }
    const auto manifest = juce::JSON::parse (manifestFile);
    const auto results = juce::JSON::parse (resultsFile);
    juce::String fileError;
    if (! verifyRendererContract (manifest, fileError)
        || ! verifySessionIdentity (manifest, fileError))
    {
        std::cerr << fileError << '\n';
        return 4;
    }
    const auto decision = validateDecisions (manifest, results);
    if (! decision.valid)
    {
        std::cerr << decision.error << '\n';
        return 3;
    }
    if (! verifyRenderedFiles (manifest, manifestFile.getParentDirectory(), fileError))
    {
        std::cerr << fileError << '\n';
        return 4;
    }
    if (! decision.accepted)
    {
        std::cerr << "Listening session is complete but supported pitch/timing corrections still contain Review/Fail decisions.\n";
        return 5;
    }
    std::cout << "Vocal pitch/timing human listening gate passed for this exact rendered session.\n";
    return 0;
}
