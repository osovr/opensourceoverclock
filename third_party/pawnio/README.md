# PawnIO files (not stored in this repository)

"Full sensors" mode uses the PawnIO driver by namazso. Its installer and signed modules are binaries
under their own licences, so they are not committed here. Put them in this folder before running
`tools/package.sh`, or next to `opensourceoverclock.exe` in a folder named `pawnio`:

- `PawnIO_setup.exe`: the official installer, from https://pawnio.eu/ (source: https://github.com/namazso/PawnIO)
- `*.bin` (`IntelMSR`, `AMDFamily17`, `IntelMCHBAR`, `SmbusI801`, `DellSMM`, `LpcACPIEC`): from the
  `release` zip on https://github.com/namazso/PawnIO.Modules/releases
- `LICENSE-PawnIO.Modules.txt`: the LGPL-2.1 text that ships in that release

OSOVR works without any of this in driver-free mode.
