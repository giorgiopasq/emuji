# To revisit

Things that work for now but should be looked at again later. Newest first.

## To test on real hardware
- Controllers: DualSense, 8BitDo, Xbox pads; hot-plug, rumble, Guide button
  pause, two players. (Gamepads are now opened by the core host process.)
- Vsync on a real monitor: tested only with a simulated 60 Hz display.
  Check smoothness on Plasma X11 and Wayland, with the NVIDIA and AMD
  drivers.

## Hardware rendering (0.13)
- PSP was tested only with homebrew demos (pspautotests) on Mesa's software
  renderer, built from current PPSSPP sources: no commercial game, no real
  GPU. Test a real game on the NVIDIA card (GLX path), check frame pacing
  and fast forward at 3×.
- Frames are read back with a synchronous glReadPixels (1440×816 ≈ 4.7 MB a
  frame). Fine on a desktop GPU; pixel buffer objects or dmabuf sharing
  would remove the stall.
- PSP resolution 1×–5× (0.14), default 4×. First report from real hardware
  (0.13): "works but very pixelated", which matches PPSSPP's silent fallback
  to its software renderer (always 480×272) when no OpenGL context could be
  made. 0.14 shows a message with the reason when that happens; find out
  why on the NVIDIA desktop (GLX path).
  Update: it was the AMD laptop (Radeon 890M, GLX works). 3D is sharp; text
  and 2D art were the low-res part: they're textures made for 480x272.
  0.14.1 upscales textures with xBRZ (default 3×, setting "PSP text and 2D
  art"). Check the result on real games; xBRZ makes some fonts rounder.
- Crisis Core (real game, 0.15): menu text is blocky with or without xBRZ
  (the texture probably changes every frame, so PPSSPP doesn't upscale it),
  and the old "medium" sharpening turned the video blur into blocks. 0.15.1:
  sharpening off by default and much gentler (0.3/0.5/0.8), new "Smooth all
  PSP textures" (forces Linear filtering). Check both on the menu.
- 0.16: "Round blocky PSP text" (EPX on k×k squares of the finished frame).
  Tested on a synthetic outlined font and a real 4× 3D frame only; check it
  on Crisis Core's menus. EPX only rounds 45° steps: shallow slopes keep
  small notches. An xBR-style rule would handle them, at more cost. It could
  also serve 2D systems (GB, SNES…) as an optional pixel-art smoother.
- PSP videos are 480×272 recordings. 0.15 sharpens the final picture; it applies to the whole frame, not only to videos. It
  could be limited to moments when a video plays if PPSSPP told us, or
  replaced by a proper upscaler (FSR 1 EASU+RCAS) on a frame captured
  before Emuji's own scaling. Strong also brings out video compression
  blocks.
- Wayland without XWayland uses EGL. The official PPSSPP build initialises
  OpenGL through GLX (GLEW) and fails there; it would need a build with
  `GLEW_EGL=1`, or Vulkan support in Emuji.
- Only OpenGL is offered to cores. Vulkan (better for PS3/RPCS3) is not.
- `Saves/psp` is PPSSPP's memory stick: game saves are folders named by game
  code (that's how the PSP stores them), plus PPSSPP's shader cache and
  NAND folders. Consider moving the cache out of the synced folder.

## Covers: real regional boxes (ScreenScraper)
- libretro-thumbnails often stores another region's scan under a regional
  name: "Pokemon - Versione Rosso Fuoco (Italy)" is the US box (ESRB "E"),
  while "Versione Smeraldo (Italy)" is the real Italian one. Emuji can't
  tell from the name.
- Plan: ScreenScraper (screenscraper.fr, France) as first source, with box
  art by region/language: ask for the UI language's region first (it → eu →
  others), libretro as fallback. Needs Emuji registered as an application
  (developer credentials) and a free user account entered in Settings, for
  usable rate limits. Look up by CRC/serial, which we already compute.
- Custom cover (right click) already covers single games.

## Covers (PSP)
- PSP games are identified by the game code on the disc (UMD_DATA.BIN, or
  DISC_ID in an eboot), then the cover archive is searched. It has box art
  for about 1,800 of 4,200 PSP titles, with regional gaps (Lumines EU has
  none): other editions of the same title are tried.
- PSP `.chd` is not recognised (it would be taken for PS1). CSO v2 blocks
  compressed with LZ4 are not read (only matters for identification).

## Pacing
- High refresh displays (120/144 Hz) and VRR: vsync pacing is used only when
  the display is within 2% of the core rate, otherwise audio is the clock.
  A 120 Hz display could run one core frame every two vblanks.
- One frame of latency is added by the shared-memory handoff; run-ahead or
  frame delay could recover it.

## Core host
- Frames are copied twice (core → shared memory → texture), three times for
  hardware-rendered cores (GPU → readback). See "Hardware rendering".
- Messages from the core host are translated there, so a language change
  applies to the next game. (Until 0.13 they were never translated: the
  lookup used the wrong context.)
- Save states are zlib-compressed on disk since 0.13 (raw ones still load).
  Writing happens on the emulation thread: a big state stalls a few tens of
  milliseconds.

## Game identity
- Same-named games in different folders get "<folder> - <name>" saves, with as
  many folders as it takes to tell them apart; names still alike, or too long,
  get a short mark made from the path (0.37.3).
- The saves follow the game they were made with, by content. A patched copy put
  at the name of the original, with the original kept under a new one, starts
  without saves: they went with the original (0.38).
- `<name>.game` beside the saves says whose they are and wins over the index,
  which is made again from those files when it is missing or damaged (0.38.4).
- The index lives in `Saves/library.json` and is updated at each scan. Two
  copies of the same ROM with different names share a fingerprint; only a
  true rename (old name gone) moves saves.
- Cores that name extra save files their own way (not `<name>.*` or
  `<name>_N.mcd`) are not followed on rename; and two ROMs with the same file
  name in one system still share them, since cores name them after the ROM.
  To solve before any synchronisation.
- Decide how emulator cores are supplied and updated (see the discussion of
  bundling vs. downloading): pending.

## Input
- Two keyboard layouts (Nintendo-style, PlayStation); the system decides
  which one applies. Sega Saturn/Xbox-style layouts are not separate yet.
- Hotkeys (Esc, F11, Ctrl+S/L/R/W/P) are fixed; only game buttons and fast
  forward can be remapped.
- No controller remapping UI yet (pads use the positional SDL mapping).
- Keyboard controls are for player 1 only.

## Fast forward
- Speed is fixed at 4×. Consider making it configurable, or using an
  "as fast as possible" mode.
- Keyboard only. There is no controller binding yet; a natural candidate is
  holding a trigger or the right stick button.
- The sound is time-stretched with SoundTouch (same pitch). At 4× it is
  intelligible but choppy; a higher-quality setting could be offered.

## Cover art
- Covers chosen by the user live in `Saves/<system>/Covers` so they are
  synced. A dedicated `Covers` folder next to Bios/Games/Saves may be
  clearer.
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
- PS1 and PS2 discs are identified by the game code in SYSTEM.CNF (PS1
  0.18.1, PS2 and .chd 0.20). A set is split by the database only once
  psx.dat is cached: on the very first scan it may be grouped by name until
  the next scan. Every scan opens shared-format discs (.cue/.chd/.iso/.cso)
  to tell the system: cache the result by size+mtime if big libraries get
  slow.
- Multi-disc games (0.18): grouped by name, disc control via libretro's
  disk-control interface. Tested only with a fake core; verify with
  SwanStation and real discs (disc swap mid-game, resume on disc 2+).
  Quick saves made per disc before 0.18 are not merged into the group.

## UI
- Appearance: dark (default), light, or follow the system (0.12). "System"
  reads the desktop palette at startup: changing the Plasma colour scheme
  while Emuji runs needs a restart.
- Cover frames per system (Theme.coverRatio): SNES uses the wide US box
  shape because most libretro scans are US; PAL boxes are fitted inside.
- System icons are original line drawings; check them against the real
  consoles' feel without copying their designs.
- PS2 software renderer for videos (pcsx2_fmv_software, our LRPS2 patch):
  tested by the user on Final Fantasy X-2 ("nearly perfect"), then turned on
  for PCSX2's SoftwareRendererFMVHack list too (194 codes, 206 with X-2's
  editions). Only X-2 was tried: a game that also uses the IPU outside
  videos would switch to software then; take it off the list if one does.
- (History) PS2 videos that flicker with hardware rendering: PCSX2 switches to the
  software renderer during videos only (GameDB fix SoftwareRendererFMVHack,
  194 entries); LRPS2 dropped it. Software for the whole game was tried on
  Final Fantasy X-2 and dropped: clean videos, but ghosting (the two fields
  of the picture overlap, also with 8 threads), no fast forward and less
  detail. LRPS2 can already swap renderer while running (GSreopen, used
  when the thread count changes): the switch needs FMV detection in the
  IPU (BDEC/IDEC activity per vsync) and a reopen on the GS thread. Restoring the switch in our LRPS2 build would cover the whole list
  at no cost outside videos. The list doesn't map 1:1 to LRPS2: Final
  Fantasy X is on it and works in hardware, the PAL X-2 isn't and flickers.
- Add games recognises PS1 and PS2 BIOS files (0.27). PS3 / Vita firmware
  when those systems come. Emuji is a QApplication (0.27.1), so on
  KDE the file dialog is Plasma's own (multiple selection); elsewhere Qt
  Quick's fallback picks one file at a time (dropping several works). The
  theme's palette is set for the whole application, so windows of their own
  never mix Emuji's background with the desktop's text colour.
- GameCube / Wii discs packed as .chd are recognised and left out of the
  library, since Dolphin can't read that format. Tell the user to convert
  them to .rvz (dolphin-tool) instead of skipping them silently.
- Icon: an octagonal chip with four pixels inside, in the greens of the
  interface (chosen December 2026, after a play sign in cyan and orange). Check it in the Plasma panel and task switcher.
- Saves window: only for the running game. Loading a save from the library
  (before starting the game) would be handy.
- French, German and Spanish were translated without review by a native
  speaker; have them checked before a public release.
- Qt's own strings (file dialog buttons) need the `qt6-translations-l10n`
  package; it is only suggested by the .deb.
- Keyboard shortcut hints were removed from the context menu because the
  fallback style truncated them; show them properly (e.g. with Actions in
  the KDE style).
- Verify the Breeze look and the native KDE folder dialog on Plasma.
- Changing the saves folder does not migrate existing saves.

## Folders
- Changing the Emuji folder does not move data: the user moves it by hand.
- Setups from before 0.5 (separate games/saves folders) go through onboarding
  again; their old saves are not migrated automatically.
- BIOS folders are ps1, ps2, ps3 (0.5 used psx, pcsx2, rpcs3; they are
  renamed automatically). In phase 4, check where each core actually looks:
  LRPS2, for example, expects `<system>/pcsx2/bios/`. Adapt the system
  directory per core rather than asking the user to nest folders.
- PSP (PPSSPP) needs no BIOS, so it has no Bios subfolder; its support files
  live in `~/.local/share/emuji/system/psp`. Nintendo DS can
  optionally use real firmware with melonDS; not offered yet.

## Emulation
- Nintendo 64 (0.21): mupen64plus-next, GLideN64 on OpenGL, 1280×960.
  Tested with PeterLemon's CPU test ROMs (all PASS at 1280×960); not with a
  game, a controller, Controller/Rumble Pak or save states across sessions
  (the headless determinism check differs, as mupen64plus states aren't
  bit-exact). No resolution setting in View yet (systems.json option).
- GameCube / Wii (0.21): Dolphin libretro (OpenGL, shared GL context, 2×).
  Not tested with a game: no free GameCube/Wii homebrew at hand in the
  sandbox. To check on real hardware: a GameCube and a Wii game, memory
  card and Wii saves under Saves/<system>/User, shader cache link, save
  states, controllers. Wii: every port is a Wii Remote + Nunchuk; games
  that want the remote sideways, a Classic Controller or the pointer need a
  per-game choice (not offered yet), and the pointer is not mapped to the
  mouse. No resolution setting in View yet. Multi-disc GameCube games are
  grouped (m3u) like PS1/PS2, untested.
- **PS Vita and PS3: next, not started.** libretro ports exist (WizzardSK's
  vita3k-libretro and rpcs3-libretro, GPLv2). Decided: no resume point or
  quick saves on these systems (the cores can't save mid-game): hide them and
  ask "did you save in the game?" when closing. Keys (.dkey/.rap,
  .zrif/work.bin) next to the game, never in the repository. Firmware from
  Sony's site.
  Saves and games on one emulated drive: both cores keep installed games,
  caches, firmware and saves on one virtual drive (PS3 dev_hdd0, Vita ux0).
  They can still be kept apart, because saves always sit in their own
  subfolder: PS3 dev_hdd0/home/00000001/savedata/, Vita
  ux0/user/00/savedata/<title ID>/. Proposal (to approve): the drive lives
  in ~/.local/share/emuji/system/<system>/ (not synced: games, caches,
  firmware) and only the savedata folder is a symbolic link to
  Emuji/Saves/ps3 or Emuji/Saves/vita (synced), the same trick as the PS2
  BIOS link. Open points:
  1. If the Emuji folder is not reachable (a sync or drive not mounted), the
     link points nowhere and the game can't save: check it before starting
     and refuse to start with a message (a silently lost save is the worst
     case).
  2. What counts as a save: trophies (PS3 home/00000001/trophy, Vita
     ux0/user/00/trophy) — sync them too? Game data some PS3 games install
     in dev_hdd0/game is not a save (large, can be recreated): stays out.
  3. A sync tool copying the folder while the emulator writes can take a
     half-written save; here saves are folders of several files, so the
     risk is a bit higher than with a single .srm.
  Vita games are installed on first start (stored twice: the .vpk in Games
  and the installed copy).
- Stopping a game waits for the core host on the GUI thread (up to 8 s, then
  SIGKILL), also when switching games. Normal exits take well under a
  second; only a hung host freezes the UI. An asynchronous stop would have
  to keep a restarted game from reading auto.state while the old host still
  writes it.
- PS2 (0.20): paraLLEl PS2 / LRPS2 from emuji-cores, OpenGL renderer, per-game
  memory cards. Tested only up to "no valid BIOS" (no BIOS or game in the
  development sandbox): needs a first real test (BIOS, a DVD game, a CD
  game, .chd, save state, resume, controller with sticks, 2×/4×, a
  multi-disc game). 8× is not offered: 5120×3584 is past the 4096-pixel
  shared frame buffers and a 73 MB readback per frame. Keyboard
  has no analog sticks: a controller is needed for most PS2 games.
  Vulkan and paraLLEl-GS renderers are not offered (OpenGL only).
- Resume (0.19): auto.manifest invalidates the resume point when game files
  change. Renaming a game also changes its paths, so a renamed game starts
  from the beginning once (its saves and memory card are kept). Resume
  points from before 0.19 have no manifest and are not offered either.
- Missing cores come from emuji-cores (0.17), checked by SHA-256; the
  buildbot is no longer used. Downloaded cores are updated (0.23): at start
  Emuji compares each <library>.json with index.json, and an outdated core
  is fetched again before its next game, without asking (zero touches).
  A broken build would reach everyone: test a core before publishing it.
- PS3 / PS Vita firmware (decided): Emuji tries to download it from Sony's
  site; if that fails, it tells the user to put it in Bios/ps3 or Bios/vita.
- Cores are downloaded only when no core is installed: an old distribution
  core (e.g. Ubuntu's mGBA 0.10.2, the 2015 mednafen_psx) still wins over a
  current download. Consider always preferring current downloaded cores.
- The 2015 mednafen_psx core aborts the whole app without a BIOS; process
  isolation of cores (phase 4) would contain such crashes.
- Controllers (DualSense etc.) have not been tested on real hardware yet.
