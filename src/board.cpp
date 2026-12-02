#include "board.h"
#include <algorithm>

Board::Board(const BoardConfig& c) : Machine(c), cpu(*this, c.xtalHz) {
    cpu.attachSpi(&sd);
    reset();
}

void Board::reset() {
    cpu.reset();               // also resets Z180 internal I/O (MMU, ASCI, PRT, DMA, CSIO)
    sd.setCS(true);            // IC6B cleared by /RESET -> Q=0 -> card selected
    ledOn = true;
    Machine::reset();
}

uint64_t Board::run(uint64_t budget) {
    return runFrames(budget, [this](uint64_t n) { return cpu.run(n); });
}

std::string Board::diskInfo() const {
    char b[64];
    std::snprintf(b, sizeof b, "SD %u blocks (%.1f MB)", sd.blocks(), sd.blocks() / 2048.0);
    return b;
}

// ---------------------------------------------------------------- memory
uint8_t Board::memRead(uint32_t a) {
    a &= 0xFFFFF;
    return (a & 0x80000) ? ram[a & 0x7FFFF] : rom.read(a);
}

void Board::memWrite(uint32_t a, uint8_t v) {
    a &= 0xFFFFF;
    if (a & 0x80000) ram[a & 0x7FFFF] = v;
    else rom.write(a, v);
}

// ---------------------------------------------------------------- I/O
uint8_t Board::ioRead(uint16_t port) {
    const uint8_t p = uint8_t(port);
    if ((p & 0xFD) == 0x0C) return 0xFE | rtc.readBit();          // 0000 11x0
    if (psgSelected(port)) return (p & 0x08) ? psg.readData() : 0xFF;
    uint8_t v;
    if (expansionRead(p, v)) return v;
    return 0xFF;                                                  // open bus (pull-ups)
}

void Board::ioWrite(uint16_t port, uint8_t v) {
    const uint8_t p = uint8_t(port);
    if ((p & 0xFD) == 0x0C) {
        rtc.latch(v);                                             // IC7 ignores A1
        if (p == 0x0C) sd.setCS(!(v & 0x04));                     // IC6B: Q -> SD /CS
        else           ledOn = !(v & 0x01);                       // IC6A: Q -> LED2 cathode
    }
    if (psgSelected(port)) { if (p & 0x08) psg.latchAddress(v); else psg.writeData(v); }
    expansionWrite(p, v);
}
