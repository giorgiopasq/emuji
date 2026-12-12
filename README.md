# Emuji

A desktop-first emulation frontend for Linux, aiming at the experience of
OpenEmu on the Mac: drop a game, play it, close the window, and pick up exactly
where you left off. One curated emulator per system, controllers that just
work, nothing to configure.

KDE first (Qt 6 / Qt Quick, Breeze look on Plasma), works on X11 and Wayland.

> Status: **prototype (phase 1)**. The game list is provisional: it shows the
> games found in your folder. The real library, with game identification and
> cover art, comes in phase 2.

## First run

1. **Language**: Italian or English. The system language is preselected, and
   switching applies immediately.
2. **Folders**: choose between two setups:
   - **one folder for everything**: `<folder>` holds your games (in any
     subfolder), `<folder>/BIOS` holds the BIOS files and `<folder>/Saves`
     holds the saves. Sync one folder and you have everything everywhere.
   - **separate folders**: games (and `BIOS`) in one folder, saves in
     another.

Cover art download is on by default and can be turned off on the same page.

You can change both later from **Settings**. Moving the saves folder does not
move existing saves.

## How it works

Emuji loads [libretro](https://www.libretro.com/) cores **inside the app**
(it does not launch RetroArch). It provides everything around them itself:
video, audio, controllers, saves.

- **Video**: the frame is drawn aspect-correct with sharp pixels.
- **Audio**: SDL3 with dynamic rate control. Audio is the master clock.
- **Controllers**: SDL3. DualSense, DualShock, Xbox, 8BitDo and Switch Pro
  pads are mapped by button *position*. Hot-plug is supported, and so is
  rumble. The **PS / Xbox / Home** button opens the pause menu.
- **Saves**: battery saves are written automatically every few seconds. On
  quit (window close, logout, `SIGTERM`), the game is suspended to
  `auto.state` and resumed on the next launch. Quick saves come with a
  screenshot.

## Systems

| System | Core (first found wins) | Status |
|---|---|---|
| Game Boy / Color | mgba, gambatte, sameboy | ✅ tested |
| Game Boy Advance | mgba | ✅ tested |
| NES | mesen, nestopia, fceumm | ✅ tested |
| SNES | snes9x, bsnes | ✅ tested |
| Nintendo DS | melondsds, melonds, desmume | ⚠️ wired, not yet tested with a game |
| PlayStation | swanstation, mednafen_psx, pcsx_rearmed | ⚠️ needs BIOS, not yet tested with a game |
| PSP, PS2, PS3 | ppsspp, pcsx2, rpcs3 | ⏳ phase 4 (hardware rendering) |

The table lives in `data/systems.json`.

Cores are searched in these places, in order:

1. `$EMUJI_CORE_DIR`
2. `~/.local/share/emuji/cores`
3. the system libretro directories (`/usr/lib/x86_64-linux-gnu/libretro`, …)

> The cores packaged by Ubuntu 24.04 (`libretro-*`) are **old**. For example,
> mGBA 0.10.2 fails an ARM pipeline test that current mGBA passes. For real
> use, put current builds in `~/.local/share/emuji/cores`. Fetching them
> automatically is on the roadmap.

## Cover art

Each game is identified first by the CRC32 of its file (cartridges; disc
images are skipped), then by the game code in the header (GBA and Nintendo DS,
which also works for trimmed dumps), checked against the No-Intro and Redump DATs of
[libretro-database](https://github.com/libretro/libretro-database). If the
hash is unknown, Emuji falls back to the file name: a region written in the
name wins, otherwise Italy/Europe releases come first.

The box art comes from
[libretro-thumbnails](https://github.com/libretro-thumbnails). Both sources are
read from `raw.githubusercontent.com`; nothing about your games is sent
anywhere, apart from the cover file names being requested.

Covers, official titles and the downloaded DATs are cached in
`~/.cache/emuji`. DATs are refreshed every 30 days. Games without a cover are
retried after 7 days.

## Data layout

```
<games folder>/            your games, any subfolder
<games folder>/BIOS/       BIOS / firmware (e.g. scph5501.bin for PlayStation)
<saves folder>/saves/<system>/           battery saves (.srm)
<saves folder>/states/<system>/<game>/   auto.state (resume), slot1.state + .png
~/.local/share/emuji/cores/              optional user cores (not synced)
~/.config/emuji/emuji.conf               settings
~/.cache/emuji/                          covers and game databases (re-downloadable)
```

The saves folder is `<games folder>/Saves` in the one-folder setup.

## Keys

| Action | Keyboard | Controller |
|---|---|---|
| D-pad | Arrow keys | D-pad / left stick |
| A / B / X / Y | Z / X / S / A | right / bottom / top / left |
| L / R, L2 / R2, L3 / R3 | Q / W, 1 / 2, 3 / 4 | shoulders, triggers, stick clicks |
| Start / Select | Enter / Backspace | Start / Select |
| Fast forward (hold, 4×, sound sped up) | Space | — |
| Pause menu | Esc | PS / Xbox / Home |
| Quick save / load | Ctrl+S / Ctrl+L | — |
| Reset | Ctrl+R | — |
| Fullscreen | F11 | — |
| Close game | Ctrl+W | — |

Game buttons and fast forward can be remapped in **Settings → Keyboard
controls** (if a key is taken, the two actions swap). Esc and F11 are
reserved.

The menu bar (Game, View, Settings) stays available while playing; it is
hidden in full screen. Opening any menu pauses the game.

Right-click on the game for the context menu (pause, quick save/load, restart,
full screen, integer scaling, smooth pixels, settings, close). Right-click on a
game in the list to play it, play it from the start, or show it in its folder.

On the Nintendo DS, you tap the lower screen with the mouse.

## Build (TUXEDO OS / Ubuntu 24.04 / Debian)

```sh
sudo apt install cmake ninja-build g++ git qt6-base-dev qt6-declarative-dev qt6-tools-dev zlib1g-dev \
  libudev-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libdbus-1-dev
# plus, to run: qml6-module-qtquick-controls qml6-module-qtquick-dialogs qml6-module-qtquick-layouts
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
(cd build && cpack -G DEB)            # -> build/emuji_0.4.0_amd64.deb
```

SDL3 is not packaged on Ubuntu 24.04, so it is fetched and linked
statically. To use a system SDL3 instead, pass `-DEMUJI_SYSTEM_SDL3=ON`.

### Headless check

```sh
emuji --selftest game.sfc -n 600 -o frame.png
```

This runs the game for 600 frames without a window, writes the last frame,
and checks that restoring a save state is deterministic.

## Notes

Known rough edges and ideas to revisit are tracked in [docs/TODO.md](docs/TODO.md).

## Translations

English is the source language; Italian lives in `i18n/emuji_it.ts`. After
changing UI strings:

```sh
cmake --build build --target update_translations
```

Then translate the new entries (Qt Linguist, or edit the XML).

## Roadmap

1. **Prototype** (this): core in-app, controllers, audio, saves, resume.
2. **Library**: import by drag and drop or a watched folder, game
   identification by hash, cover art, per-system grid, automatic core
   download.
3. **OpenEmu polish**: save-state browser, controller remapping, shaders
   (librashader), integer scaling toggle, per-game settings.
4. **Hardware rendering** (OpenGL/Vulkan via Qt RHI): PSP, PS2, PS3, PS1
   upscaling; **cores in a separate process**, so that a crashing emulator
   cannot take the app down.

## License

GPL-3.0-or-later. `third_party/libretro/libretro.h` is MIT-licensed.
