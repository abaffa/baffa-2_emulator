// video.h - SDL2 window for the TMS9918 output.
// Keys typed in the window are forwarded to the console serial port (ASCI0), the same idea
// as RomWBW's VDAEMU_SERKBD: you can use the TMS screen without a PS/2 keyboard emulation.
// Without SDL2 (no HAVE_SDL2) open() returns false and the emulator runs without video.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

// Game inputs produced by the window (BaffaVision Gameport):
//   1..12  keypad S1..S12
//   20..25 player 1: UP, RIGHT, DOWN, LEFT, FIRE (primary trigger), FIRE2 (secondary trigger)
enum PadInput { PAD_UP = 20, PAD_RIGHT, PAD_DOWN, PAD_LEFT, PAD_FIRE, PAD_FIRE2 };

class VideoOut {
public:
    ~VideoOut();
    bool open(const std::string& title, int w, int h, int scale);
    void present(const uint32_t* argb);                 // w*h pixels, 0xAARRGGBB
    // Pump window events. In game mode the mapped keys go to onPad (and are NOT typed);
    // everything else goes to onKey as bytes a serial terminal would send.
    // Mapping (only while the window has focus): 1-9 -> S1-S9, 0 -> S10, '-' -> S11,
    // '=' -> S12, arrows -> joystick 1, Space -> primary trigger (read after OUT C0h),
    // Z -> secondary trigger (read after OUT 80h). F12 toggles game mode.
    void poll(const std::function<void(uint8_t)>& onKey,
              const std::function<void(int, bool)>& onPad = nullptr);
    bool gameMode = false;
    bool isOpen() const { return win_ != nullptr; }
    bool closeRequested = false;
    std::string lastError;

private:
    void* win_ = nullptr; void* ren_ = nullptr; void* tex_ = nullptr;
    int w_ = 0, h_ = 0;
    std::string title_;
    bool held_[32]{};                  // PadInput currently down (for focus loss / text filter)
    void setTitle();
};
