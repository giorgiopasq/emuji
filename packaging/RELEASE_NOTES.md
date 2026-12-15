Emuji **0.30.0**, public beta: the first release for Windows as well as Linux.

### Downloads

- **Linux** (Ubuntu 24.04, Debian, TUXEDO OS, Kubuntu...): `emuji_0.30.0_amd64.deb`:
  `sudo apt install ./emuji_0.30.0_amd64.deb`
- **Windows** 10 / 11, 64 bit: `Emuji-0.30.0-windows-x64.zip`: unpack it anywhere and
  open `emuji.exe`. The program is not signed yet: SmartScreen may ask for
  confirmation (More info → Run anyway).

The emulators are downloaded by Emuji the first time a system is used, from
[emuji-cores](https://github.com/giorgiopasq/emuji-cores) (built from source, sources published beside them).

### New

- **Windows** build: same app, same folders, same automatic setup.
- **PS3** (RPCS3) and **PS Vita** (Vita3K), *experimental*: they need the
  console's system software, downloaded from the PlayStation website and added
  with *Add games*. No quick saves on these two systems (the games' own saves work).
- **Vulkan** support for emulators that use it.

### Beta

Tested on few computers so far. Reports from yours (GPU, Windows or Linux
version, what happened) are the most useful help:
[open a report](https://github.com/giorgiopasq/emuji/issues/new/choose).

Emuji brings no games, BIOS or keys: use your own.
