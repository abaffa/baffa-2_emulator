// tms9918.h - TI TMS9918A VDP (as on the RC2014 / MSX-style TMS9918 cards).
// Not on the Baffa 2+ itself: it sits on the expansion bus, normally at 98h (data) / 99h (control),
// which is what RomWBW's TMSMODE_MSX expects. /INT goes to the Z180 /INT0.
//
// Modes: Graphics I, Graphics II, Multicolor, Text (40x24). Sprites with 4-per-line limit,
// 5th-sprite flag, collision flag, size/magnification, early clock.
// Output: 32-bit 0xAARRGGBB frame of WIDTH x HEIGHT (256x192 active area + border).
#pragma once
#include <array>
#include <cstdint>

class TMS9918 {
public:
    static constexpr int ACTIVE_W = 256, ACTIVE_H = 192, BORDER = 16;
    static constexpr int WIDTH = ACTIVE_W + 2 * BORDER, HEIGHT = ACTIVE_H + 2 * BORDER;

    TMS9918() { reset(); }
    void reset();

    // CPU interface
    uint8_t readData();
    uint8_t readStatus();             // clears F, 5S, C and the interrupt
    void    writeData(uint8_t v);
    void    writeControl(uint8_t v);

    // Called once per emulated frame (60 Hz): renders, sets F, may raise /INT.
    void vblank();
    bool irq() const { return (status_ & 0x80) && (reg_[1] & 0x20); }

    const uint32_t* frame() const { return fb_.data(); }
    uint8_t reg(int i) const { return reg_[i & 7]; }
    const char* modeName() const;

private:
    void render();
    void renderLine(int y, uint32_t* line);
    void spritesLine(int y, uint8_t* out);   // out[256] = colour index or 0
    uint8_t mode() const;                    // 0=G1 1=Text 2=Multicolor 4=G2

    std::array<uint8_t, 16384> vram_{};
    uint8_t reg_[8]{};
    uint8_t status_ = 0, latch_ = 0, readBuf_ = 0;
    uint16_t addr_ = 0;
    bool second_ = false;
    std::array<uint32_t, WIDTH * HEIGHT> fb_{};
};
