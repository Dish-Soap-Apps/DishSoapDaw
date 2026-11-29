# Current Dish Soap artwork

The Dish Soap DAW logo: the Dish Soap Software bottle in Deep Purple (`#5B34D6`)
with a cyan cap and a white waveform where the label would be. It is flat: solid
colors, no gradients or shading. Adopted 2026-11-28. The full logo set (SVG
sources, one-color versions, lockups and the brand guide) lives in the separate
`Dish Soap Branding` folder (`products/daw/` and `logo/README.md`); the files
here are copies of those, unchanged.

Embedded in the app by CMake (`src/app/CMakeLists.txt`) and hash-guarded in
`cmake/Packaging.cmake` and `THIRD_PARTY_NOTICES.md`:

- `DishSoapMark.png` — the mark, 1024 × 1024, transparent (`png/mark-1024.png`).
  Used for app icons (JUCE fits it into the Mac/Windows icon canvases), the
  Linux AppImage icon, the splash screen, and the About/Welcome headers. For
  anything drawn at 48 px or larger.
- `DishSoapMarkSmall.svg` — the small cut (`mark-small.svg`): a chunkier drawing
  of the same bottle with a wider body, fatter cap, bigger waveform and no
  bubbles. Used for the Menu button on the left rail, which is 26 px. Use it for
  anything 32 px or smaller.
- `DishSoapWordmark.png` — "dish soap / DAW" in white Fredoka with a purple
  outline, 3000 × 1141, transparent. The outline keeps it readable on both the
  graphite and paper themes. Used on the splash screen.

Not embedded (README only):

- `ReadmeLockupLight.png` / `ReadmeLockupDark.png` — bottle plus name
  (`png/lockup-horizontal-light.png` / `-dark.png`), for the repository README
  on light and dark GitHub themes.

Preserve transparency and aspect ratio. Don't recolor the bottle or add effects
to it, and don't squeeze the wide wordmark into icon slots. Replacing any
embedded file means updating its hash in both `cmake/Packaging.cmake` and
`THIRD_PARTY_NOTICES.md` in the same change.

Earlier artwork is in git history and in the branding folder's `archive/`: the
waveform soap drop (2026-11-08, `drop-logo-2026-11/`) and the purple/cyan **ds**
artwork (2026-09-16, `daw-ds-artwork-2026-09/`).
