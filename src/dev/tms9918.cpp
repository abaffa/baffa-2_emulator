#include "tms9918.h"
#include <algorithm>
#include <cstring>

static const uint32_t PALETTE[16] = {
    0xFF000000, 0xFF000000, 0xFF21C842, 0xFF5EDC78, 0xFF5455ED, 0xFF7D76FC, 0xFFD4524D, 0xFF42EBF5,
    0xFFFC5554, 0xFFFF7978, 0xFFD4C154, 0xFFE6CE80, 0xFF21B03B, 0xFFC95BBA, 0xFFCCCCCC, 0xFFFFFFFF };

void TMS9918::reset() {
    std::memset(reg_, 0, sizeof reg_);
    status_ = latch_ = readBuf_ = 0; addr_ = 0; second_ = false;
    fb_.fill(PALETTE[1]);
}

// ---------------------------------------------------------------- CPU port
uint8_t TMS9918::readData() {
    second_ = false;
    const uint8_t v = readBuf_;
    readBuf_ = vram_[addr_];
    addr_ = (addr_ + 1) & 0x3FFF;
    return v;
}

void TMS9918::writeData(uint8_t v) {
    second_ = false;
    vram_[addr_] = v;
    readBuf_ = v;
    addr_ = (addr_ + 1) & 0x3FFF;
}

uint8_t TMS9918::readStatus() {
    second_ = false;
    const uint8_t v = status_;
    status_ &= 0x1F;                   // clear F, 5S, C (5th-sprite number stays)
    return v;
}

void TMS9918::writeControl(uint8_t v) {
    if (!second_) { latch_ = v; second_ = true; addr_ = (addr_ & 0x3F00) | v; return; }
    second_ = false;
    if (v & 0x80) {                    // register write
        reg_[v & 7] = latch_;
    } else {
        addr_ = uint16_t(((v & 0x3F) << 8) | latch_);
        if (!(v & 0x40)) {             // read setup: prefetch
            readBuf_ = vram_[addr_];
            addr_ = (addr_ + 1) & 0x3FFF;
        }
    }
}

// ---------------------------------------------------------------- timing
void TMS9918::vblank() {
    render();
    status_ |= 0x80;
}

uint8_t TMS9918::mode() const {
    if (reg_[1] & 0x10) return 1;      // M1: text
    if (reg_[1] & 0x08) return 2;      // M2: multicolor
    if (reg_[0] & 0x02) return 4;      // M3: graphics II
    return 0;                          // graphics I
}

const char* TMS9918::modeName() const {
    switch (mode()) { case 1: return "Text 40x24"; case 2: return "Multicolor";
                      case 4: return "Graphics II"; default: return "Graphics I"; }
}

// ---------------------------------------------------------------- rendering
void TMS9918::render() {
    const uint8_t backdrop = reg_[7] & 0x0F;
    const uint32_t bd = PALETTE[backdrop ? backdrop : 1];
    std::fill(fb_.begin(), fb_.end(), bd);
    if (!(reg_[1] & 0x40)) return;     // BLANK: display disabled
    for (int y = 0; y < ACTIVE_H; ++y)
        renderLine(y, &fb_[size_t(y + BORDER) * WIDTH + BORDER]);
}

void TMS9918::renderLine(int y, uint32_t* out) {
    const uint8_t backdrop = reg_[7] & 0x0F;
    auto col = [&](uint8_t c) { return PALETTE[c ? c : (backdrop ? backdrop : 1)]; };
    const uint16_t nt = uint16_t((reg_[2] & 0x0F) << 10);
    const int row = y >> 3, line = y & 7;
    const uint8_t m = mode();

    if (m == 1) {                                          // Text: 40 x 6 px, 8 px borders
        const uint16_t pg = uint16_t((reg_[4] & 0x07) << 11);
        const uint32_t fg = col(reg_[7] >> 4), bg = col(backdrop);
        for (int x = 0; x < 8; ++x) out[x] = out[248 + x] = bg;
        for (int c = 0; c < 40; ++c) {
            const uint8_t name = vram_[(nt + row * 40 + c) & 0x3FFF];
            const uint8_t pat = vram_[(pg + name * 8 + line) & 0x3FFF];
            for (int b = 0; b < 6; ++b) out[8 + c * 6 + b] = (pat & (0x80 >> b)) ? fg : bg;
        }
        return;                                            // no sprites in text mode
    }

    for (int c = 0; c < 32; ++c) {
        const uint8_t name = vram_[(nt + row * 32 + c) & 0x3FFF];
        uint32_t* p = out + c * 8;
        if (m == 2) {                                      // Multicolor: 4x4 blocks
            const uint16_t pg = uint16_t((reg_[4] & 0x07) << 11);
            const uint8_t v = vram_[(pg + name * 8 + (row & 3) * 2 + (line >> 2)) & 0x3FFF];
            for (int b = 0; b < 4; ++b) { p[b] = col(v >> 4); p[4 + b] = col(v & 0x0F); }
            continue;
        }
        uint8_t pat, clr;
        if (m == 4) {                                      // Graphics II: 3 banks of 256 patterns
            const int idx = (row >> 3) * 256 + name;
            const int pIdx = idx & (((reg_[4] & 0x03) << 8) | 0xFF);
            const int cIdx = idx & (((reg_[3] & 0x7F) << 3) | 0x07);
            pat = vram_[(((reg_[4] & 0x04) << 11) + pIdx * 8 + line) & 0x3FFF];
            clr = vram_[(((reg_[3] & 0x80) << 6) + cIdx * 8 + line) & 0x3FFF];
        } else {                                           // Graphics I
            pat = vram_[(((reg_[4] & 0x07) << 11) + name * 8 + line) & 0x3FFF];
            clr = vram_[((reg_[3] << 6) + (name >> 3)) & 0x3FFF];
        }
        const uint32_t fg = col(clr >> 4), bg = col(clr & 0x0F);
        for (int b = 0; b < 8; ++b) p[b] = (pat & (0x80 >> b)) ? fg : bg;
    }

    uint8_t spr[ACTIVE_W];
    spritesLine(y, spr);
    for (int x = 0; x < ACTIVE_W; ++x) if (spr[x]) out[x] = PALETTE[spr[x]];
}

void TMS9918::spritesLine(int y, uint8_t* out) {
    std::memset(out, 0, ACTIVE_W);
    bool used[ACTIVE_W] = {};
    const uint16_t sa = uint16_t((reg_[5] & 0x7F) << 7), sp = uint16_t((reg_[6] & 0x07) << 11);
    const bool big = reg_[1] & 0x02, mag = reg_[1] & 0x01;
    const int size = (big ? 16 : 8) * (mag ? 2 : 1);
    int onLine = 0;
    for (int i = 0; i < 32; ++i) {
        const uint8_t* a = &vram_[(sa + i * 4) & 0x3FFF];
        if (a[0] == 0xD0) break;                           // end of sprite list
        int sy = a[0] + 1; if (sy > 0xE0) sy -= 256;        // Y=255 is line 0, >E0 wraps above
        const int dy = y - sy;
        if (dy < 0 || dy >= size) continue;
        if (++onLine > 4) {                                // 5th sprite on this line
            if (!(status_ & 0x40)) status_ = uint8_t((status_ & 0xE0) | 0x40 | i);
            break;
        }
        int sx = a[1]; if (a[3] & 0x80) sx -= 32;            // early clock
        const uint8_t color = a[3] & 0x0F;
        const int row = mag ? dy / 2 : dy;
        const uint8_t name = big ? (a[2] & 0xFC) : a[2];
        const uint16_t base = uint16_t(sp + name * 8 + row);
        const int w = big ? 16 : 8;
        for (int px = 0; px < w; ++px) {
            const uint8_t bits = vram_[(base + (px >= 8 ? 16 : 0)) & 0x3FFF];
            if (!(bits & (0x80 >> (px & 7)))) continue;
            for (int r = 0; r < (mag ? 2 : 1); ++r) {
                const int x = sx + px * (mag ? 2 : 1) + r;
                if (x < 0 || x >= ACTIVE_W) continue;
                if (used[x]) status_ |= 0x20;              // collision
                else { used[x] = true; if (color) out[x] = color; }
            }
        }
    }
}
