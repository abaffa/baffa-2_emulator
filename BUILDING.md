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