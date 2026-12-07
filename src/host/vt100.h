// vt100.h - VT100 Term, the RP2040 VGA terminal of the Baffa computers, on the console port
// (--vt100). The terminal firmware code (third_party/vt100term) runs here unchanged: ANSI/VT100,
// VT52, 256 colours and the graphics extension (ESC _: bitmap, lines, circles, sprites, frames,
// game keyboard), so programs that use it can be tested without the hardware.
// The picture (640x480) is shown in the SDL2 window, the same one the TMS9918 uses.
#pragma once
#include <cstdint>
#include <deque>
#include <vector>
#include "../core/serial.h"

class Vt100Terminal : public ISerialEndpoint {
public:
    static constexpr int WIDTH = 640, HEIGHT = 480;
    Vt100Terminal();

    void txFromCpu(uint8_t b) override;
    bool rxToCpu(uint8_t& b) override;
    void poll(uint64_t nowMs) override;

    void key(uint8_t c);                    // character typed in the window
    // Key down / up in the window (SDL scancode = USB HID usage, SDL keycode, modifiers).
    // Special keys, Return and the game keyboard mode; returns true when the key was used.
    bool keyEvent(int scancode, int keycode, int mod, bool down);
    bool rawKeyboard() const;               // game keyboard mode: no text input
    const uint32_t* frame();                // WIDTH x HEIGHT, 0xAARRGGBB

    bool quitRequested = false, resetRequested = false;   // Ctrl-] q, Ctrl-] r

private:
    std::deque<uint8_t> in_;
    std::vector<uint32_t> fb_;
    bool escPending_ = false, skipText_ = false;
    double nextVblank_ = 0;
};
