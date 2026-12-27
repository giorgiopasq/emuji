# Security

Emuji runs emulators and reads files from anywhere, so reports are welcome and
come first.

## How to report

**Please don't open a public issue for a vulnerability.** Use GitHub's private
reporting: on the [Security page](https://github.com/giorgiopasq/emuji/security)
of this repository, **Report a vulnerability**. Only the maintainer sees it.

Say which version, on which system, and how to reproduce it. Please attach no
games, BIOS or keys: describe the file, or make a small one that shows the
problem.

## What counts

- A file (game, archive, playlist, save, cover) that makes Emuji write outside
  its folders, run code, or read what it shouldn't.
- The downloads: emulators, firmware, covers, the notice of a new version.
- The problem report: what it sends, and to whom.
- The packages and how they are built.

A flaw in an emulator itself is best reported to its authors, whom the README
names; tell us too, so that a fixed build can be published.

## Versions

Emuji is a beta: only the latest version gets fixes.

## What is there already

- Emulators run in a process of their own. That keeps a crash away from Emuji;
  it is not a sandbox: they have the user's permissions.
- Every download is over HTTPS or has a checksum known beforehand. The
  checksums of the emulators are in the index of
  [emuji-cores](https://github.com/giorgiopasq/emuji-cores), over HTTPS; the
  index is not signed yet.
- The packages carry an attestation of where they were built:
  `gh attestation verify <file> --repo giorgiopasq/emuji`.
