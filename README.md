This emulator was the starting point for the [Baffa-2 Homebrew Microcomputer Project](https://baffa-2.baffasoft.com.br/).
- **CP/M Disk Manager**: a companion tool for managing CP/M disk images, available at [github.com/abaffa/cpm_disk_manager](https://github.com/abaffa/cpm_disk_manager).
The project can be compiled with **GCC/MinGW** or **Microsoft Visual C++**. See [BUILDING.md](BUILDING.md) for detailed instructions.

# Baffa-2 Emulator

A C++ emulator for the Baffa-2 family of homebrew computers, running RomWBW / CP/M with the
output on an ANSI terminal, sound, video and a WiFi-modem emulation.

Two machines are built into the same program:

| Machine | CPU | Start with |
|---|---|---|
| **Baffa 2+** (Baffa CPM SBC2 Rev.0) | Zilog Z8S180 @ 18.432 MHz | `baffa2emu` (default) |
| **Baffa-2 Z80** (RC2014-style backplane, 512K ROM/RAM, BaffaVision set) | Zilog Z80 @ 7.3728 MHz | `baffa2z80`, or `baffa2emu --z80` |

## Features

- **CPU**: Z8S180 with MMU, ASCI0/1, PRT, DMA and CSIO (core from z180emu / MAME), or Z80
  (superzazu/z80). Both cores pass ZEXDOC (the Z180 traps on the undocumented opcodes, as the
  real chip does).
- **Console** on serial 0 through the host terminal (ANSI/VT100), so no graphics are needed.
- **WiFi modem** on serial 1: Hayes AT emulation over TCP (dial out with `ATDT host:port`,
  answer incoming calls), or a real ESP32 on a host serial port.
- **Storage**: SD card through the Z180 CSIO (Baffa 2+) or CompactFlash in 8-bit IDE mode (Z80),
  using RomWBW disk images (hd1k / hd512).
- **Sound**: YM2149 / AY-3-8910 and a dual SN76489 card (left/right), mixed in stereo, played
  through SDL2, native Windows waveOut, or recorded to WAV.
- **Video**: optional TMS9918A card in an SDL2 window (Graphics I/II, Multicolor, Text, sprites).
- **BaffaVision Gameport**: ColecoVision-style controllers mapped to the keyboard of the video window.
- **DS1302 RTC** (host time), **SST39SF040 flash** with in-system programming.

## Building

### Linux / macOS / WSL

```sh
sudo apt install build-essential cmake libsdl2-dev      # macOS: brew install cmake sdl2
cmake --preset default
cmake --build build -j
```

SDL2 is optional. Without it the emulator still runs; there is no TMS9918 window and the audio
can only be recorded with `--wav` (on Windows the native waveOut backend is used instead).

### Windows - Microsoft Visual C++ (Visual Studio 2022)

Install the workload **"Desktop development with C++"** (it includes CMake and vcpkg).

- **Open Folder** (recommended): *File → Open → Folder…*, pick this folder, select the preset
  **"Visual Studio 2022 x64 (SDL2 via vcpkg)"** and build. vcpkg fetches SDL2 from
  `vcpkg.json`. The preset **"(no SDL2 …)"** builds without it.
- **Command line** (Developer PowerShell for VS 2022):
  ```powershell
  cmake --preset vs2022             # or vs2022-nosdl
  cmake --build --preset vs2022-release
  ```
- **Hand-made .vcxproj**: add every `.cpp` in `src` and its subfolders, plus
  `third_party/z180emu/{z180.c, z180asci.c, z80daisy.c, z80scc.c, z180_glue.c}` and
  `third_party/z80/z80.c`. Do **not** add the other `.c` files in `third_party/z180emu`
  (they are included by `z180.c`) nor the files in `tests`. Settings: include directory `src`,
  C language standard ISO C11, C++17, no precompiled headers, defines
  `_CRT_SECURE_NO_WARNINGS;NOMINMAX;WIN32_LEAN_AND_MEAN`. For the video window and SDL2 audio
  also define `HAVE_SDL2` and link `SDL2.lib`. `ws2_32.lib` and `winmm.lib` are linked
  automatically. Define `BAFFA_DEFAULT_Z80` to make the executable start as the Z80 machine.

### Windows - GCC / MinGW

With MSYS2 (`pacman -S mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-SDL2`):

```sh
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build -j
```

## Running

```sh
baffa2emu --rom baffa2plus.rom --sd hd1k_combo.img                 # Baffa 2+ (Z180)
baffa2z80 --rom RCZ80_std.rom  --cf hd1k_combo.img --tms           # Baffa-2 Z80 with video
```

Keys in the terminal: **Ctrl-] q** quits, **Ctrl-] r** resets, **Ctrl-] Ctrl-]** sends 1Dh.
Ctrl-C goes to the guest.

### Command-line parameters

| Parameter | Description |
|---|---|
| `--rom FILE` | 512 KB ROM image (RomWBW) loaded into the SST39SF040 flash |
| `--z80` / `--z180` | select the Baffa-2 Z80 machine or the Baffa 2+ (Z180) |
| `--z80-clock HZ` | Z80 clock (default 7372800) |
| `--sd FILE`, `--cf FILE` | disk image: SD card (Z180) or CompactFlash (Z80). Must be writable |
| `--sd-log FILE` | trace every SD / IDE command and response to FILE |
| `--rom-write` | ROM write enabled (JP16 on the 2+); flash changes are saved back to `--rom` |
| `--modem-listen N` | the emulated modem accepts incoming TCP calls on port N |
| `--modem-tty DEV` | use a real ESP32 on a host serial port (`/dev/ttyUSB0`, `COM3`) |
| `--swap-ports` | terminal on serial 1 and modem on serial 0 |
| `--wav FILE` | record the audio (YM2149 + SN76489) to a WAV file instead of playing it |
| `--psg-base HEX` | Z180: YM2149 base set by JP18 (default `60`) |
| `--tms` | add the TMS9918 card, shown in an SDL2 window |
| `--tms-port HEX` | put the TMS9918 at a single port pair instead (e.g. `98` = 98h/99h) |
| `--tms-int nmi\|int` | Z80: VDP interrupt on /NMI (ColecoVision, default) or /INT |
| `--scale N` | TMS9918 window scale (default 3) |
| `--no-sn` | remove the SN76489 sound card |
| `--sn-ports A,B[/M]` | SN76489 #1/#2 ports and decode mask (default `FF,FB/E4`; e.g. `00,01`) |
| `--no-gameport` | remove the BaffaVision Gameport |
| `--no-throttle` | run as fast as possible instead of real time |
| `--trace FILE` | log every executed PC (logical and physical address) |
| `--psg-test` | play a scale on the YM2149 (no CPU, no ROM needed) |
| `--sn-test` | play notes on SN76489 #1 (left) and #2 (right) |
| `--tms-test` | show TMS9918 colour bars and a moving sprite |
| `--modem-test` | talk to the modem emulator directly from the terminal |

## Baffa 2+ (Z8S180)

### Memory (decoded by A19)

| Physical | Device |
|---|---|
| 00000h–7FFFFh | SST39SF040 flash, 512 KB |
| 80000h–FFFFFh | AS6C4008 RAM, 512 KB |

The 64 KB logical space is mapped by the Z180 MMU (CBAR / BBR / CBR).

### I/O (external decoders use A7–A0 only)

| Port | Device |
|---|---|
| 0Ch W | DS1302 latch (b4 CE, b5 /WE, b6 CLK, b7 DIN) and SD /CS (b2) |
| 0Eh W | DS1302 latch and status LED (b0, 0 = on) |
| 0Ch/0Eh R | DS1302 data (b0) |
| 60h / 68h | YM2149: write data / select register (68h read = data), JP18 base |
| A0h–BFh | TMS9918 card (B0h–BFh + mirror), A0 = MODE, /INT → /INT0 |
| E0h–FFh W | SN76489 #1 at FFh (left), #2 at FBh (right), decode mask E4h |
| 80h–9Fh, C0h–DFh W / E0h–FFh R | BaffaVision Gameport |
| ICR base | Z180 internal registers (00h at reset, C0h under RomWBW) |

Serial: ASCI0 = console, ASCI1 = modem. SD card on the CSIO (LSB first, bit reversed by
RomWBW). The closest stock RomWBW configuration is `SCZ180_sc126_std` (RTC 0Ch, LED 0Eh,
Z180 registers at C0h, SD mode SC, AY mode RCZ180).

**Note on port conflicts**: the Z180 answers internally only when A15–A8 = 0. With the internal
registers at C0h–FFh, `OUT (0FFh),A` with A = 00h writes the ICR instead of the SN76489, and
`OUT (0C0h),A` with A = 00h writes CNTLA0. The emulator reproduces this, as on the real
hardware. Use `OUT (C),A` with B ≠ 0 to reach the cards in that range.

## Baffa-2 Z80 (512K ROM/RAM, BaffaVision + CP/M)

### Memory

512 KB ROM + 512 KB RAM module with a Zeta-2 style pager (RomWBW `MM_Z2`): ports 78h–7Bh
select the 16 KB page of logical banks 0–3 (pages 0–31 ROM, 32–63 RAM), port 7Ch bit 0
enables paging. At reset paging is off and 0000h–FFFFh reads the first 64 KB of ROM.

### I/O

| Port | Device | RomWBW (RCZ80) |
|---|---|---|
| 10h–17h | CompactFlash, 8-bit IDE | `IDEMODE_RC` |
| 78h–7Ch | memory pager | `MM_Z2` |
| 80h–83h | Z80 SIO/2: A ctrl, A data, B ctrl, B data (A = console, B = modem) | `SIOMODE_RC` |
| A0h–BFh | TMS9918 → /NMI (ColecoVision style) | `TMSMODE_COLECO` (BEh/BFh) |
| C0h | DS1302 RTC | `DSRTCMODE_STD` |
| D8h / D0h | YM2149 register / data | `AYMODE_RC2014` |
| E0h–FFh | SN76489 FFh / FBh (write), gameport (read) | `SNMODE_RC` |
| 80h–9Fh, C0h–DFh | gameport mode latch (write only) | — |

Interrupts: SIO on /INT (IM1, or IM2 with the WR2 vector and "status affects vector");
TMS9918 on /NMI (`--tms-int int` moves it to /INT). Writes to the SIO, RTC or YM2149 also
toggle the gameport mode, which causes no bus contention; only reads in E0h–FFh must be
exclusive to the gameport.

## Expansion cards (both machines)

### SN76489 sound card
Two SN76489AN at 3.579545 MHz. Recommended (ColecoVision-compatible) jumpers: SN #1 at FFh
(left channel), SN #2 at FBh (right channel). The card decodes A7–A5 = 111 and A2, so #1
answers E4–E7h, EC–EFh, F4–F7h, FC–FFh and #2 the remaining E0h–FBh addresses. Use
`--sn-ports` for other jumper settings.

### TMS9918A video
Ports B0h–BFh with a mirror at A0h–AFh (A0 selects data / control). Graphics I, Graphics II,
Multicolor and 40×24 Text modes, sprites with the 4-per-line limit, 5th-sprite and collision
flags. Shown in an SDL2 window; keys typed in the window go to the console (serial 0).

### BaffaVision Gameport

| Access | Function |
|---|---|
| OUT 80h–9Fh | keypad mode, secondary trigger |
| OUT C0h–DFh | joystick mode, primary trigger |
| IN E0h–FFh | read; A1 = 0 player 1 (FCh), A1 = 1 player 2 (FFh) |

Data (active low): D0–D3 up/right/down/left or keypad code, D4 ALT, D5 QUADA (1),
D6 trigger, D7 QUADB (0). Keyboard mapping in the video window (only while it has focus):

| Key | Controller |
|---|---|
| 1–9, 0 | keypad S1–S9, S10 |
| `-` / `=` | keypad S11 / S12 |
| arrows | joystick 1 |
| Space | primary trigger (read after OUT C0h) |
| Z | secondary trigger (read after OUT 80h) |
| F12 | toggle game keys ↔ typing to the console |

## WiFi modem emulation (serial 1)

| Command | Function |
|---|---|
| `AT`, `ATZ`, `AT&F`, `ATI` | attention, reset, defaults, identification |
| `ATE0/1`, `ATV0/1`, `ATQ0/1` | echo, verbose results, quiet |
| `ATDT host[:port]` | connect over TCP (default port 23) |
| `ATA`, `ATS0=n` | answer an incoming call, auto-answer after n rings |
| `+++`, `ATH`, `ATO` | command mode (1 s guard), hang up, back online |
| `ATNET0/1` | telnet IAC handling off / on (default on) |

With `--modem-listen 6400`, a `telnet <host> 6400` from another computer makes the modem send
`RING` to the guest; `ATA` (or `ATS0=1`) answers and the connection becomes transparent.

## Tests

```sh
./build/test_devices        # Z180 board: MMU, SD via CSIO, RTC, PSG, PRT, ASCI, TMS9918, SN76489
./build/test_z80board       # Z80 board: pager, SIO/2, CompactFlash, TMS NMI, shared ports
./build/test_gameport       # SDL key mapping -> gameport (needs SDL2, runs headless)
./build/zexrun  zexdoc.com  # Z180 core
./build/zexrun_z80 zexdoc.com
```
`tests/make_zexdoc_z180.py` removes from zexdoc the two tests that use undocumented Z80 opcodes,
which trap on a Z180.

## Source layout

```
src/
  main.cpp              front end: options, real-time loop, terminal, audio, video
  machine.h/.cpp        common base: ROM/RAM, RTC, YM2149, TMS9918, SN76489, gameport
  board.h/.cpp          Baffa 2+ (Z180) glue logic
  board_z80.h/.cpp      Baffa-2 Z80: Z2 pager, SIO/2, CompactFlash
  core/                 Z180 and Z80 CPU wrappers, serial interface
  dev/                  flash, DS1302, SD, CF, SIO, AY8910, SN76489, TMS9918, gameport, modem
  host/                 terminal (POSIX / Windows console), TCP, audio, SDL2 video
third_party/
  z180emu/              Z180 core (GPL-2.0-or-later), with local patches listed in PATCHES.md
  z80/                  Z80 core (MIT)
tests/
```

## Credits

- Z180 core: [z180emu](https://github.com/mtdev79/z180emu) by Michal Tomek, from the MAME Z180
  core by Juergen Buchmueller — GPL-2.0-or-later. Local fixes in `third_party/z180emu/PATCHES.md`.
- Z80 core: [superzazu/z80](https://github.com/superzazu/z80) by Nicolas Allemand — MIT.
- [RomWBW](https://github.com/wwarthen/RomWBW) by Wayne Warthen, the firmware these machines run.

-----BEGIN LICENSE NOTICE-----

Baffa-2 Emulator

Copyright (C) 2022-2023 Augusto Baffa, (baffa2.baffasoft.com.br)

This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with this program; if not, write to the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.

-----END LICENSE NOTICE-----
