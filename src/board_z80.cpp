#include "board_z80.h"

BoardZ80::BoardZ80(const BoardConfig& c) : Machine(c), cpu(*this) {
    sio.byteClocks = uint32_t(cfg.z80ClockHz / 115200.0 * 10.0);   // CLK/64 on the SIO/2 module
    reset();
}

void BoardZ80::reset() {
    cpu.reset();
    sio.reset();
    cf.reset();
    pagingOn = false;
    for (auto& p : page) p = 0;
    tmsLine_ = false;
    Machine::reset();
}

std::string BoardZ80::diskInfo() const {
    char b[64];
    std::snprintf(b, sizeof b, "CF %u sectors (%.1f MB)", cf.sectors(), cf.sectors() / 2048.0);
    return b;
}

uint64_t BoardZ80::run(uint64_t budget) {
    return runFrames(budget, [this](uint64_t n) {
        uint64_t done = 0;
        while (done < n) {
            const bool sioInt = sio.irq();
            const bool tmsInt = !cfg.tmsNmi && tmsLine_;
            cpu.setInt(sioInt || tmsInt, sioInt ? sio.vector() : 0xFF);
            const int c = cpu.step();
            sio.tick(uint32_t(c));
            done += uint64_t(c);
        }
        return done;
    });
}

void BoardZ80::tmsIrqChanged(bool level) {
    if (cfg.tmsNmi && level && !tmsLine_) cpu.nmiEdge();       // /NMI on the falling edge of /INT
    tmsLine_ = level;
}

// ---------------------------------------------------------------- memory
uint8_t BoardZ80::memRead(uint16_t a) {
    const uint32_t p = phys(a);
    return (p & 0x80000) ? ram[p & 0x7FFFF] : rom.read(p);
}

void BoardZ80::memWrite(uint16_t a, uint8_t v) {
    const uint32_t p = phys(a);
    if (p & 0x80000) ram[p & 0x7FFFF] = v;
    else rom.write(p, v);
}

// ---------------------------------------------------------------- I/O
uint8_t BoardZ80::ioRead(uint8_t p) {
    if ((p & 0xF8) == 0x10) return cf.read(p & 7);
    if ((p & 0xFC) == 0x80) return sio.read(p & 3);
    if (p == 0xC0) return uint8_t(0xFE | rtc.readBit());
    if (p == cfg.z80AyReg) return psg.readData();                   // AY_RIN = AY_RSEL on the RC2014 card
    uint8_t v;
    if (expansionRead(p, v)) return v;
    return 0xFF;
}

void BoardZ80::ioWrite(uint8_t p, uint8_t v) {
    if ((p & 0xF8) == 0x10) cf.write(p & 7, v);
    if (p >= 0x78 && p <= 0x7B) page[p - 0x78] = v & 0x3F;
    if (p == 0x7C) pagingOn = v & 1;
    if ((p & 0xFC) == 0x80) sio.write(p & 3, v);
    if (p == 0xC0) rtc.latch(v);
    if (p == cfg.z80AyReg) psg.latchAddress(v);
    if (p == cfg.z80AyData) psg.writeData(v);
    expansionWrite(p, v);                                           // gameport latch, SN, TMS
}
