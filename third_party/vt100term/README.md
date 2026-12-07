# VT100 Term (terminal firmware code, for `--vt100`)

The terminal emulation of VT100 Term, the RP2040 VGA terminal (640x480, 80x30) used on
the Baffa computers, compiled for the PC:

* `src/term`, `src/video`, `src/gfx`, `fonts`: copied from the firmware sources
  (parser, screen, character sets, renderer, palette, fonts, graphics extension). Without
  `VT_TARGET` they build the portable C renderer and run graphics frames at once.
* `vt100_host.c/.h`: the glue used by `src/host/vt100.cpp`: bytes in, key sequences and
  answers out, a 640x480 ARGB picture. One terminal per process (the firmware keeps its
  state in globals). Graphics frame answers (`06 n`) are released one per 60 Hz tick, as
  the real terminal does in its vertical blanking.
* Changes to the firmware files: `fonts/font.h`, `src/term/cell.h` and
  `src/video/video_tables.h` define `__attribute__(x)` as nothing for MSVC (the GCC
  attributes for packing, alignment and inlining are not needed on a PC).

The command reference of the terminal is in its project, `docs/VT_COMMANDS.md`.
