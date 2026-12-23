# security policy

pebble isle runs as unsigned homebrew on a modded wii or in an emulator. it reads and writes only its own
folder on the sd card or usb drive (`sd:/pebble/` or `usb:/pebble/`) and, when the player asks, reads the
console's mii database.

## reporting a vulnerability

please report privately through
[github security advisories](https://github.com/sunnypatell/pebble-isle/security/advisories/new), not in a
public issue. useful reports include the build or commit, where it ran (console model and system menu
version, or dolphin version), and the steps or the file that triggers it.

issues of particular interest: anything that could corrupt console storage beyond that folder, crashes
triggered by malformed save files or mii data, and anything that could brick or soft-lock a console.

## supported versions

only the latest release and `main` are supported.
