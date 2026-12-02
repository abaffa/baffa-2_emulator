// test_z80board.cpp - Baffa-2 Z80 machine: pager, SIO/2 (polled TX + IM1 RX interrupt),
// CompactFlash, TMS9918 -> NMI, and the shared BaffaVision cards, all driven by Z80 code.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include "board_z80.h"

struct Capture : ISerialEndpoint {
    std::string got, feed;
    void txFromCpu(uint8_t c) override { got += char(c); }
    bool rxToCpu(uint8_t& c) override { if (feed.empty()) return false; c = uint8_t(feed[0]); feed.erase(0, 1); return true; }
};

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const auto tmp = std::filesystem::temp_directory_path();

    // ---- ROM image with the test program
    std::vector<uint8_t> rom(512 * 1024, 0xFF);
    const uint8_t prog[] = {
        0xF3,                                     // 0000 DI
        0x3E,0x00, 0xD3,0x78,                     // bank 0 = ROM page 0
        0x3E,0x21, 0xD3,0x79,                     // bank 1 = RAM page 33
        0x3E,0x22, 0xD3,0x7A,                     // bank 2 = RAM page 34
        0x3E,0x23, 0xD3,0x7B,                     // bank 3 = RAM page 35
        0x3E,0x01, 0xD3,0x7C,                     // paging on
        0x31,0x00,0x00,                           // LD SP,0000h
        0x3E,0x18, 0xD3,0x80,                     // SIO A: channel reset
        0x3E,0x04, 0xD3,0x80, 0x3E,0x44, 0xD3,0x80,   // WR4: x16, 1 stop
        0x3E,0x03, 0xD3,0x80, 0x3E,0xC1, 0xD3,0x80,   // WR3: Rx 8 bits, enable
        0x3E,0x05, 0xD3,0x80, 0x3E,0xEA, 0xD3,0x80,   // WR5: DTR, Tx 8 bits, enable, RTS
        0xC3,0x40,0x00,                           // 0034 JP 0040h
        0x00,
        0xDB,0x81, 0x32,0x00,0xC0, 0xFB, 0xED,0x4D,   // 0038 ISR: IN A,(81h); LD (C000h),A; EI; RETI
        0x3E,0x01, 0xD3,0x80, 0x3E,0x18, 0xD3,0x80,   // 0040 WR1: Rx int on all chars
        0x21,0x00,0x01,                           // 0048 LD HL,0100h
        0xDB,0x80, 0xE6,0x04, 0x28,0xFA,          // 004B loop: wait Tx empty
        0x7E, 0xB7, 0x28,0x05,                    // 0051 LD A,(HL); OR A; JR Z,done
        0xD3,0x81, 0x23, 0x18,0xF1,               // 0055 OUT (81h),A; INC HL; JR loop
        0xED,0x56, 0xFB, 0x76,                    // 005A done: IM 1; EI; HALT
        0x18,0xFE,                                // 005E JR $
        0,0,0,0,0,0,
        0x3E,0x99, 0x32,0x02,0xC0, 0xDB,0xBF, 0xED,0x45,   // 0066 NMI: flag, read VDP status, RETN
    };
    std::memcpy(rom.data(), prog, sizeof prog);
    std::strcpy(reinterpret_cast<char*>(&rom[0x100]), "HELLO Z80\r\n");
    const std::string romPath = (tmp / "baffa2z80_test.rom").string();
    { std::FILE* f = std::fopen(romPath.c_str(), "wb"); std::fwrite(rom.data(), 1, rom.size(), f); std::fclose(f); }

    BoardConfig cfg; cfg.tmsEnabled = true;
    BoardZ80 b(cfg);
    assert(b.rom.load(romPath));
    Capture con; b.attachSerial(0, &con);
    b.reset();

    b.run(200000);
    assert(con.got == "HELLO Z80\r\n");
    assert(b.cpu.reg(Z80Cpu::HALT));
    assert(b.pagingOn && b.translate(0xC000) == 0x8C000);
    assert(!b.gameport.joystickMode());           // writes to 80h also latched the gameport mode
    std::puts("Z80 + pager + SIO TX ok");

    con.feed = "Q";
    b.run(20000);
    assert(b.ram[0x0C000] == 'Q');                // ISR (IM1, RST 38h) stored the char
    std::puts("SIO RX interrupt (IM1) ok");

    // ---- TMS9918 -> /NMI
    b.ioWrite(uint8_t(0xBF), uint8_t(0xE0)); b.ioWrite(uint8_t(0xBF), uint8_t(0x81));   // R1 = E0h: IE on
    b.run(uint64_t(cfg.z80ClockHz / 60.0) + 1000);
    assert(b.ram[0x0C002] == 0x99);
    std::puts("TMS9918 vblank -> NMI ok");

    // ---- CompactFlash at 10h (8-bit IDE)
    const std::string img = (tmp / "baffa2z80_cf.img").string();
    { std::vector<uint8_t> d(4 * 1024 * 1024, 0); std::memcpy(&d[512 * 5], "SECTOR-FIVE", 11);
      std::FILE* f = std::fopen(img.c_str(), "wb"); std::fwrite(d.data(), 1, d.size(), f); std::fclose(f); }
    assert(b.openDisk(img));
    auto out = [&](uint8_t p, uint8_t v) { b.ioWrite(p, v); };
    auto in = [&](uint8_t p) { return b.ioRead(p); };
    out(0x13, 0xAA); out(0x14, 0x55); assert(in(0x13) == 0xAA);      // RomWBW probe
    out(0x16, 0xE0); out(0x11, 0x01); out(0x17, 0xEF); assert(!(in(0x17) & 0x01));   // 8-bit mode
    out(0x17, 0xEC); assert(in(0x17) & 0x08);                         // IDENTIFY
    uint8_t id[512]; for (auto& x : id) x = in(0x10);
    const uint32_t lbaTotal = uint32_t(id[120] | id[121] << 8 | id[122] << 16 | id[123] << 24);
    assert(lbaTotal == 8192 && id[54] == 'a' && id[55] == 'B');       // "Baffa..." byte-swapped
    out(0x12, 1); out(0x13, 5); out(0x14, 0); out(0x15, 0); out(0x16, 0xE0); out(0x17, 0x20);
    char s[12] = {}; for (int i = 0; i < 512; ++i) { uint8_t v = in(0x10); if (i < 11) s[i] = char(v); }
    assert(std::strcmp(s, "SECTOR-FIVE") == 0 && !(in(0x17) & 0x08));
    out(0x12, 1); out(0x13, 6); out(0x17, 0x30);                      // WRITE sector 6
    for (int i = 0; i < 512; ++i) out(0x10, uint8_t(i));
    out(0x12, 1); out(0x13, 6); out(0x17, 0x20);
    for (int i = 0; i < 512; ++i) assert(in(0x10) == uint8_t(i));
    out(0x16, 0xF0); assert(in(0x17) == 0x00);                        // slave: absent
    std::puts("CompactFlash ok");

    // ---- shared cards: SN76489 at FFh, gameport read at FCh, YM2149 at D8h/D0h
    out(0xD8, 7); out(0xD0, 0x3E); assert(in(0xD8) == 0x3E);
    out(0xC0, 0x00); assert(b.gameport.joystickMode());               // C0h: RTC latch + gameport
    assert(in(0xFC) == 0x7F);
    std::puts("YM2149 / gameport / RTC port sharing ok");
    return 0;
}
