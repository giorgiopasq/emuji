# To revisit

Things that work for now but should be looked at again later. Newest first.

## Input
- Hotkeys (Esc, F11, Ctrl+S/L/R/W/P) are fixed; only game buttons and fast
  forward can be remapped.
- No controller remapping UI yet (pads use the positional SDL mapping).
- Keyboard controls are for player 1 only.

## Fast forward
- Speed is fixed at 4×. Consider making it configurable, or using an
  "as fast as possible" mode.
- Keyboard only. There is no controller binding yet; a natural candidate is
  holding a trigger or the right stick button.
- The sound plays sped up (higher pitch), like a tape. Time-stretching
  (same pitch) could be an option.

## Cover art
- Sources are fetched from `raw.githubusercontent.com` (GitHub, US-hosted).
  Consider `thumbnails.libretro.com` as the primary source, with GitHub as a
  fallback. It could not be tested from the development sandbox.
- "Pokemon - Versione Rossa.gb" got the US box art. Check whether
  libretro-thumbnails has Italian art, and whether region preference should
  follow the UI language.
- Identification by CRC32 is implemented but only the name and header-code
  paths have been tested; verify with real dumps (and NES files with/without
  iNES header).
- Nintendo DS covers were missing for large or trimmed dumps (fixed in 0.4.0
  via the header game code). Verify on a real library.
- Disc images (PS1) are matched by name only. Redump identification by
  serial would be more reliable.

## UI
- Keyboard shortcut hints were removed from the context menu because the
  fallback style truncated them; show them properly (e.g. with Actions in
  the KDE style).
- Verify the Breeze look and the native KDE folder dialog on Plasma.
- Changing the saves folder does not migrate existing saves.

## Emulation
- Ubuntu 24.04 `libretro-*` cores are old: mGBA 0.10.2 fails jsmolka's ARM
  test 235; the 2015 mednafen_psx core aborts the whole app without a BIOS.
  Automatic download of current cores is planned (phase 2), and process
  isolation of cores (phase 4) would contain such crashes.
- Nintendo DS and PlayStation have not been tested with a real game yet.
- Controllers (DualSense etc.) have not been tested on real hardware yet.
