// test_devices.cpp - exercises the board through the same I/O paths the guest uses
// (internal registers via the real Z180 core, external ports via the board decoder).
#undef NDEBUG                    // asserts carry side effects: keep them in Release too
#include <cassert>
#include <filesystem>
#include <cstdio>
#include <cstring>
#include <string>
#include "board.h"
#include "dev/sn76489.h"

static uint8_t rev(uint8_t v) { uint8_t r = 0; for (int i = 0; i < 8; ++i) if (v & (1 << i)) r |= uint8_t(0x80 >> i); return r; }

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    Board b{BoardConfig{}};
    Z180Cpu& cpu = b.cpu;
    auto out = [&](uint16_t p, uint8_t v) { cpu.out(p, v); };
    auto in  = [&](uint16_t p) { return cpu.in(p); };

    // relocate internal I/O to C0h like RomWBW; 0Ch becomes the external RTC/SD latch
    out(0x3F, 0xC0);
    assert(cpu.internal(Z180Cpu::ICR) == 0xC0);

    // --- MMU: CBAR=84h (bank area 4000h, common1 8000h), BBR=80h, CBR=F8h
    out(0xFA, 0x84); out(0xF9, 0x80); out(0xF8, 0xF8);
    assert(cpu.translate(0x0000) == 0x00000);
    assert(cpu.translate(0x4000) == 0x84000);
    assert(cpu.translate(0x8000) == 0x100000 - 0x100000 + ((0x8000 + 0xF8000) & 0xFFFFF));
    b.memWrite(0x80000, 0x5A); assert(b.memRead(0x80000) == 0x5A);
    b.memWrite(0x00000, 0x00); assert(b.memRead(0x00000) == 0xFF);   // flash write-protected
    std::puts("MMU / RAM / ROM ok");

    // --- SD card through the core's CSIO (TX-only / RX-only, bit-reversed like RomWBW)
    const std::string imgPath = (std::filesystem::temp_directory_path() / "baffa2emu_sd.img").string();
    std::FILE* f = std::fopen(imgPath.c_str(), "wb"); std::vector<uint8_t> img(8 * 1024 * 1024, 0);
    std::memcpy(&img[512], "HELLO-SECTOR-1", 14); std::fwrite(img.data(), 1, img.size(), f); std::fclose(f);
    assert(b.sd.open(imgPath));
    auto put = [&](uint8_t v) { out(0xCB, rev(v)); out(0xCA, 0x10); while (in(0xCA) & 0x10) {} };
    auto get = [&]() { out(0xCA, 0x20); while (in(0xCA) & 0x20) {} return rev(in(0xCB)); };
    out(0x0C, 0x04);                                      // deselect
    for (int i = 0; i < 10; ++i) get();
    out(0x0C, 0x00);                                      // select (bit 2 low)
    auto cmd = [&](uint8_t c, uint32_t arg) {
        put(0x40 | c); put(arg >> 24); put(arg >> 16); put(arg >> 8); put(arg); put(0x95);
        uint8_t r = 0xFF; for (int i = 0; i < 8 && (r = get()) == 0xFF; ++i) {} return r; };
    assert(cmd(0, 0) == 0x01);
    assert(cmd(8, 0x1AA) == 0x01); get(); get(); get(); assert(get() == 0xAA);
    uint8_t r; do { cmd(55, 0); r = cmd(41, 0x40000000); } while (r != 0);
    assert(cmd(58, 0) == 0x00); assert(get() & 0x40); get(); get(); get();   // OCR: CCS=1 (SDHC)
    cmd(55, 0); assert(cmd(51, 0) == 0x00);                 // ACMD51 (RomWBW needs it)
    while (get() != 0xFE) {}
    uint8_t scrb[8]; for (auto& x : scrb) x = get(); get(); get();
    assert((scrb[1] & 0x70) == 0x30);                       // SD_SECURITY = SDHC
    assert(cmd(9, 0) == 0x00);                              // CSD v2
    while (get() != 0xFE) {}
    uint8_t csdb[16]; for (auto& x : csdb) x = get(); get(); get();
    assert((csdb[0] >> 6) == 1);
    assert(cmd(17, 1) == 0x00);
    while (get() != 0xFE) {}
    char buf[15] = {}; for (int i = 0; i < 512; ++i) { uint8_t v = get(); if (i < 14) buf[i] = char(v); }
    assert(std::strcmp(buf, "HELLO-SECTOR-1") == 0);
    std::puts("SD card via CSIO ok");

    // --- DS1302 bit-banged on port 0Ch
    auto rtcOut = [&](bool ce, bool clk, bool d, bool weLow) {
        out(0x0C, uint8_t((ce ? 0x10 : 0) | (weLow ? 0 : 0x20) | (clk ? 0x40 : 0) | (d ? 0x80 : 0) | 0x04)); };
    auto rtcRead = [&](uint8_t c) {
        rtcOut(true, false, false, false);
        for (int i = 0; i < 8; ++i) { bool d = c >> i & 1; rtcOut(true, false, d, true); rtcOut(true, true, d, true); }
        uint8_t v = 0;
        for (int i = 0; i < 8; ++i) { rtcOut(true, false, false, false); v |= uint8_t((in(0x0C) & 1) << i); rtcOut(true, true, false, false); }
        rtcOut(false, false, false, false); return v; };
    std::printf("RTC ok: 20%02x-%02x-%02x\n", rtcRead(0x8D), rtcRead(0x89), rtcRead(0x87));

    // --- PSG at 68h/60h
    out(0x68, 7); out(0x60, 0x3E); out(0x68, 7); assert(in(0x68) == 0x3E);
    std::puts("PSG ok");

    // --- PRT0 counting while the CPU sits in HALT (program in RAM: DI / HALT)
    b.reset();
    out(0x39, 0x80); out(0x3A, 0xF0);                     // BBR=80h, BA=0: logical 0-EFFFh = RAM
    b.memWrite(0x80000, 0xF3); b.memWrite(0x80001, 0x76);
    out(0x0C, 100); out(0x0D, 0); out(0x0E, 100); out(0x0F, 0); out(0x10, 0x01);  // TDE0
    b.run(20 * 105);
    assert(cpu.reg(Z180Cpu::HALT) == 1);
    assert(in(0x10) & 0x40);                              // TIF0
    std::puts("CPU + PRT0 ok");

    // --- ASCI0 transmit driven by real Z180 code (IN0/OUT0), into a serial endpoint
    struct Capture : ISerialEndpoint {
        std::string got; std::string feed = "Z";
        void txFromCpu(uint8_t c) override { got += char(c); }
        bool rxToCpu(uint8_t& c) override { if (feed.empty()) return false; c = uint8_t(feed[0]); feed.erase(0, 1); return true; }
    } cap;
    cpu.attachAsci(0, &cap);
    b.reset();
    out(0x39, 0x80);                                      // BBR=80h -> logical 0000h = RAM 80000h
    const uint8_t prog[] = {
        0x3E, 0x64, 0xED, 0x39, 0x00,     // LD A,64h ; OUT0 (CNTLA0),A  (RE+TE, 8N1)
        0x3E, 0x00, 0xED, 0x39, 0x02,     // LD A,00h ; OUT0 (CNTLB0),A
        0x21, 0x30, 0x00,                 // LD HL,msg
        0xED, 0x38, 0x04,                 // loop: IN0 A,(STAT0)
        0xE6, 0x02, 0x28, 0xF9,           //   AND TDRE ; JR Z,loop
        0x7E, 0xB7, 0x28, 0x06,           //   LD A,(HL) ; OR A ; JR Z,rx
        0xED, 0x39, 0x06,                 //   OUT0 (TDR0),A
        0x23, 0x18, 0xEF,                 //   INC HL ; JR loop
        0xED, 0x38, 0x04, 0xE6, 0x80,     // rx: IN0 A,(STAT0) ; AND RDRF
        0x28, 0xF9,                       //   JR Z,rx
        0xED, 0x38, 0x08, 0x32, 0x40, 0x00, // IN0 A,(RDR0) ; LD (0040h),A
        0x76 };                           //   HALT
    for (size_t i = 0; i < sizeof prog; ++i) b.memWrite(0x80000 + uint32_t(i), prog[i]);
    for (int i = 0; i < 6; ++i) b.memWrite(0x80030 + uint32_t(i), uint8_t("HELLO"[i]));
    b.run(200000);
    assert(cap.got == "HELLO");
    assert(b.memRead(0x80040) == 'Z');
    std::puts("CPU + ASCI0 TX/RX ok");

    // --- TMS9918 through the board ports (BEh/BFh; mirror at AEh/AFh) with the real Z180 OUT path
    {
        // single Z180Cpu per process: reuse 'b' by enabling the card on the existing board
        b.cfg.tmsEnabled = true;
        auto reg = [&](int r, uint8_t v) { out(0xBF, v); out(0xBF, uint8_t(0x80 | r)); };
        auto at  = [&](uint16_t a) { out(0xBF, uint8_t(a)); out(0xBF, uint8_t(0x40 | (a >> 8))); };
        reg(0, 0x00); reg(1, 0xC2); reg(2, 0x06); reg(3, 0x80); reg(4, 0x00); reg(5, 0x36); reg(6, 0x07); reg(7, 0x04);
        at(0x0000); for (int i = 0; i < 2048; ++i) out(0xB0, 0xFF);
        at(0x2000); for (int i = 0; i < 32; ++i) out(0xB0, uint8_t(((i & 15) << 4) | 1));
        at(0x1800); for (int i = 0; i < 768; ++i) out(0xB0, uint8_t(((i % 32) / 2) * 8));
        at(0x3800); for (int i = 0; i < 32; ++i) out(0xB0, 0xFF);
        at(0x1B00); for (uint8_t v : {uint8_t(99), uint8_t(100), uint8_t(0), uint8_t(15),
                                      uint8_t(103), uint8_t(104), uint8_t(0), uint8_t(8), uint8_t(0xD0)}) out(0xB0, v);
        // read-back through the read-ahead buffer
        out(0xBF, 0x00); out(0xBF, 0x18); assert(in(0xA0) == 0x00); assert(in(0xA0) == 0x00); assert(in(0xA0) == 0x08);
        b.tms.vblank();
        const uint32_t* fb = b.tms.frame();
        auto px = [&](int x, int y) { return fb[(y + TMS9918::BORDER) * TMS9918::WIDTH + x + TMS9918::BORDER]; };
        assert(px(0, 0) == 0xFF5455ED);          // bar 0: fg colour 0 is transparent -> backdrop (4, dark blue)
        assert(px(40, 10) == 0xFF21C842);        // bar 2: colour 2, medium green
        assert(px(105, 105) == 0xFFFFFFFF);      // sprite 0 (white) on top of sprite 1
        const uint8_t st = in(0xBF);
        assert(st & 0x80);                       // F
        assert(st & 0x20);                       // collision between sprites 0 and 1
        assert(!(in(0xAF) & 0x80));              // cleared by the read (mirror at AFh)
        assert(in(0x9F) == 0xFF && in(0xC1) == 0xFF);   // outside A0h-BFh: not decoded
        std::FILE* ppm = std::fopen("tms_test.ppm", "wb");
        std::fprintf(ppm, "P6 %d %d 255\n", TMS9918::WIDTH, TMS9918::HEIGHT);
        for (int i = 0; i < TMS9918::WIDTH * TMS9918::HEIGHT; ++i) {
            const uint8_t rgb[3] = {uint8_t(fb[i] >> 16), uint8_t(fb[i] >> 8), uint8_t(fb[i])};
            std::fwrite(rgb, 1, 3, ppm);
        }
        std::fclose(ppm);
        std::puts("TMS9918 ok (tms_test.ppm)");
    }

    // --- SN76489 card (2 chips, FFh/FBh, decode mask E4h) through the CPU I/O path (ICR = C0h)
    {
        out(0x3F, 0xC0);
        auto energy = [](SN76489& c) { float buf[4410]; c.setSampleRate(44100); c.render(buf, 4410);
                                       double e = 0; for (float v : buf) e += double(v) * v; return e; };
        auto quiet = [&](SN76489& c) { for (int k = 0; k < 5; ++k) energy(c); return energy(c); };
        for (auto& c : b.sn) assert(energy(c) < 1e-6);          // silent after reset
        out(0x80FF, 0x8E); out(0x0FFF, 0x0F); out(0x90FF, 0x90);  // SN #1 at FFh (A15..A8 != 0)
        assert(energy(b.sn[0]) > 1.0); assert(quiet(b.sn[1]) < 1e-6);
        out(0x8EFB, 0x8E); out(0x06FB, 0x06); out(0x90FB, 0x90);  // SN #2 at FBh
        const double on = energy(b.sn[1]); assert(on > 1.0);
        out(0x9FFC, 0x9F);                                       // FCh mirrors SN #1 (A2 = 1)
        assert(quiet(b.sn[0]) < on * 0.001); assert(energy(b.sn[1]) > 1.0);
        out(0x9FE0, 0x9F);                                       // E0h mirrors SN #2 (A2 = 0)
        assert(quiet(b.sn[1]) < on * 0.001);
        out(0x00FF, 0x00);                                       // A15..A8 = 0: Z180 internal ICR!
        assert(cpu.internal(Z180Cpu::ICR) == 0x00);
        std::puts("SN76489 card (FFh/FBh) ok");
    }
    return 0;
}
