cmake_minimum_required(VERSION 3.21)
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

# Z180 CPU core
add_library(z180emu STATIC
  third_party/z180emu/z180.c
  third_party/z180emu/z180asci.c
  third_party/z180emu/z80daisy.c
  third_party/z180emu/z80scc.c
  third_party/z180emu/z180_glue.c)
target_include_directories(z180emu PRIVATE third_party/z180emu)
target_compile_options(z180emu PRIVATE ${QUIET_FLAGS})

# Z80 CPU core
add_library(z80emu STATIC third_party/z80/z80.c)
target_include_directories(z80emu PUBLIC third_party/z80)
target_compile_options(z80emu PRIVATE ${QUIET_FLAGS})

# Portable VT100 terminal firmware
add_library(vt100term STATIC
  third_party/vt100term/vt100_host.c
  third_party/vt100term/src/term/charset.c
  third_party/vt100term/src/term/screen.c
  third_party/vt100term/src/term/term.c
  third_party/vt100term/src/gfx/gfx.c
  third_party/vt100term/src/video/fonts.c
  third_party/vt100term/src/video/glyphs.c
  third_party/vt100term/src/video/palette.c
  third_party/vt100term/src/video/render.c
  third_party/vt100term/fonts/mono8_cp437.c
  third_party/vt100term/fonts/mono8_nupetscii.c
  third_party/vt100term/fonts/olivetti_thin_cp437.c
  third_party/vt100term/fonts/olivetti_thin_nupetscii.c)
target_include_directories(vt100term PUBLIC
  third_party/vt100term
  third_party/vt100term/src
  third_party/vt100term/fonts)
target_compile_options(vt100term PRIVATE ${QUIET_FLAGS})
if(UNIX)
  target_link_libraries(vt100term PUBLIC m)
endif()

# Shared machine implementation
add_library(baffa_machine STATIC
  src/board.cpp
  src/board_z80.cpp
  src/machine.cpp
  src/core/z180_cpu.cpp
  src/core/z80_cpu.cpp
  src/dev/tms9918.cpp)
target_include_directories(baffa_machine PUBLIC src)
target_compile_options(baffa_machine PRIVATE ${WARN_FLAGS})
target_link_libraries(baffa_machine PUBLIC z180emu z80emu)

find_package(Threads REQUIRED)

# Optional SDL2 for audio and video
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND)
  find_package(SDL2 QUIET)
endif()
if(TARGET SDL2::SDL2)
  set(SDL_TARGET SDL2::SDL2)
elseif(TARGET SDL2::SDL2-static)
  set(SDL_TARGET SDL2::SDL2-static)
endif()

add_library(baffa_host STATIC
  src/dev/esp_modem.cpp
  src/host/terminal.cpp
  src/host/audio.cpp
  src/host/video.cpp
  src/host/vt100.cpp)
target_include_directories(baffa_host PUBLIC src)
target_compile_options(baffa_host PRIVATE ${WARN_FLAGS})
target_link_libraries(baffa_host PUBLIC vt100term Threads::Threads)
if(WIN32)
  target_link_libraries(baffa_host PUBLIC ws2_32 winmm)
endif()
if(SDL_TARGET)
  target_compile_definitions(baffa_host PUBLIC HAVE_SDL2)
  target_link_libraries(baffa_host PUBLIC ${SDL_TARGET})
  message(STATUS "SDL2 audio/video enabled (${SDL_TARGET})")
elseif(SDL2_FOUND AND SDL2_LIBRARIES)
  target_compile_definitions(baffa_host PUBLIC HAVE_SDL2)
  target_include_directories(baffa_host PUBLIC ${SDL2_INCLUDE_DIRS})
  target_link_libraries(baffa_host PUBLIC ${SDL2_LIBRARIES})
  message(STATUS "SDL2 audio/video enabled")
else()cmake_minimum_required(VERSION 3.21)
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

# Z180 CPU core
add_library(z180emu STATIC
  third_party/z180emu/z180.c
  third_party/z180emu/z180asci.c
  third_party/z180emu/z80daisy.c
  third_party/z180emu/z80scc.c
  third_party/z180emu/z180_glue.c)
target_include_directories(z180emu PRIVATE third_party/z180emu)
target_compile_options(z180emu PRIVATE ${QUIET_FLAGS})

# Z80 CPU core
add_library(z80emu STATIC third_party/z80/z80.c)
target_include_directories(z80emu PUBLIC third_party/z80)
target_compile_options(z80emu PRIVATE ${QUIET_FLAGS})

# Portable VT100 terminal firmware
add_library(vt100term STATIC
  third_party/vt100term/vt100_host.c
  third_party/vt100term/src/term/charset.c
  third_party/vt100term/src/term/screen.c
  third_party/vt100term/src/term/term.c
  third_party/vt100term/src/gfx/gfx.c
  third_party/vt100term/src/video/fonts.c
  third_party/vt100term/src/video/glyphs.c
  third_party/vt100term/src/video/palette.c
  third_party/vt100term/src/video/render.c
  third_party/vt100term/fonts/mono8_cp437.c
  third_party/vt100term/fonts/mono8_nupetscii.c
  third_party/vt100term/fonts/olivetti_thin_cp437.c
  third_party/vt100term/fonts/olivetti_thin_nupetscii.c)
target_include_directories(vt100term PUBLIC
  third_party/vt100term
  third_party/vt100term/src
  third_party/vt100term/fonts)
target_compile_options(vt100term PRIVATE ${QUIET_FLAGS})
if(UNIX)
  target_link_libraries(vt100term PUBLIC m)
endif()

# Shared machine implementation
add_library(baffa_machine STATIC
  src/board.cpp
  src/board_z80.cpp
  src/machine.cpp
  src/core/z180_cpu.cpp
  src/core/z80_cpu.cpp
  src/dev/tms9918.cpp)
target_include_directories(baffa_machine PUBLIC src)
target_compile_options(baffa_machine PRIVATE ${WARN_FLAGS})
target_link_libraries(baffa_machine PUBLIC z180emu z80emu)

find_package(Threads REQUIRED)

# Optional SDL2 for audio and video
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND)
  find_package(SDL2 QUIET)
endif()
if(TARGET SDL2::SDL2)
  set(SDL_TARGET SDL2::SDL2)
elseif(TARGET SDL2::SDL2-static)
  set(SDL_TARGET SDL2::SDL2-static)
endif()

add_library(baffa_host STATIC
  src/dev/esp_modem.cpp
  src/host/terminal.cpp
  src/host/audio.cpp
  src/host/video.cpp
  src/host/vt100.cpp)
target_include_directories(baffa_host PUBLIC src)
target_compile_options(baffa_host PRIVATE ${WARN_FLAGS})
target_link_libraries(baffa_host PUBLIC vt100term Threads::Threads)
if(WIN32)
  target_link_libraries(baffa_host PUBLIC ws2_32 winmm)
endif()
if(SDL_TARGET)
  target_compile_definitions(baffa_host PUBLIC HAVE_SDL2)
  target_link_libraries(baffa_host PUBLIC ${SDL_TARGET})
  message(STATUS "SDL2 audio/video enabled (${SDL_TARGET})")
elseif(SDL2_FOUND AND SDL2_LIBRARIES)
  target_compile_definitions(baffa_host PUBLIC HAVE_SDL2)
  target_include_directories(baffa_host PUBLIC ${SDL2_INCLUDE_DIRS})
  target_link_libraries(baffa_host PUBLIC ${SDL2_LIBRARIES})
  message(STATUS "SDL2 audio/video enabled")
else()
  message(STATUS "SDL2 not found: graphical windows disabled; WAV capture available")
endif()

# Emulator executables (same frontend, different default CPU)
foreach(emu IN ITEMS baffa2emu baffa2z80)
  add_executable(${emu} src/main.cpp)
  target_compile_options(${emu} PRIVATE ${WARN_FLAGS})
  target_link_libraries(${emu} PRIVATE baffa_machine baffa_host)
endforeach()
target_compile_definitions(baffa2z80 PRIVATE BAFFA_DEFAULT_Z80)

# Tests
add_executable(test_devices tests/test_devices.cpp)
target_link_libraries(test_devices PRIVATE baffa_machine)

add_executable(zexrun tests/zexrun.cpp src/core/z180_cpu.cpp)
target_include_directories(zexrun PRIVATE src)
target_link_libraries(zexrun PRIVATE z180emu)

enable_testing()
add_test(NAME test_devices COMMAND test_devices)

set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT baffa2emu)
