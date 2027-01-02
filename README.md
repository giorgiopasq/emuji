# Emuji

A desktop-first emulation frontend for Linux, aiming at the experience of
OpenEmu on the Mac: drop a game, play it, close the window, and pick up exactly
where you left off. One curated emulator per system, controllers that just
work, nothing to configure.

KDE first (Qt 6 / Qt Quick, Breeze look on Plasma), works on X11 and Wayland.

**Website and downloads: [emuji.org](https://emuji.org)**

![The library](docs/screenshots/library.png)

| In game | Pause menu |
|---|---|
| ![A game running](docs/screenshots/in-game.png) | ![The pause menu over the game](docs/screenshots/pause-menu.png) |

The games in the pictures are all free, by independent authors: 2048 (Sanqui),
Anguna (Nathan Tolbert), Libbet and the Magic Floor and Thwaite (Damian
Yerrick), Nova the Squirrel (NovaSquirrel), Shock Lobster (Dave VanEe), Tobu
Tobu Girl (Tangram Games), uCity (AntonioND). Emuji comes with no games.

> Status: **public beta**. Tested with real games: Game Boy, Game Boy Color,
> Game Boy Advance, NES, Nintendo DS, PlayStation, PSP, PS2 and, still
> experimental, Nintendo 3DS, PS3 and PS Vita. Nintendo 64, GameCube and Wii
> [need testers](https://github.com/giorgiopasq/emuji/issues/new/choose);
> Super Nintendo has just moved to another emulator and is being tested again.
> Only Sony and Nintendo systems are planned, on purpose.
>
> Tested so far on few computers: [reports from yours](https://github.com/giorgiopasq/emuji/issues/new/choose)
> (other GPUs, laptops, handhelds, Wayland or X11) are the most useful help.
> See [CONTRIBUTING.md](CONTRIBUTING.md) for pull requests.
> Emuji is free, with no ads: you can support it on [Liberapay](https://liberapay.com/giorgiopasq) (recurring) or [Ko-fi](https://ko-fi.com/giorgiopasq) (one-time).

## Download

From [Releases](https://github.com/giorgiopasq/emuji/releases) (beta):

- **Linux**, one of:
  - **Flatpak**, any distribution with Flatpak (Steam Deck included):
    `Emuji-<version>-x86_64.flatpak`, installed with
    `flatpak install --user ./Emuji-<version>-x86_64.flatpak`;
  - **AppImage**, any recent distribution (glibc 2.39 or newer):
    `Emuji-<version>-x86_64.AppImage`, made executable and opened;
  - **Ubuntu 24.04, Debian, TUXEDO OS, Kubuntu...**: `emuji_<version>_amd64.deb`,
    `sudo apt install ./emuji_<version>_amd64.deb`;
  - **Fedora**: `emuji-<version>-1.x86_64.rpm`, `sudo dnf install ./emuji-<version>-1.x86_64.rpm`;
  - **openSUSE Tumbleweed**: `emuji-<version>-1.opensuse.x86_64.rpm`,
    `sudo zypper install --allow-unsigned-rpm ./emuji-<version>-1.opensuse.x86_64.rpm`.
- **Windows** 10 and 11 (64 bit): `Emuji-<version>-windows-x64-setup.exe`,
  the installer: Emuji goes in your user's programs (no administrator rights
  needed; "for all users" puts it in Program Files), in the Start menu and,
  if you like, on the desktop. Installing a newer version over it updates it;
  uninstalling (Settings, Apps) removes only the program: games, saves, BIOS
  and settings stay. Or `Emuji-<version>-windows-x64.zip`, the portable
  version: unpack it anywhere and open `Emuji.exe`. Not signed yet: Windows
  SmartScreen may ask for confirmation (More info, Run anyway).
- **Mac** with Apple Silicon (M1 or later), macOS 14 or newer:
  `Emuji-<version>-macos-arm64.dmg`; drag Emuji to Applications. Not signed
  by Apple: the first time macOS refuses to open it; go to System Settings,
  Privacy & Security, and choose Open Anyway.

**On a computer with an ARM processor** the files are others:

- Linux (Raspberry Pi 5, Snapdragon laptops, Asahi...): the same five, with
  `aarch64` in the name instead of `x86_64` (`arm64` for the `.deb`);
- Windows on ARM (Snapdragon): `Emuji-<version>-windows-arm64-setup.exe` or
  `Emuji-<version>-windows-arm64.zip`.

Emuji downloads the emulators itself, the first time a system is used.

**With a controller**: the d-pad (or left stick) moves through the library,
settings and menus, A / Cross confirms, B / Circle goes back, L1 / R1 jump
between areas. In a game the PS / Xbox / Home button (or Select + Start)
opens the pause menu. In full screen (console mode) the sidebar also has
Quit.
Linux is the main platform; on Windows and macOS it is the same Emuji. ARM
is new and was tried on few real computers.

## First run

1. **Language**: Italian, English, French, German or Spanish. The system
   language is preselected, and switching applies immediately.
2. **Emuji folder**: choose where it goes (default: your home). If the
   folder you pick is already an Emuji folder (it is named `Emuji`, or it
   holds `Games` and `Saves`), Emuji uses it as is.

   The folder looks like this:

   ```
   Emuji/
     Bios/      console firmware, one folder per emulator that needs it:
       ps1/       PlayStation (scph5501.bin, …)
       ps2/       PlayStation 2
       ps3/       PlayStation 3
     Games/     your games, subfolders are fine
     Saves/     saves and quick saves
   ```

   Not in a folder that a cloud service syncs: games take a lot of space, and
   shader caches and the like change all the time. For the saves there is
   Settings, Sync.

   To put it elsewhere later: Settings, Library and folders, **Move…**. It
   takes everything along, to another disk too.

Cover art download is on by default, and can be turned off on the same page
or from the Settings menu.

## How it works

Emuji runs [libretro](https://www.libretro.com/) cores itself (it does not
use or launch RetroArch) and provides everything around them: video, audio,
controllers and saves.

- **Separate process**: each game runs in a *core host*, the same `emuji`
  binary started with `--core-host`. The app sends commands, keyboard state
  and vsync ticks over a socket, and reads frames from shared memory. If an
  emulator crashes, the app shows a message and goes back to the library.
- **Vsync**: when the screen's refresh rate is within 2% of the core's frame
  rate (60 Hz for most consoles), the core runs one frame per displayed
  frame. The audio is resampled by the small difference. Otherwise, during
  fast forward, or when the window is not being drawn, audio is the clock.
- **Hardware rendering** (OpenGL; Vulkan for PS3 and PS Vita): for OpenGL,
  the core host gives the emulator a context of its own, with no window. On X11 and XWayland
  it is a GLX context on the GPU that drives the screen (the official
  PPSSPP build needs GLX); without X it is a headless EGL context that
  prefers a real GPU over Mesa's software renderer. The core draws into a
  framebuffer owned by Emuji, which is read back into the shared memory.
  `EMUJI_GL=glx|egl` forces one. If no context can be made, the core falls
  back to its own software renderer (PPSSPP: 480×272) and Emuji says so on
  screen, with the reason.
- **Text, menus, painted backgrounds and videos** (PlayStation, PSP): 3D is drawn
  at several times the console's resolution, they can't be. In the finished
  frame each of their pixels is an exact square; 3D never makes such squares.
  `shaders/drawn.frag` finds them and draws them again following their edges:
  smooth backgrounds, sharp letters, 3D left as it is. Working on the finished
  frame there are no seams between the tiles of a background, and nothing comes
  in from the game's other images. `screen_test` measures it.
  PlayStation drawings that a game stretches or turns aren't on that grid any
  more: the same kernel follows them inside SwanStation, as they are drawn (our
  "Edge" texture filter, a patch in emuji-cores), outlines included.
- **No menu bar**: as in Heroic, everything is in the window itself. The
  sidebar has the app's icon on top, then Library, Recently played,
  Settings and Quit, then the systems. The settings page (Ctrl+,) has General, Library and
  folders, Saves (export, import, sync), Controls (with the list of
  shortcuts), Accessibility (text size, high contrast, reduce motion, the
  desktop's font instead of Outfit; all applied at once) and About. In a game, Esc opens the pause menu; the rest is
  shortcuts. The first-run setup appears only the first time.

- **Video**: every console has one look, chosen by Emuji: sharp even pixels on
  something like its own screen for the older ones (`shaders/screen.frag`), for
  the others a resolution picked by the screen, the graphics card and how the
  game really ran on this computer (`src/core/Picture.h`). Nothing to set.
- **Audio**: SDL3 with dynamic rate control. Audio is the master clock.
- **Controllers**: SDL3. DualSense, DualShock, Xbox, 8BitDo and Switch Pro
  pads are mapped by button *position*. Hot-plug is supported, and so is
  rumble. The **PS / Xbox / Home** button opens the pause menu.
- **Your saves elsewhere** (Settings, Saves): export and import everything in
  one zip that opens without Emuji too, or keep the same saves on all your
  computers through any WebDAV space (Nextcloud, kDrive, a NAS). Emuji takes
  the latest ones before a game and sends yours after it. It asks only when a
  game went on on two computers. Only https, or http inside the house; the
  password is in the system's password store (KWallet, GNOME Keyring, Windows'
  Credential Manager, the Mac's Keychain). Where there is none, Emuji says so before you connect: it
  is then in a file beside the settings, not encrypted, readable only by you.
- **Previous saves** (right click on a game): the last ten times you played, to
  go back to. Whatever an import or the sync replaces is among them.
- **Saves**: battery saves are written automatically every few seconds. On
  quit (window close, logout, `SIGTERM`), the game is suspended to
  `auto.state`. The next time you open it, Emuji asks whether to resume or
  start over, with a picture of where you left (Settings → General: ask,
  always resume, always start over). Quick saves come with a screenshot.

## Systems

| System | Core (first found wins) | Status |
|---|---|---|
| Game Boy / Color | mgba, gambatte, sameboy | ✅ tested |
| Game Boy Advance | mgba | ✅ tested |
| NES | mesen, nestopia, fceumm | ✅ tested |
| SNES | bsnes | ⚠️ not yet tested with commercial games since bsnes replaced Snes9x (0.37.0) |
| Nintendo 64 | mupen64plus_next (GLideN64) | ⚠️ [needs testers](https://github.com/giorgiopasq/emuji/issues/new/choose): tried with homebrew test ROMs only; OpenGL, 1280×960 |
| Nintendo DS | melondsds, melonds, desmume | ✅ tested with the DS-era Pokémon games |
| Nintendo 3DS | azahar | 🧪 experimental, tried for a few minutes with the 3DS-era Pokémon games; OpenGL, 2×; large top screen with the touch screen beside it; decrypted dumps only (encrypted ones are named as such); built without keys |
| GameCube, Wii | dolphin | ⚠️ [needs testers](https://github.com/giorgiopasq/emuji/issues/new/choose): not yet tried with a game; OpenGL, 2× (1280×1056) |
| PlayStation | swanstation, mednafen_psx, pcsx_rearmed | ✅ tested with many games; high resolution; starts without a BIOS (OpenBIOS), a few games need it |
| PSP | ppsspp | ✅ OpenGL at 4× (1920×1088); text and 2D art upscaled with xBRZ (3×); no settings to tune |
| PS2 | pcsx2 (paraLLEl PS2 / LRPS2) | ✅ tested with many games; OpenGL, resolution by screen and graphics card; needs BIOS |
| PS3 | rpcs3 (experimental libretro port) | 🧪 experimental, tested with many games; Vulkan, 150%; firmware PS3UPDAT.PUP fetched by Emuji from Sony's update servers; no save states (games save themselves) |
| PS Vita | vita3k (experimental libretro port) | 🧪 experimental, tested with Tales of Hearts R and Ys VIII; Vulkan, 2×; firmware (PSP2UPDAT, PREINST, FONT) fetched by Emuji from Sony's update servers; no save states |

The table lives in `data/systems.json`.

Emuji does not use or install RetroArch. Its package *provides*
`libretro-frontend`, so distribution core packages (`libretro-*`), which
depend on `retroarch | libretro-frontend`, do not pull RetroArch in.

When a game needs an emulator that is not installed, Emuji downloads it from
[emuji-cores](https://github.com/giorgiopasq/emuji-cores): emulators built
by CI from pinned sources, published with their complete source and listed
with their SHA-256 in `index.json`. Emuji picks the system's preferred one,
checks the checksum, unpacks it into `~/.local/share/emuji/cores` and starts
the game. This happens only once per system. No nightly builds: a version
changes only when it has been tested in Emuji. PPSSPP also needs its support
files (firmware fonts, compatibility table): they are published with it and
go into `~/.local/share/emuji/system/psp`, not into your Bios folder.
`EMUJI_CORES_INDEX` points Emuji at another index (tests, mirrors).

PSP games can be `.iso`, `.cso` (compressed), `.chd` or an `EBOOT.PBP`
(digital games, homebrew; the folder name becomes the title), and `.elf`.
PS2 games can be `.iso`, `.chd`, `.cso`, `.zso` or `.cue`/`.bin` (CD games).
Formats shared by several PlayStation systems (`.iso`, `.cso`, `.chd`,
`.cue`, `.ccd`, `.pbp`) are told apart by looking inside the file: a PSP disc
has a PSP_GAME folder, a PS2 disc a SYSTEM.CNF with BOOT2, a PS1 disc one
with BOOT, a PS1 eboot the "ME" category. `.chd` files (CD or DVD) are read
with libchdr.

Nintendo 64 games can be `.z64`, `.n64` or `.v64` (all three byte orders:
covers are found either way). GameCube and Wii games can be `.iso`/`.gcm`,
`.rvz`, `.wia`, `.gcz`, `.ciso` (Wii also `.wbfs` and `.wad`); a GameCube or
Wii `.iso` is told from a PlayStation one by the disc's magic number, and
the 4-letter game code on the disc ("GALE", "RMCP") finds the title and box.

**GameCube / Wii** (Dolphin): no BIOS needed. Dolphin's support files
(game settings, fonts) are downloaded with it into
`~/.local/share/emuji/system/dolphin`, once for both systems. Its user folder
is `Saves/gc/User` and `Saves/wii/User` (memory cards, Wii saves), except
`User/Cache` (shader cache), linked to `~/.cache/emuji/<system>` so it isn't
synced. An optional GameCube BIOS animation: `Saves/gc/User/GC/<EUR|USA|JAP>/IPL.bin`.
Wii controllers are a Wii Remote with Nunchuk.

**PS2**: put the BIOS dumped from your console in `Bios/ps2` (any name: a
4 MB file, e.g. `SCPH-70004_BIOS_V12_EUR_200.BIN`; several are fine, the
first valid one is used). The emulator's own folder is
`~/.local/share/emuji/system/ps2/pcsx2` (caches, cheats), with `bios`
linked to `Bios/ps2`. Each game has its own memory card,
`Saves/ps2/<game>.ps2`. The resolution (1×, 2×, 4×) is chosen by the screen, the graphics card and how the game ran the last time; there is no setting.
`systems.json` gives single games their own options (`gameOptions`, by the
code on the disc): Final Fantasy X-2, and the games PCSX2 lists for the same
problem (Final Fantasy X, Ace Combat, Persona 3, ICO...), switch to the
software renderer during their videos only (`pcsx2_fmv_software`, a patch of
our LRPS2 build), the one renderer that shows them without flicker.

Cores Emuji downloaded are updated by themselves: at start it reads the
list of published cores, and one with a newer build is fetched again
before its next game. Cores installed elsewhere (`/usr/lib/libretro`) are
left alone.

Cores are searched in these places, in order:

1. `$EMUJI_CORE_DIR`
2. `~/.local/share/emuji/cores`
3. on Linux, the system libretro directories (`/usr/lib/x86_64-linux-gnu/libretro`, …)

> The cores packaged by Ubuntu 24.04 (`libretro-*`) are **old**. For example,
> mGBA 0.10.2 fails an ARM pipeline test that current mGBA passes. Downloaded
> cores are used instead whenever a system's preferred core is not
> installed.

## Game identity

Each game is identified by a fingerprint of its content: SHA-1, or for discs
over 512 MB, the size plus the first and last 16 MB. `Emuji/Saves/library.json`
remembers the name each fingerprint had. Saves keep the ROM's name, so you
can recognise them in the folder. If you rename a ROM, its saves, quick
saves and chosen cover are renamed to match at the next library scan. If saves
of another game are already there under the new name, they are kept beside, as
"<name> (other save)": nothing is replaced, and no game gets another's saves.

Whose saves they are is also written beside them, in `<name>.game`, before a
game first starts: if the index is lost or damaged, or the saves are copied to
another computer, they still find their game. A file replaced by another of
the same name (a translation, say) goes on from the saves that were there, and
a copy of them is kept for the first one.

If two different games of the same system share a file name in different
folders (two `disc1.chd`, say), their saves are named after the folder too:
`Final Fantasy VII - disc1.srm`. A copy at the top of the Games folder keeps
the plain name. Saves made before the clash follow their game to the new name.

## Multi-disc games

Discs of the same game are shown as one game when their names differ only
by the disc number: `Final Fantasy VII (Europe) (Disc 1).chd`, `(Disc 2)`, …
("Disc", "Disk", "CD", "Disco", "Disque"; "Disc 1 of 3" too; game codes such
as `[SLES-02965]` are ignored). They can sit in one folder or in a folder
each (`Final Fantasy IX/Disc 1/…`). PlayStation discs are also matched by
the game code on the disc, so oddly named files are grouped too.
Discs are matched by title without region tags, so a disc known by its
code joins one known only by its name; two editions of the same game in
one folder (Europe and USA, say) stay apart.
Emuji writes a playlist for them in `~/.local/share/emuji/playlists/` and
starts at disc 1. Change discs from the pause menu (Change disc) or with Ctrl+D, when the game asks for it.
The disc in the drive is remembered when you quit, so resuming puts it back.
An `.m3u` playlist of your own also works and hides the files it lists.

PlayStation discs are identified by the game code in SYSTEM.CNF (.cue, .ccd,
raw .bin, .iso, .pbp). A disc that the Redump database lists as a game of its
own stays separate even if its file is named "Disc 2": Final Fantasy Origins
(Europe) is two games, Final Fantasy and Final Fantasy II. The code also gives
the official title. Which box is shown: a region in the file name picks
the edition ("Digimon World (Italy)"); otherwise a European disc shows its
own edition's box, and a US or Japanese disc (often a translated copy)
shows the Italian, then European, box.
Where the archive has the wrong picture under a name (all four "Final
Fantasy IX (Italy)" boxes are the US art), a list of fixes points Emuji to
another edition's box. The list is `covers/fixes.json` in
[emuji-cores](https://github.com/giorgiopasq/emuji-cores), downloaded at most
once a day (`EMUJI_COVER_FIXES` to use another); `data/cover-fixes.json` is
the copy for the first start. When it changes, the boxes of that system are
downloaded again (custom covers are kept). `.chd` files are matched by name only.

One memory card (`.srm`) is shared by all discs. If you already played disc 1
on its own, its memory card is copied to the game's card the first time.
Quick saves made on disc 1 alone move to the game; those made on later
discs alone are kept but not shown.

A single disc with a number in its name shows it ("Disc 2") on its card.

## Cover art

Each game is identified first by the CRC32 of its file (cartridges; disc
images are skipped), then by the game code in the header (GBA, Nintendo DS and the 3DS product
code, which also works for trimmed or decrypted dumps), checked against the No-Intro and Redump DATs of
[libretro-database](https://github.com/libretro/libretro-database). If the
hash is unknown, Emuji falls back to the file name: a region written in the
name wins, otherwise Italy/Europe releases come first.

The box art comes from
[libretro-thumbnails](https://github.com/libretro-thumbnails). Both sources are
read from `raw.githubusercontent.com`; nothing about your games is sent
anywhere, apart from the cover file names being requested.

Once a day Emuji also reads the list of its own releases from `api.github.com`,
to say when there is a newer one (Settings → About Emuji turns it off).

Right-click a game → **Choose cover…** to use your own image instead (any
common format, scaled to at most 1024 px high). Your covers live in
`Emuji/Saves/<system>/Covers/`, so they are synced and backed up with the
rest. **Use the automatic cover** goes back.

An image you put beside a game is its cover too, ahead of the downloaded one:
one with the game's own name (`Ys VIII.jpg` by `Ys VIII.iso`), or, in a folder
that holds that game only, `cover`, `folder`, `boxart` or `front` (PNG, JPEG,
WebP). The only image in a game's own folder, named otherwise (often the
picture that came in the archive with the game), is used only when no box was
downloaded. A cover chosen with **Choose cover…** still wins.

The library follows changes made in the file manager: it looks again when
Emuji comes back to the front, and a game moved into another folder is found
and started from where it is now.

Automatic covers, official titles and the downloaded DATs are cached in
`~/.cache/emuji`. DATs are refreshed every 30 days. Games without a cover are
retried after 7 days.

## Data layout

```
Emuji/Bios/<emulator>/                  firmware (the core's system directory)
Emuji/Games/                            your games
Emuji/Saves/<system>/<game>.srm         battery saves (and saves managed by the core)
Emuji/Saves/<system>/<game>.srm-<size>  the save as it was, kept when an emulator uses another size
Emuji/Saves/<system>/<game>.game        which game the saves beside it are of (its fingerprint)
Emuji/Saves/<system>/States/<game>/     auto.state (resume), slot1.state, .png (compressed)
Emuji/Saves/psp/                        the PSP memory stick (SAVEDATA, named by game code)
Emuji/Saves/ps2/<game>.ps2               PS2 memory card, one per game
Emuji/Saves/gc/User, Saves/wii/User      Dolphin's memory cards and Wii saves (User/Cache -> ~/.cache)
Emuji/Saves/<system>/Covers/<game>.png  covers you chose
Emuji/Saves/library.json                game fingerprints -> names
~/.local/share/emuji/cores/             optional user cores (not synced)
~/.local/share/emuji/system/<system>/   support files downloaded with a core (PPSSPP), the PS2 emulator's folder
~/.config/emuji/emuji.conf              settings
~/.cache/emuji/                         covers and game databases (re-downloadable)
```

## Keys

Each system uses one of two layouts, for the keyboard and for the controller.
Both can be changed in Settings, Controls; the controller's by pressing the
button you want. The menus, the guide button and Start + Select stay the same.

| Action | Nintendo, Sega and others | PlayStation | Controller |
|---|---|---|---|
| D-pad | Arrow keys | Arrow keys | D-pad (left stick too, on systems without a stick) |
| Confirm button (A / ✕) | Z | Z (✕) | right / bottom |
| Second button (B / ○) | X | X (○) | bottom / right |
| Y / □ | A | A | left |
| X / △ | S | S | top |
| L / L1, R / R1 | Q / W | Q / W | shoulders |
| L2 / R2 | 1 / 2 | E / R | triggers |
| L3 / R3 | 3 / 4 | 3 / 4 | stick clicks |
| Start / Select | Enter / Backspace | Enter / Backspace | Start / Select |
| Fast forward (hold, 4×, same pitch) | Space | Space | a button of your choice |
| Pause menu | Esc (short press, on release) | Esc (short press, on release) | PS / Xbox / Home |
| Leave full screen | hold Esc for 2 s | hold Esc for 2 s | — |
| Quick save / load | Ctrl+S / Ctrl+L | Ctrl+S / Ctrl+L | — |
| Saves window | Ctrl+Shift+S | Ctrl+Shift+S | — |
| Reset | Ctrl+R | Ctrl+R | — |
| Fullscreen | F11 | F11 | — |
| Close game | Ctrl+W | Ctrl+W | — |
| Next disc (multi-disc games) | Ctrl+D | Ctrl+D | — |
| Settings | Ctrl+, | Ctrl+, | — |
| Quit Emuji | Ctrl+Q | Ctrl+Q | — |

Game buttons can be remapped per layout in **Settings → Controls → Change keys…**
(if a key is taken, the two actions swap). Fast forward is shared by both
layouts. Esc and F11 are
reserved.

There is no menu bar. The pause menu (Esc, or the PS / Xbox / Home button)
shows every action of the running game with its shortcut, and changes disc
in multi-disc games.

## Adding games

**+ Add games** (top of the library, Ctrl+O, or drop files on the window)
opens your Downloads folder. Pick what you downloaded — games or archives —
and Emuji does the rest:

- `.zip`, `.7z` and `.rar` are unpacked (libarchive); once a game in them is
  in the library, the archive is deleted for good, or a big game would take its
  room twice. If anything in it was not added, it stays where it was.
- The system is recognised from the content, as in the library scan, and
  each game goes to `Games/<system name>/`; a game of several files (a `.cue`
  and its `.bin`, several discs, a PSP folder) gets a folder of its own.
- A `.bin` without its `.cue` gets one, if it is really a disc (recognised,
  or "PLAYSTATION" in its volume descriptor for early discs without
  SYSTEM.CNF): one data track, or a data track and
  audio tracks for `(Track 01)`, `(Track 02)`... files, laid out as Redump's.
  A `.cue` written on Windows with names in another case is corrected.
- A console BIOS among them goes to `Bios/<system>`: a PlayStation BIOS (512
  KB, "Sony Computer Entertainment", named scph5501 / 5502 / 5500 by the
  region letter of its version string, unless it already has one of the
  expected names) or a PS2 BIOS (4 MB, its RESET / ROMDIR module table, with
  the .nvm / .mec files of the same name). Recognised by content, since
  downloads are often renamed; the emulators match a BIOS by content too.
- Loose files are moved, not copied: no second copy left in Downloads.
- What isn't a game Emuji knows stays where it was; a game already in the
  library is left alone. A summary lists what happened.

`import_test <games dir> <file...>` runs the same work without the window.

## Library

Cover-first design, dark by default; the sun / moon button at the top of
the library switches between dark and light, and **Settings → General →
Appearance** can also follow the desktop. The interface uses Outfit (SIL Open
Font License 1.1, `data/fonts/OFL.txt`), shipped with Emuji, and the greens of
the icon. Every cover of a system is shown in a frame of the
same shape and size (square for Game Boy and PlayStation, wide for SNES,
upright for NES...): slightly different scans are trimmed to fit, covers of
a different shape are fitted inside, over a blurred, darkened copy of
themselves that fills the rest of the frame. The sidebar lists **Library** (every game),
**Recently played** (`Saves/recent.json`, so it follows you across
computers) and then each system with its icon and number of games. At the
top: search, a slider for the cover size, refresh, open folder, settings.

Covers are drawn with rounded corners and a shadow when the GPU renders the
interface; with software rendering they are shown plain. White or transparent
margins of a scan (up to 8% a side) are trimmed when it is shown, so the box
fills its frame; the file itself is not changed.

## Saves

Battery saves are automatic. On top of that, **Saves…** in the pause menu (Ctrl+Shift+S)
opens the save states of the running game, each with a screenshot and a date:

- **Resume point**: written every time you close the game, with
  a note inside it: size and date of every file of the game (the
  file opened, the files its .m3u / .cue / .ccd names, any .sbi / .sub of
  the same name), and the emulator's version. A state can be read only by the
  version that made it, so every emulator an update replaces is kept (in
  `cores/previous`, for good) and quick saves and resume points open with
  their own. If the game's content changed, or that version is neither on
  this computer nor published any more, the game starts from the beginning and Emuji says so before
  starting: a state loaded into another dump, or by another version, can
  crash the emulator or spoil the game. A point the game didn't start from is
  never written over: it stays among the game's saves.
  If the emulator reported an error while loading the game, and the game is
  closed within a minute, no resume point is written. `emuji --no-resume game.cue` starts from the beginning.
- **Quick save**: the one Ctrl+S / Ctrl+L use.
- **Your saves**: as many as you like. Create them with **New save**, then
  right-click one to load it, overwrite it, rename it or delete it.

Right-click on a
game in the list to play it, play it from the start, show it in its folder,
rename it, or remove it: its files go to the system trash or are deleted for
good, as you choose; its saves stay. Its folder goes too, unless there is
something in it that may not be the game's: Emuji lists it, and leaves it there
unless you tick the box.

A game is shown by its official name from the database ("Final Fantasy XIII",
"Tales of Hearts R"), found by the code inside the game where it has one (PS3
and Vita title IDs, 3DS product codes, ...) and also for games whose cover you
chose yourself. Without a match, the file name without its release tags.
**Rename…** gives it your own name instead; names live in `Saves/titles.json`,
so they survive updates and follow the saves. Your saves keep their own names.

On the Nintendo DS and 3DS, you tap the lower screen with the mouse; on the 3DS
the right stick is the C-stick, and the arrow keys move both the D-pad and the
Circle Pad, so keyboard players can steer too.

## Build (TUXEDO OS / Ubuntu 24.04 / Debian)

```sh
sudo apt install cmake ninja-build g++ git qt6-base-dev qt6-declarative-dev qt6-tools-dev qt6-shadertools-dev libegl-dev zlib1g-dev libsoundtouch-dev libchdr-dev \
  qml6-module-qt5compat-graphicaleffects libqt6svg6 \
  libudev-dev libpipewire-0.3-dev libpulse-dev libasound2-dev libdbus-1-dev
# plus, to run: qml6-module-qtquick-controls qml6-module-qtquick-dialogs qml6-module-qtquick-layouts
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
(cd build && cpack -G DEB)            # -> build/emuji_0.43.0_amd64.deb
```

On a Mac: `packaging/macos/deps.sh` builds the libraries, Qt comes from
qt.io, `packaging/macos/package.sh` makes the `.dmg`; the `macos` job of
`.github/workflows/build.yml` has every command. On Windows: MSYS2, UCRT64 (or
CLANGARM64 on ARM), the `windows` job.

SDL3 is not packaged on Ubuntu 24.04, so it is fetched and linked
statically. To use a system SDL3 instead, pass `-DEMUJI_SYSTEM_SDL3=ON`.

### Tests

```sh
cmake --build build --target audio_stretch_test library_cover_test rename_test collision_test vsync_test disc_test screen_test
# disc_test tells PSP / PS2 / PS1 discs apart (iso, cue, chd...) and prints game codes: build/disc_test game.chd
# vsync_test plays the display: EMUJI_CORE_HOST=build/emuji build/vsync_test build/emuji game.gb 60
```

The automatic checks (`ctest`) can also run with the memory and
undefined-behaviour sanitizers, and the code that reads files of unknown
origin (discs, cue sheets, archives, databases) is fuzzed; both run on
GitHub at every push, longer once a week (`robustness.yml`):

```sh
cmake -S . -B build-san -G Ninja -DCMAKE_BUILD_TYPE=Debug -DEMUJI_SANITIZE=ON
cmake -S tests/fuzz -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
cmake --build build-fuzz && tests/fuzz/run.sh build-fuzz 60    # seconds per target
```

### Headless check

```sh
emuji --selftest game.sfc -n 600 -o frame.png
emuji --selftest game.iso --option ppsspp_internal_resolution=1920x1088 -o frame.png  # core options too
```

This runs the game for 600 frames without a window, writes the last frame,
and checks that restoring a save state is deterministic.

## Notes

**Reporting a problem:** *Settings → About Emuji → Report a problem*. You say
what happened, leave your email if you want an answer, and press *Send*: no
account, no browser. Emuji adds what your computer is (Emuji version and
package, system, processor, memory, graphics cards and drivers, how many games
per system) and, if you leave the box ticked, its logs. Your user name is taken
out of folder names; the names of your games stay in the logs. *Show what is
sent* shows all of it, word for word. Nothing is ever sent before you press
*Send*, not even after a crash. Reports go to `https://report.emuji.org/`,
which answers with a code (`EMJ-…`) you can mention later.

If you prefer GitHub, [issues](https://github.com/giorgiopasq/emuji/issues/new/choose)
are open to everyone; game reports, good or bad, are welcome too. Reports there
are public.

Emuji writes `emuji.log` (and `emuji-core.log` for the running game) in its
data folder, new at each start: `~/.local/share/emuji` on Linux (Flatpak:
`~/.var/app/io.github.emuji.Emuji/data/emuji`), `%LOCALAPPDATA%\emuji` on
Windows. Attach them if you open an issue on GitHub.

Known rough edges and ideas to revisit are tracked in [docs/TODO.md](docs/TODO.md).

## Translations

English is the source language. Translations live in `i18n/emuji_<lang>.ts`
(Italian, French, German, Spanish). To add a language: add its `.ts` file
to `qt_add_translations` in `CMakeLists.txt` and its native name to
`kLanguages` in `src/app/Settings.cpp`.

The folder names inside the Emuji folder (`Bios`, `Games`, `Saves`) are the
same in every language.

After changing UI strings:

```sh
cmake --build build --target update_translations
```

Then translate the new entries (Qt Linguist, or edit the XML).

## Roadmap

1. **Prototype** (this): core in-app, controllers, audio, saves, resume.
2. **Library**: import by drag and drop or a watched folder, game
   identification by hash, cover art, per-system grid, automatic core
   download.
3. **OpenEmu polish**: save-state browser, shaders
   (librashader), per-game settings.
4. **Hardware rendering**: OpenGL (PSP, PS2, 3DS, Nintendo 64, GameCube, Wii)
   and Vulkan (PS3, PS Vita) work. Frames are read back to shared memory for now; GPU
   buffer sharing (dmabuf) between the processes would remove the copy.

### To do

- **Covers for PS3 and PS Vita**: libretro's archive has few of them. Add
  ScreenScraper as a second automatic source (needs developer credentials
  for Emuji, to be requested from ScreenScraper), and send missing boxes to
  libretro-thumbnails.
- Flathub.

## License

GPL-3.0-or-later, icon included (`data/icons`). `third_party/libretro/libretro.h` is MIT-licensed,
and so is the kernel of FidelityFX Super Resolution 1.0 used in `shaders/drawn.frag`
(`third_party/fidelityfx/LICENSE.txt`).
