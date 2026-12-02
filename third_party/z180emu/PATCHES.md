# z180emu in baffa2emu

Upstream: https://github.com/mtdev79/z180emu (commit 32592c7, 2021-07-28), GPL-2.0-or-later.
Core by Juergen Buchmueller (MAME Z180 v0.3), C port and ASCI/Z182 work by Michal Tomek.

Only the CPU part is vendored (`z180/` upstream). Line endings were converted CRLF → LF.

## Local changes (all marked `baffa2emu` in the source)

| File | Change | Why |
|---|---|---|
| `z80common.h` | `int VERBOSE;` → `extern int VERBOSE;` (defined in `z180_glue.c`) | gcc ≥ 10 defaults to `-fno-common`: upstream fails to link (multiple definition) |
| `z80common.h` | `logerror` → `fprintf(stderr, …)` | stdout is the guest terminal |
| `z80common.h` | `isascii()` fallback for MSVC | not available in MSVC strict C (`/std:c11`) |
| `z180.c` | CNTR write with TE/RE performs the byte through `z180_csio_hook`, clears TE/RE, sets EF, raises the CSIO interrupt if EIE | upstream only stores CNTR/TRDR: no CSIO transfers, so no SD card |
| `z180.c` | TRDR read/write clears EF (and the pending CSIO interrupt) | Z180 datasheet behaviour |
| `z180.c` | TRDR read used `logerror` unconditionally → `LOG` | it printed on every SD byte |
| `z180.c` | new `cpu_get_icount_z180()` | the glue needs clocks executed per slice |
| `z180.h` | declarations for the two additions above | |
| `z180asci.c` | BRG timer reloads when it is 0 or above the divisor | it started at 0 and wrapped (uint16): ~65 536 ticks of silence after reset |
| `z180asci.c` | reset with /CTS and /DCD0 asserted (`m_cts = m_dcd = 1`) | Baffa 2+ ties /DCD0 low (JP9); with `m_dcd = 0` and RIE set, ASCI0 interrupts never stop |
| `z180asci.c` | CNTLA.RTS0, CNTLB.CTS and STAT0.DCD0 read into their own bits | upstream OR-ed `!line` into bit 0 (STAT0 bit 0 is TIE) |

## Not used from upstream
Board files (`p112.c`, `markiv.c`), `sconsole.h`, `z180dbg.h`, FDC/IDE/8250, the DS1302 model
(baffa2emu has its own). `z180dasm.c` is vendored for a future debugger but not compiled yet.

## Glue (`z180_glue.c`, ours)
- Memory and I/O callbacks into the C++ `Board`.
- `debugger_instruction_hook` (required by the core) counts instructions and feeds an optional tracer.
- ASCI bit clock: upstream boards tick the channel timers every 16 *instructions*; the glue
  ticks them every 16 *PHI clocks*, so baud rates follow CNTLB/ASEXT correctly.
- ASCI RX is not started while RDR is full, so pasting into the terminal doesn't overrun.
- `z180g_reset()` also resets the ASCI (the core's `cpu_reset_z180` does not).
