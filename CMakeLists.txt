cmake_minimum_required(VERSION 3.21)   # C_STANDARD 11 -> /std:c11 on MSVC
project(baffa2emu C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS
                          NOMINMAX WIN32_LEAN_AND_MEAN)
  add_compile_options(/utf-8 /MP)
  set(WARN_FLAGS /W3)
  set(QUIET_FLAGS /w)
else()
  set(WARN_FLAGS -Wall -Wextra)
  set(QUIET_FLAGS -w)
endif()

# ---------------------------------------------------------------------------
# Z180 core: z180emu by Michal Tomek (GPL-2.0-or-later), from Juergen Buchmueller's MAME core.
# z180.c #includes the opcode files (z180op.c, z180cb.c, z180dd.c, z180ed.c, z180fd.c, z180xy.c).
add_library(z180emu STATIC
  third_party/z180emu/z180.c
  third_party/z180emu/z180asci.c
  third_party/z180emu/z80daisy.c
  third_party/z180emu/z80scc.c
  third_party/z180emu/z180_glue.c)
target_include_directories(z180emu PRIVATE third_party/z180emu)
target_compile_options(z180emu PRIVATE ${QUIET_FLAGS})   # upstream C89 code: silence its warnings

# ---------------------------------------------------------------------------
# Z80 core: superzazu/z80 (MIT)
add_library(z80core STATIC third_party/z80/z80.c)
target_compile_options(z80core PRIVATE ${QUIET_FLAGS})

set(EMU_SOURCES
  src/main.cpp
  src/machine.cpp
  src/board.cpp
  src/board_z80.cpp
  src/core/z180_cpu.cpp
  src/core/z80_cpu.cpp
  src/dev/esp_modem.cpp
  src/dev/tms9918.cpp
  src/host/terminal.cpp
  src/host/audio.cpp
  src/host/video.cpp)

# baffa2emu: Baffa 2+ (Z180) by default, --z80 for the Baffa-2 Z80
# baffa2z80: same program, Baffa-2 Z80 by default
find_package(Threads REQUIRED)
add_executable(baffa2emu ${EMU_SOURCES})
add_executable(baffa2z80 ${EMU_SOURCES})
target_compile_definitions(baffa2z80 PRIVATE BAFFA_DEFAULT_Z80)
foreach(t baffa2emu baffa2z80)
  target_include_directories(${t} PRIVATE src)
  target_compile_options(${t} PRIVATE ${WARN_FLAGS})
  target_link_libraries(${t} PRIVATE z180emu z80core Threads::Threads)
  if(WIN32)
    target_link_libraries(${t} PRIVATE ws2_32 winmm)
  endif()
endforeach()

# Optional SDL2 for real-time PSG audio
#   Linux: apt install libsdl2-dev   macOS: brew install sdl2   Windows: vcpkg (see vcpkg.json)
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND)
  find_package(SDL2 QUIET)
endif()
if(TARGET SDL2::SDL2)
  set(SDL_TARGET SDL2::SDL2)
elseif(TARGET SDL2::SDL2-static)
  set(SDL_TARGET SDL2::SDL2-static)
endif()
if(SDL_TARGET)
  foreach(t baffa2emu baffa2z80)
    target_compile_definitions(${t} PRIVATE HAVE_SDL2)
    target_link_libraries(${t} PRIVATE ${SDL_TARGET})
  endforeach()
  message(STATUS "SDL2 audio enabled (${SDL_TARGET})")
  add_executable(test_gameport tests/test_gameport.cpp src/machine.cpp src/board.cpp src/core/z180_cpu.cpp
                 src/dev/tms9918.cpp src/host/video.cpp)
  target_include_directories(test_gameport PRIVATE src)
  target_compile_definitions(test_gameport PRIVATE HAVE_SDL2)
  target_link_libraries(test_gameport PRIVATE z180emu ${SDL_TARGET})
else()
  message(STATUS "SDL2 not found: PSG audio only via --wav")
endif()

# ---------------------------------------------------------------------------
# Tests
add_executable(test_devices tests/test_devices.cpp src/machine.cpp src/board.cpp src/core/z180_cpu.cpp src/dev/tms9918.cpp)
target_include_directories(test_devices PRIVATE src)
target_link_libraries(test_devices PRIVATE z180emu)

add_executable(zexrun tests/zexrun.cpp src/core/z180_cpu.cpp)
target_include_directories(zexrun PRIVATE src)
target_link_libraries(zexrun PRIVATE z180emu)

add_executable(zexrun_z80 tests/zexrun_z80.cpp src/core/z80_cpu.cpp)
target_include_directories(zexrun_z80 PRIVATE src)
target_link_libraries(zexrun_z80 PRIVATE z80core)

add_executable(test_z80board tests/test_z80board.cpp src/machine.cpp src/board_z80.cpp
               src/core/z80_cpu.cpp src/dev/tms9918.cpp)
target_include_directories(test_z80board PRIVATE src)
target_link_libraries(test_z80board PRIVATE z80core)

# Visual Studio: start baffa2emu with F5
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT baffa2emu)
