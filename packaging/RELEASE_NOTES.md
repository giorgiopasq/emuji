Emuji **0.43.0**, public beta, for Linux, Windows and Mac.

### Downloads

- **Linux, Flatpak** (any distribution, Steam Deck included): `Emuji-0.43.0-x86_64.flatpak`,
  `flatpak install --user ./Emuji-0.43.0-x86_64.flatpak`
- **Linux, AppImage** (any distribution with glibc 2.39 or newer): `Emuji-0.43.0-x86_64.AppImage`,
  made executable and opened
- **Linux, Ubuntu 24.04 / Debian / TUXEDO OS / Kubuntu**: `emuji_0.43.0_amd64.deb`,
  `sudo apt install ./emuji_0.43.0_amd64.deb`
- **Linux, Fedora**: `emuji-0.43.0-1.x86_64.rpm`, `sudo dnf install ./emuji-0.43.0-1.x86_64.rpm`
- **Linux, openSUSE Tumbleweed**: `emuji-0.43.0-1.opensuse.x86_64.rpm`,
  `sudo zypper install --allow-unsigned-rpm ./emuji-0.43.0-1.opensuse.x86_64.rpm`
- **Windows** 10 / 11, 64 bit: `Emuji-0.43.0-windows-x64-setup.exe`, the installer
  (Start menu, uninstall from Settings → Apps; no administrator rights
  needed), or `Emuji-0.43.0-windows-x64.zip`, the portable version: unpack it
  anywhere and open `Emuji.exe`. Not signed yet: SmartScreen may ask for
  confirmation (More info → Run anyway).
- **Mac** with Apple Silicon (M1 or later), macOS 14 or newer: `Emuji-0.43.0-macos-arm64.dmg`,
  drag Emuji to Applications. Not signed by Apple: the first time macOS refuses
  to open it; System Settings → Privacy & Security → Open Anyway.
- **On an ARM processor**, the others. Linux: the files above with `aarch64` in the
  name (`arm64` for the `.deb`). Windows: `Emuji-0.43.0-windows-arm64-setup.exe` or
  `Emuji-0.43.0-windows-arm64.zip`.

The emulators are downloaded by Emuji the first time a system is used, from
[emuji-cores](https://github.com/giorgiopasq/emuji-cores) (built from source, sources published beside them).

### New in 0.43.0

- **Emuji for ARM computers**: Macs with Apple Silicon, Windows on ARM, Linux on
  ARM (.deb, .rpm for Fedora and openSUSE, AppImage, Flatpak). The same Emuji,
  with emulators built for these processors. It is new: reports from real
  computers are welcome (Settings, Report a problem).
- On a Mac the keys are the Mac's own: Cmd instead of Ctrl, Cmd+F for the full
  screen; the sync password is in the Keychain.

### New in 0.42.0

- **The controller's buttons can be changed**, as the keyboard's keys could:
  Settings, Controls, Change buttons. Choose an action and press the button you
  want; if it was in use, the two swap. Nintendo and the others have their own
  set, PlayStation another, and the names are those written on your controller.
  Emuji's menus, the PS / Xbox / Home button and Start + Select don't change:
  there is always a way out of a game.
- **Fast forward on the controller**: give it a button in the same window.
- After the settings are closed, the keyboard and the controller go on in the
  library: they had to be brought back there with the mouse.
- When a game can't start, the reason is always told: at times only "The
  emulator could not run this game" was left of it.

### New in 0.41.0

- **An archive is deleted for good once its games are added**, no longer kept in
  the trash: big games took their room twice. If anything in it was not added,
  or a game with that name was there already, it stays where it was.
- **Sync has its own page in the settings**, apart from exporting and importing
  saves by hand, and says what it carries: more than the saves.
- Emuji no longer suggests keeping its folder in one that a cloud syncs: games
  and working files would travel too. Sync carries what is needed.
- **Move…** in the settings takes the Emuji folder to another folder or disk:
  games, saves and BIOS files. On the same disk it is instant; on another one it
  copies, checks, and only then deletes what it copied: a file that arrived in
  the old folder in the meantime stays there, and you are told. It can be
  cancelled, and one cut short (a power cut) is finished or undone at the next start.
- Choosing a folder on KDE is a plain folder tree, starting from your home.
- **Emuji can be uninstalled from the KDE menu**: Discover didn't find it.
- The link to the privacy page opens the one in your language.
- An archive with two files of the same name, or one that can't be unpacked, is
  kept: only one of the two could be added. So is one unpacked on a full disk.
- Emuji no longer hangs if an emulator can't start (Emuji updated while it was
  open), nor waits for ever for one that doesn't answer when a game is closed.
- **When saves don't pass, Emuji says which way.** Yours not sent: they are on
  this computer. The latest ones not received: those here may be older, or
  missing. 0.40.1 could say that saves were safe on a computer that had none.
- **Choosing the Emuji folder works.** The folder chosen in the settings, or in
  the first steps, was forgotten at once, and the first steps began again.
- **On KDE, choosing a folder no longer stops Emuji for good.** The desktop's
  window waits for every folder it shows, and one on a network or in a cloud may
  not answer. Emuji has its own.
- **European PlayStation games on several discs** get the .sbi file that their copy
  protection wants, for each disc, as those on one disc did. Files lost in moving
  the Emuji folder are put back. If they can't be downloaded, Emuji tries again.
- **PlayStation: the controller is a DualShock**, as on the console, with both
  sticks and rumble. Games that need it, such as Ape Escape, refused any
  controller. Older games see the simple one they know, and the left stick
  still moves like the d-pad there.
- Saves that the server refuses are told also when others are there already.

### New in 0.40.1

- **Saves reach Nextcloud** (and services made with it, such as Murena). 0.40.0
  sent them under a passing name that Nextcloud always refuses: nothing was
  lost, but nothing arrived. They leave by themselves at the next sync.
- If a server takes none of the saves, Emuji says so with the number of its
  error, instead of only trying again; a server with a trouble of its own is no
  longer taken for a wrong address.

### New in 0.40.0

- **The best picture of each console, by itself.** Emuji looks at the screen and
  the graphics card and picks how sharp to draw PlayStation, PS2, PS3, PSP,
  PS Vita, Nintendo 64, GameCube, Wii and 3DS games. If a game runs slow, the
  next time it is drawn with less detail; with room to spare, with more. There
  is nothing to set: the Video page of the settings is gone.
- **PlayStation games in high resolution**, with straight, steady lines.
- **Text, menus, painted backgrounds and videos of PlayStation and PSP games** are
  drawn again as clean as the 3D around them: sharp letters, smooth pictures, no
  squares. The 3D is left exactly as it is. On PlayStation this goes for the
  characters and drawings a game stretches or turns, too.
- **PlayStation games start without a BIOS**, thanks to OpenBIOS, the free one
  inside their emulator. If you have added the console's own, that is the one
  used: a few games need it.
- **Game Boy, Game Boy Color, Game Boy Advance, NES, SNES and Nintendo DS**: every
  pixel sharp and of the same size at any window size, on something like the
  screen the games were drawn for: the thin grid of the handhelds, the lines of
  a television, the softer colours of Game Boy Color and Advance. All light.

### New in 0.39.0

- **The same saves on all your computers.** Give Emuji a WebDAV space of yours
  (Nextcloud, kDrive, a NAS) in Settings, Saves: it takes the latest saves
  before a game and sends yours after it, by itself, resume points included. A
  server that doesn't answer never stops a game. If a game went on on two
  computers, Emuji asks which saves to use, and keeps the others. Nothing on the
  server is ever written over: two computers that send at the same moment leave
  both saves there.
- **Export and import** of every save, quick save, trophy and chosen cover, in one
  zip that opens without Emuji too. Each game finds its own by its content,
  whatever its file is called on the other computer.
- **Previous saves**, with a right click on a game: the last ten times you
  played, to go back to. What an import or the sync replaces is there too.
- PS3, PS Vita, PSP, 3DS, Wii and GameCube: only saves and trophies are taken
  from their storage, never firmware or installed games.

### New in 0.38.5

- **Nintendo 3DS games can be resumed where you left them.** Their emulator
  reports harmless errors at every start, and Emuji took them for a game that
  had not loaded.
- For the other systems, a game played for a minute always gets its resume
  point, whatever its emulator said while loading.
- PlayStation Vita: no more notices of how many pipelines were compiled.
- The lines a crash leaves in the logs are in English, like the rest.

### New in 0.38.4

- **Every save knows its game.** Which game the saves are of is now written
  beside them, before the first one: they find it even if Emuji is closed
  abruptly, if its index is lost or damaged, or on another computer. If nothing
  says whose some saves are (from another emulator, say), a copy is kept before
  they are first used.
- Two games of the same name, size and date are no longer taken for one
  another.
- A game file replaced by another of the same name goes on from the saves that
  were there, and a copy of them is kept.
- **Closing a game from a slow disk no longer loses the resume point**: a disc in
  many tracks was read whole while closing (since 0.38.1). Now it is read little
  by little while you play, once.
- When the saves of a renamed game can't be moved, the game isn't started
  without them: Emuji says why.
- Two games never write in the same saves at once, not even in folders where a
  lock can't be created or from two packages of Emuji.
- The first start reads every game file again, once: in a large library it can
  take some minutes, and meanwhile games can be played.
- An update of an emulator that ends with an error doesn't replace the one that
  works, and an interrupted installation is always put right.
- Nothing is published any more without its attestation of origin.

### New in 0.38.3

- **Emuji says when there is a newer version**, with a line under its name: it
  opens the downloads of emuji.org. It asks GitHub once a day, sends nothing,
  and can be turned off in Settings, About Emuji.
- The packages carry an attestation: anyone can check that they were built from
  the published source (`gh attestation verify <file> --repo giorgiopasq/emuji`).
- A Saves folder shared with a later Emuji is left as that one wants it.
- "Report a problem" links to the privacy notice.

### Fixed in 0.38.2

- **A game put in the place of one just renamed never gets its saves**, however
  soon it is started. Emuji looks at what the game is, not at its name.
- **Two Emuji can no longer write the same saves**, whatever keeps them from
  seeing each other (a Flatpak beside a .deb, a window that hangs): the second
  one opens, and says why it doesn't start the game.
- **An updated emulator is tried before it replaces the one that works.** If it
  doesn't start on your computer, the one you have stays. An installation cut
  short is completed or undone at the next start.
- **Quick saves open on another computer too**, or after reinstalling: if the
  version of the emulator that made a save isn't there, Emuji downloads it.
- The window no longer waits long for old versions of the emulators.

### Fixed in 0.38.1

- **PlayStation 3 and PS Vita: the system software is downloaded again.** From
  0.35.9 on, the download never began and the bar stood still. Emuji now asks
  Sony for the very version it knows, by its own address.
- **European PlayStation 2 games no longer run 20% fast** on 60 Hz screens, and
  a game that changes speed while running is followed.
- **PlayStation 2 games on several discs keep their memory card** when the Emuji
  folder is moved. A card left behind by an earlier move is found again.
- **A resume point is never written over by a game that didn't start from it.**
  After an update of the emulator, or if the point can't be loaded, Emuji says
  so before starting, and keeps the point among the game's saves.
- **Quick saves survive the updates of the emulators.** Only the version that
  made a save can read it: Emuji now keeps every version it replaces, and opens
  each save with its own.
- **One Emuji at a time.** Opening a game with Emuji already open plays it in
  that window, instead of a second Emuji writing the same saves.
- **A failed update of an emulator doesn't stop the game**: the one installed is used.
- **The AppImage opens on Wayland** (Plasma, Sway and others): what OpenGL needs
  there was missing from it.
- **A crash when leaving full screen or resizing the window during a game.**
- Large libraries with covers beside the games are read in a moment, not minutes.
- With an emulator busy or stuck, the window stays responsive and no key stays pressed.
- Closing the terminal Emuji was started from saves the game.
- The logs are in English.

### New in 0.38.0

- **"Report a problem" sends the report itself.** Write what happened and press
  Send: no GitHub account, no browser, no file to attach. Your email is
  optional, only for an answer; the logs can be left out. "Show what is sent"
  shows all of it, word for word, with your user name taken out of folder names.
- **Nothing leaves on its own.** Emuji sends a report only when you press Send,
  never after a crash or in the background, and only over a verified secure
  connection. If it doesn't get through, your text stays and you can try again.
- GitHub issues stay open to whoever prefers them.

### Fixed in 0.38.0

- **A new game never gets the saves of a renamed one.** With a game renamed and
  another put at its old name between two starts, the saves stayed at the old
  name. They now follow the game they were made with.
- **Removing a game leaves every file that isn't surely its own**, also those of
  the same name: `Mario.pdf`, or the `Mario.sav` of another emulator.
- **A saved state cut short is recognised** as damaged, instead of being taken
  for an old one and perhaps given to the wrong emulator.
- **Opening a game from the file manager** uses the same saves as from the
  library, also when two games have the same file name.
- **Debian 13**: the `.deb` can be installed there. It asked for libraries by
  names only Ubuntu uses, and not for the icons' plugin.

### Fixed in 0.37.3

Your saves again, in the rarer cases.

- **A saved state says by itself which emulator made it.** This was in a file
  beside it: if the computer stopped in the instant between the two, a state
  could go under another emulator's name. Now there is no such instant, and a
  damaged state is recognised. The states you have still work.
- **A renamed game always keeps its own saves**, even when others are already
  there under its new name: those are kept as "<name> (other save)", and Emuji
  tells you. Two games that swap names swap their saves too.
- **Saves don't move while a game is running**, and a move interrupted halfway
  is finished at the next start.
- **Two games never share their saves**, even with the same name in folders of
  the same name. Before, the last one played would write over the other.
- **A save that can't be read is not a new game.** If it is there but the disk,
  or a synced folder, doesn't give it, the game isn't started and you are told:
  it would have been replaced by an empty one.
- **Removing a game leaves what isn't the game's.** Files of yours in its
  folder, and discs another playlist uses, stay where they are.
- **A game you moved is found by its content**, not by its name: another one of
  the same name is never started in its place.
- **Emulators get the time to close**, for those that write a memory card then.
- **A full disk no longer cuts short** the names you gave your games, when you
  played them, and Emuji's index of the saves.

### Fixed in 0.37.2

This version is about your saves.

- **A full disk no longer mixes old and new.** A quick save or a resume point
  is written with its picture and notes all together; if it doesn't fit, the
  one from before stays whole, and Emuji tells you.
- **A save the emulator can't hold entirely is kept.** When an emulator uses
  another size than the save has, the original stays beside it
  (`Game.srm-32768`).
- **Renaming a game never moves another game's save.** Renaming "Saga" also
  took the save of "Saga_1".
- **A rename that can't move a save tries again** at the next start, instead
  of leaving the game without it.
- **A resume point made by another emulator** is refused from the Saves window
  too, not only when the game opens.
- **A download cut short by the server is never taken for a whole one.** It
  could leave a broken game database or cover until the next refresh.
- **Games on several discs**: a disc replaced since you left is noticed. The
  resume points you have still work.

### New in 0.37.1

- **openSUSE Tumbleweed has its own package**, installed and started on a
  clean system before every release.
- **The Fedora package is no longer tied to one Qt release**: an update of Qt
  can't block it, or be blocked by it.

### Fixed in 0.37.1

- **The AppImage starts where `libOpenGL.so.0` is missing.** If something else
  is missing, it says what, instead of closing without a word.
- **A crash caused by the stack running out is written to the log** too, when
  it happens in the thread that runs the game.

### New in 0.37.0

- **Super Nintendo games now run on bsnes**, a more accurate emulator, in
  place of Snes9x. Every emulator Emuji downloads is now free software;
  Snes9x's licence forbids commercial use. Emuji downloads bsnes by itself
  before your next SNES game.
- **Saves made inside your SNES games stay**, whichever emulator made them.
  Quick saves and resume points made with Snes9x can't be opened by bsnes:
  if you left a SNES game half way, save inside the game with the previous
  version before updating.
- Satellaview files (`.bs`) are no longer listed: they need a BIOS of their own.

### Fixed in 0.36.0

- **Damaged or hostile disc images are refused at once.** A .chd of a few
  bytes could make Emuji ask for gigabytes of memory, and a cue sheet naming
  a pipe could make it wait forever.
- **A full disk while installing an emulator's support files is reported.**
  Before, cut files could count as installed.
- **Playlists (.m3u) with disc names** (`Game.cue|Disc 1`) go to the right
  console.
- **Resume points know the exact emulator build.** When an emulator doesn't
  say which source it was built from, Emuji notes it itself. Existing resume
  points still work.

### Under the hood in 0.36.0

- The large source files (import, library, covers, OpenGL rendering) are
  split into small ones with one job each, with no change in behaviour.
- Every push is also checked for memory errors, and the readers of discs,
  cue sheets, archives and databases are fed with millions of broken files.

### Fixed in 0.35.24

- **Space fast-forwards again after a quick save or load from the pause
  menu.** The menu's button kept the keyboard after the menu closed, so
  Space pressed it again (another save, another load).

### Fixed in 0.35.23

- **PlayStation 2 on AMD graphics cards under Windows: no more black
  screen.** Emuji now asks Windows for the newest OpenGL the card has; with
  exactly the version PCSX2 asks for, AMD's driver refused its shaders.
- **Report a problem respects "Attach Emuji's logs"**: switched off, not
  even the last lines of the log go into the GitHub address.
- If the browser can't be opened, the report window shows the address to
  copy.
- An archive is kept when a .sbi inside it matches no game in the library.
- A folder where a BIOS should go is an error, not "BIOS already there".
- Confirming a game's shown name unchanged in Rename no longer fixes it:
  it keeps following Emuji's language.
- Titles written "Pokémon", with the accent, follow the same rules.

### New in 0.35.22

- Pokémon Yellow is shown without "Special Pikachu Edition" (Pokemon -
  Versione Gialla).

### New in 0.35.21

- **Games inside a compilation are named as the game**: Final Fantasy
  (Origins), Final Fantasy II (Origins), Final Fantasy IV (Anthology), Final
  Fantasy V (Anthology); the PSP ones as Final Fantasy and Final Fantasy IV
  (Complete Collection).
- **Pokémon on 3DS in Emuji's language** (one cartridge holds them all):
  Ultrasole, Ultraluna, Rubino Omega, Zaffiro Alpha… in Italian, and the
  official names in French, German and Spanish.
- Final Fantasy Tactics Advance comes before Dawn of Souls.
- **Report a problem opens over the page you're on**, not over Settings.

### Fixed in 0.35.21

- A PS2 BIOS whose companion files couldn't all be moved can be imported
  again: they go first, and missing ones are added when the BIOS is already
  there. A .nvm already there (the console's settings) is never replaced.

### New in 0.35.20

- **Series in their logical order.** Pokémon, Final Fantasy, Crash
  Bandicoot and Spyro are ordered as a series rather than by name: Red,
  Blue, Yellow; Ruby, Sapphire, Emerald, FireRed, LeafGreen; Final Fantasy
  Origins and Dawn of Souls as I, Anthology as IV, Crisis Core after VII;
  Crash 1, 2, 3, CTR, Bash. Spin-offs follow the main games. "Sort as…"
  still wins for any game.

### Fixed in 0.35.20

- An archive is kept when a BIOS inside it can't be placed, as it already
  was for games.
- Taking over an interrupted import of 0.35.12–0.35.16 can itself be
  interrupted and picked up again.

### Fixed in 0.35.19

- **An archive goes to the trash only when everything in it was added.**
  If something inside isn't recognised or can't be added, the archive stays
  where it was and each such file is listed by name.
- An interrupted import still waiting to be finished is never replaced by a
  new import of the same game.
- An import interrupted under 0.35.12–0.35.16 while adding a disc to a game
  already in the library is finished at the next import.

### New in 0.35.18

- **Series in their order.** Numbers and Roman numerals in titles count as
  numbers: Final Fantasy VI, VII, VIII, IX (no longer IX first), Mega Man 2
  before Mega Man 10.
- **Sort as…**, in a game's menu: a name used only to put it in order, the
  title shown stays the same (for example "Final Fantasy 1" for Final
  Fantasy Origins, "Crash Bandicoot 4" for Crash Team Racing).

### Fixed in 0.35.17

- **Folders of yours named "….emuji-part" are never touched.** Emuji now
  recognises its own temporary folders by a mark it puts inside them, not by
  the name, and only looks for them where it makes them.
- A cue sheet Emuji writes for an archive is checked to the end before your
  files are removed.
- The Support us cards share the whole width.

### New in 0.35.16

- **One-time donations through Ko-fi**, beside the recurring ones on
  Liberapay: a card on the Support us page and a button in Settings.

### New in 0.35.15

- **Support us** is now a page of its own, with a card for each way to
  donate (Liberapay for now), reachable with the keyboard and the controller.

### New in 0.35.14

- **Support us**, in the sidebar: opens Emuji's Liberapay page.
- An interrupted import that can't be finished right away is kept and
  finished at a later import, never thrown away halfway; a file already in
  the library with the same name is compared byte for byte, not by size.

### Fixed in 0.35.13

- **Adding a disc to a game already in the library is safe to interrupt.**
  If Emuji is closed halfway, the next import completes it instead of
  leaving the game half there.
- **A cue sheet that can't be written stops the import**, and your original
  files stay where they are.
- **A library folder with ".emuji-part" inside its name is no longer
  ignored**: only Emuji's own unfinished copies are.
- **Archives are not unpacked when less than 1 GB is free**: before, the
  check switched itself off exactly in that case.
- A PlayStation system update that doesn't match the known version is
  reported as "newer version or altered file", not as a newer version for
  sure; a download that can't be saved is reported as a disk problem.

### Fixed in 0.35.12

- **An import cut short no longer leaves a half-copied game.** A game made
  of several files (a cue sheet and its tracks) is now gathered aside and
  appears in the library only once it is complete; your original files are
  removed only then. If Emuji closes, or the power goes, in the middle, the
  next import of that game works normally and the leftovers are cleaned up.
- A full disk while downloading system software is now reported as such,
  at once, instead of as a damaged download.
- Archives of emulator support files are limited to 20,000 files.

### Fixed in 0.35.11

- Closing Emuji while it is still scanning the library, importing games or
  looking for covers no longer risks a crash on the way out.
- Emuji trusts the emulator's process less: a misbehaving emulator can no
  longer make Emuji itself read memory it shouldn't.
- The in-game save is written to disk as soon as you pause, as well as
  every few seconds while it changes.

### Fixed in 0.35.10

- **Moving the Emuji folder no longer breaks PS3 and PS Vita games.** RPCS3
  kept the folder's old location in its settings and, after a move, looked
  for the PS3 system software there ("firmware missing"). Vita3K too
  remembers where its data was, and, with an old copy of the folder still
  around, could have moved data from that copy over newer saves. Before each
  game Emuji now resets what they remembered to where the folder is now.
- If the PS3 system software can't be found anyway, Emuji says so in plain
  words instead of a technical error.
- Game menu: arrow keys pressed while it closes no longer log errors.

### Fixed in 0.35.9

- **PS3 and PS Vita system software downloads survive a dropped
  connection.** Sony's servers break connections now and then, and a 200 MB
  download used to fail after one retry, starting from zero. Now it picks
  up where it stopped, up to five tries; the file is still checked against
  its known fingerprint before it is installed.

### Fixed in 0.35.8

- Downloads of emulators have a hard size ceiling (2 GB), and their archives
  are checked before anything is unpacked: at most 1 GB a file and 4 GB in
  all. System software from Sony is fetched over plain HTTP only (Sony has
  no working HTTPS) and always checked against its known fingerprint.
- Pictures from an emulator with misaligned lines are dropped.

### Fixed in 0.35.7

- **Games start in Emuji's language.** The consoles' system language now
  follows the one chosen in Emuji (Italian, English, French, German,
  Spanish) on PS3, PS Vita, PSP, Nintendo DS, 3DS, GameCube and Wii, so
  games in several languages start in yours. Before, most of these were in
  English whatever Emuji was set to. Changing Emuji's language applies from
  the next game started. PS1 and PS2 games take their language from the
  console's BIOS, as on the real console.

### Fixed in 0.35.6

- **PS3 system software is checked before it is installed.** Sony serves its
  updates over plain HTTP only, so anyone on the same network could swap
  the file while it downloads. Emuji now accepts only the PS3 4.93 package
  whose SHA-256 it knows (checked against hashes published independently),
  as it already did for the PS Vita. If Sony publishes a newer version, Emuji
  says so and installs nothing: update Emuji, or add the file with Add BIOS.
  System software already installed is never replaced.
- A picture from an emulator with an impossible line length is dropped.

### Fixed in 0.35.5

- Sturdier against a misbehaving emulator or download (from a code review):
  a picture of impossible size from an emulator is dropped instead of read
  past its end; an emulator download larger than the list says is stopped;
  an in-game save of a different size than the emulator expects is still
  loaded, and now noted in the log.

### New in 0.35.4

- The message at the start of a game depends on how you play: with a
  controller connected, "Press Start + Select to open the Emuji menu";
  without one, "Press F11 to exit full screen. Press Esc to open the Emuji
  menu."

### New in 0.35.3

- **Report a problem** is now in the sidebar, under Settings: it opens the
  report straight away (it is still in Settings → About Emuji too).
- Windows: the program is now **Emuji.exe**.

### New in 0.35.2

- **Report a problem** (Settings → About Emuji): write what happened; Emuji
  adds what your computer is (version and package, system, processor,
  memory, graphics cards and drivers) and its logs, with your user name
  taken out of folder names, in a zip in Downloads, and opens the GitHub
  report already filled in. You see everything that is sent before sending.
- GitHub: new report forms, including a **game report** for telling how a
  game runs, good or bad.

### Fixed in 0.33.6

- **Cleaner game names.** "Final Fantasy XIII.dec" is now "Final Fantasy
  XIII": what dumping tools add to a file name (.dec, decrypted) is dropped,
  and the name found in the database. Ys VIII no longer shows the name of
  one of its DLC packs, which share the game's code in the Vita database:
  the game comes first, DLC, themes and demos last. PS3 and Vita names are
  looked up again once after the update; covers stay.

### Fixed in 0.33.5

- **Windows: PS3 and Vita games ran on OpenGL instead of Vulkan.** Emuji
  loaded the Vulkan driver in a way Windows refuses, so it never offered
  Vulkan to RPCS3 and Vita3K, and both fell back to their weaker OpenGL
  renderers: poor performance, characters missing in Ys VIII. Vulkan now
  works on Windows as on Linux, and the log says so when it doesn't.

### Fixed in 0.33.4

- **The left stick pressed the d-pad too**, on every system: in Ys VIII
  (Vita), pushing it right opened a menu. Now it does so only on systems
  without a stick (Game Boy, NES, SNES, GBA, DS, PS1 digital pad); on N64,
  3DS, GameCube, Wii, PSP, PS2, PS3 and Vita the games get the stick alone.
  Emuji's own menus still follow the stick.

### Fixed in 0.33.3

- **Windows: games stuttering, low frame rate, audio breaking up**, most of
  all heavy ones (PS3, Vita) that ran fine on Linux. Windows sleeps in steps
  of about 15.6 ms unless a program asks otherwise, and Emuji's frame loop
  waits in 0.5 ms steps: frames came late by up to a whole frame. The game
  process now asks Windows for 1 ms timers while it runs.
- `emuji-core.log` says every 10 seconds how the game runs (frame rate,
  slowest frame, time taken by the emulator, audio gaps), for bug reports.

### New in 0.33.2

- **Every card is a full box.** A picture far from a box's shape (the wide
  art of a PS3 or Vita game with no box in the archive, a screenshot) sits
  in the middle and the rest of the frame is filled with the same picture,
  blurred and darkened, instead of empty space.

### Fixed in 0.33.1

- **Covers that disappeared** after a refresh (Game Boy, GBA, DS games that
  came in archives): the archive's own picture, a WebP image in the game's
  folder, was taken as the cover, and Emuji could not read WebP. Now Emuji
  reads WebP (all packages), only images it can read are used, and a picture
  that merely came with the game gives way to the downloaded box. An image
  named for the game, or cover/folder/boxart/front, still wins.

### New in 0.33.0

- **Real game names.** Games show their official name: "Final Fantasy XIII",
  "Tales of Hearts R", not the file name or the all-caps one inside the
  game. PS3 and Vita games are now looked up by their title ID, and games
  whose cover you chose yourself get their name too. Without a match, the
  file name loses its release tags ("(Europe, Australia) (En,Fr,...)").
- **Rename…** a game from its right-click menu: your name is kept with the
  saves (`Saves/titles.json`) and survives updates.
- **Covers fill their frame**: white or transparent margins of a scan are
  trimmed when shown (FIFA 99, a scan with a border).
- **3DS with the keyboard**: the arrow keys also move the Circle Pad, which
  many 3DS screens and games use instead of the D-pad (Pokémon X's language
  choice did not react to the keyboard).
- **A log on Linux too**: `emuji.log` in `~/.local/share/emuji`, for bug
  reports, and a line per scan with how many games have a cover.

### New in 0.32.2

- A game moved into another folder of Games (a folder of its own, say)
  starts again: Emuji finds it where it is now instead of failing with
  "file not found". The library also looks again when Emuji comes back to
  the front, so changes made in the file manager show up.
- **Your own cover beside the game**: an image with the game's name, or
  the only image in the game's own folder, becomes its cover.

### New in 0.32.1

- **Remove game** asks what to do with the files: move them to the trash
  (they can still be taken back) or delete them for good, to free the
  space at once. Saves stay either way.

### New in 0.32.0

- **Nintendo 3DS** (experimental), with the Azahar emulator. Games must be
  decrypted dumps of your own cartridges: an encrypted one is named as
  such instead of failing. Emuji's build of Azahar carries no console keys.
  The big top screen sits beside the touch screen, which you tap with the
  mouse; games speak Emuji's language where they can.
- **Remove a game** from the library (right-click → Remove game…): its
  files go to the trash; saves stay.

### Fixed in 0.31.1

- Closing a game (PS3 above all) returns to the library right away: once
  the game is saved, Emuji no longer waits for the emulator's own slow
  shutdown. Quitting Emuji during a game is quicker for the same reason.

### New in 0.31.0

- **Controllers in the menus**: the library, the settings, the dialogs and
  the pause menu all work with a controller: d-pad or left stick to move,
  A / Cross to confirm, B / Circle to go back, L1 / R1 to jump between
  areas. The pause menu opens with PS / Xbox / Home, or Select + Start
  where Windows or Steam keep that button. Keyboard arrows work the same.
- **Console mode**: in full screen the sidebar has Quit (in a window, the
  window's own close button does it).
- **New Linux packages**: Flatpak (Steam Deck and any distribution), AppImage
  and Fedora RPM, beside the .deb.
- PS3 system software: a download Sony's server drops is tried again.

### New in 0.30.12

- The **Add BIOS** button leaves the library once the PS1 and PS2 BIOS are
  both in place (checked on disk at every start, so also after an update),
  and comes back if one goes missing. Settings → Library and folders keeps
  an Add BIOS row, to add another one.

### Fixed in 0.30.11

- PS Vita system software: Sony's update servers have no valid HTTPS
  certificate, so the files come over HTTP; Emuji now checks them against
  the known SHA-256 of version 3.74, the last one Sony will release. PS3
  updates still change: their size limit and header are checked, and the
  emulator checks Sony's signature when it installs them.

### Fixed in 0.30.10 (security review)

- A PS3 or Vita game's title (from its PARAM.SFO) can no longer name a path:
  saves and covers stay in their folders whatever the title says.
- Damaged or crafted disc images (CSO, CHD) and quick saves can't make
  Emuji allocate huge amounts of memory.
- PS3 and Vita system software is fetched over HTTPS when Sony's servers
  answer it, with a size limit and, for the Vita, the exact size Sony lists.
- A LibCrypt `.sbi` is written beside a game only if it is a well-formed one.
- Importing an `EBOOT.PBP` from a folder like Downloads takes only the game,
  not the other files there.
- Archives: a limit on files, on compression ratio and on disk space, so a
  "zip bomb" can't fill the disk.
- Onboarding: going back from the BIOS page and choosing another folder
  checks the BIOS again.

### New in 0.30.9

- **First start, step 3: console BIOS.** PS1 and PS2 BIOS are asked for
  right away (Load or Skip, with an example of the file names); skipping
  explains that those games won't start until the BIOS is added. The setup
  goes on once each console is loaded or skipped.

### New in 0.30.8

- PS Vita and PS3 games whose images are encrypted in their folder (a Vita
  dump with `sce_pfs`) take their cover from the copy the emulator installs,
  once the game has been started: the cover appears when you leave the game.

### New in 0.30.7

- PS3 and PS Vita covers from the game's own art also for games kept as a
  `.vpk`, or as a `.pkg` once the emulator has installed it; the log says
  when a game has neither a box nor art of its own.

### New in 0.30.6

- **PS3 and PS Vita covers**: the cover archive Emuji uses has few boxes for
  these two consoles. A game without one now shows its own art, read from the
  game's files (the Vita's start screen, the PS3's title icon).

### New in 0.30.5

- **PS3 and PS Vita**: the console's system software is downloaded by Emuji
  from Sony's official update servers the first time a game starts (a few
  hundred MB). Nothing to find or add by hand.
- **PlayStation and PlayStation 2**: a game whose BIOS is missing asks for it
  in a window that explains why Emuji can't provide it, with an Add BIOS
  button: once added, the game starts.

### New in 0.30.4

- **PlayStation, LibCrypt**: some European discs (Hogs of War, Spyro 2 and 3,
  Ape Escape, Final Fantasy IX...) need a small `.sbi` file that a .bin/.cue
  copy doesn't have. Emuji now fetches it from Redump's database before the
  game starts and puts it next to the disc: nothing to do. Added by hand,
  a `.sbi` also goes next to its game.
- **Add BIOS** button in the library, next to Add games: the BIOS or system
  software files you have go where the emulators look for them.

### Fixed in 0.30.3

- Windows: the emulator of each game keeps its own log,
  `%LOCALAPPDATA%\emuji\emuji-core.log`, with what the emulator reports when
  a game doesn't start.
- Windows: game paths are handed to the emulators in UTF-8, as they expect
  (names with accents or other non-English letters).

### Fixed in 0.30.2

- **Windows**: every emulator was refused as "damaged" after downloading
  (the check expected a Linux library). Each emulator is now downloaded and
  loaded on Windows by the automatic checks before a release.

### Fixed in 0.30.1

- **Windows**: 0.30.0 did not open at all (Qt's QML modules were looked for
  outside the unpacked folder). Each Windows package is now started by the
  automatic checks before release.
- Windows: if Emuji can't start, it now says why, and keeps a log in
  `%LOCALAPPDATA%\emuji\emuji.log` to attach to a report.
- A `.cue` or `.m3u` can no longer bring files from other folders into the
  resume check.

### New in 0.30.0

- **Windows** build: same app, same folders, same automatic setup.
- **PS3** (RPCS3) and **PS Vita** (Vita3K), *experimental*: their system
  software comes from Sony's servers. No quick saves on these two systems (the games' own saves work).
- **Vulkan** support for emulators that use it.

### Beta

Tested on few computers so far. Reports from yours (GPU, Windows or Linux
version, what happened) are the most useful help:
[open a report](https://github.com/giorgiopasq/emuji/issues/new/choose).

Emuji brings no games, BIOS or keys: use your own.
