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
- **KDE first**, Linux first. Windows comes later; macOS has OpenEmu.

## What never goes in

No games, BIOS files, firmware, encryption keys or cover images in the
repository, and no links to them in issues, pull requests or code. Emuji
does not tell anyone where to find them. Issues or pull requests that do
are closed.

## Pull requests

- Build and run the checks before opening it:

  ```
  cmake -S . -B build -G Ninja && cmake --build build
  cmake --build build --target importer_check fakevk && ctest --test-dir build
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
