# security policy

pebble isle runs as unsigned homebrew on a modded wii or in an emulator. on the sd card or usb drive it reads
and writes only its own folder (`sd:/pebble/` or `usb:/pebble/`). it reads the console's mii database, to put
those miis on the island and in peb studio, and never writes to it. the only thing it can change on the console
itself is the list of paired wii remotes, which the standard remote library keeps up to date.

## reporting a vulnerability

please report privately through
[github security advisories](https://github.com/sunnypatell/pebble-isle/security/advisories/new), not in a
public issue. useful reports include the build or commit, where it ran (console model and system menu
version, or dolphin version), and the steps or the file that triggers it.

issues of particular interest: anything that could corrupt console storage beyond that folder, crashes
triggered by malformed save files or mii data, and anything that could brick or soft-lock a console.

## supported versions

only the latest release and `main` are supported.
