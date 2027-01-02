# Contributing to Emuji

Emuji is in **public beta**. Bug reports from different hardware are the most
useful help right now: other GPUs, laptops, handhelds, Wayland and X11.

## What Emuji is

An emulation frontend for people who don't want to configure anything, in
the spirit of OpenEmu on the Mac.

- **Zero settings.** The right value for each system and game lives in the
  code (`data/systems.json`, per-game `gameOptions`), not in a menu. A
  change that adds an option for the user to pick will usually be declined;
  a change that makes Emuji pick the right value on its own is welcome.
- **Sony and Nintendo only**, one curated emulator per system. No Switch.
- **KDE first**, Linux first. Windows and macOS get the same Emuji, built and
  checked with it.

## What never goes in

No games, BIOS files, firmware, encryption keys or cover images in the
repository, and no links to them in issues, pull requests or code. Emuji
does not tell anyone where to find them. Issues or pull requests that do
are closed.

## Pull requests

- Build and run the checks before opening it:

  ```
  cmake -S . -B build -G Ninja && cmake --build build
  cmake --build build --target checks && ctest --test-dir build
  ```

  The same runs on GitHub for every pull request.
- One change per pull request, with how you tested it (system, game,
  distribution, GPU).
- Visible text goes through `tr()` / `qsTr()`; update the translations with
  `cmake --build build --target update_translations`.
- Commit messages say what changes for the player, in plain English.
- Contributions are under the GPL-3.0-or-later, like the rest of Emuji.

Pull requests are reviewed with the help of AI tools and decided by the
maintainer.

## Supporting Emuji

If you'd like to support the work: [Liberapay](https://liberapay.com/giorgiopasq) or [Ko-fi](https://ko-fi.com/giorgiopasq).

## Release files: names that must not change

[emuji.org](https://emuji.org) updates itself by reading the GitHub releases.
It expects the tag `vX.Y.Z` and these six files:

- `Emuji-X.Y.Z-windows-x64-setup.exe`
- `Emuji-X.Y.Z-windows-x64.zip`
- `Emuji-X.Y.Z-x86_64.flatpak`
- `Emuji-X.Y.Z-x86_64.AppImage`
- `emuji_X.Y.Z_amd64.deb`
- `emuji-X.Y.Z-1.x86_64.rpm`

Renaming or dropping one leaves the site on the previous version: don't,
without agreeing it with the maintainer first. Adding other files is fine.
Those added so far: `emuji-X.Y.Z-1.opensuse.x86_64.rpm`; for ARM
`Emuji-X.Y.Z-windows-arm64-setup.exe`, `Emuji-X.Y.Z-windows-arm64.zip`,
`Emuji-X.Y.Z-aarch64.flatpak`, `Emuji-X.Y.Z-aarch64.AppImage`,
`emuji_X.Y.Z_arm64.deb`, `emuji-X.Y.Z-1.aarch64.rpm`,
`emuji-X.Y.Z-1.opensuse.aarch64.rpm`; for Macs `Emuji-X.Y.Z-macos-arm64.dmg`.
The release job checks the six names, and never replaces the files of a
version already published.
