// zexrun_z80.cpp - runs CP/M test programs (prelim/zexdoc/zexall) on the Z80 core.
// BDOS (CALL 5) functions 2 and 9 via OUT (0FFh),A; warm boot = HALT at 0000h.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iterator>
#include <vector>
#include "core/z80_cpu.h"

struct Flat : IZ80Bus {
    std::vector<uint8_t> m = std::vector<uint8_t>(65536, 0);
    Z80Cpu* cpu = nullptr;
    uint8_t memRead(uint16_t a) override { return m[a]; }
    void memWrite(uint16_t a, uint8_t v) override { m[a] = v; }
    uint8_t ioRead(uint8_t) override { return 0xFF; }
    void ioWrite(uint8_t port, uint8_t) override {
        if (port != 0xFF) return;
        const uint8_t c = cpu->reg(Z80Cpu::BC) & 0xFF;
        const uint16_t de = cpu->reg(Z80Cpu::DE);
        if (c == 2) std::putchar(de & 0xFF);
        else if (c == 9) for (uint16_t a = de; m[a] != '$'; ++a) std::putchar(m[a]);
        std::fflush(stdout);
    }
};

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: zexrun_z80 program.com\n"); return 1; }
    Flat bus;
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) { std::perror(argv[1]); return 1; }
    const size_t n = std::fread(&bus.m[0x100], 1, 0xE000, f); std::fclose(f);
    std::printf("loaded %zu bytes\n", n);
    const uint8_t boot[] = {0xC3, 0x00, 0x01, 0x00, 0x00, 0xC3, 0x00, 0xF0};
    std::copy(std::begin(boot), std::end(boot), bus.m.begin());
    const uint8_t bdos[] = {0xD3, 0xFF, 0xC9};
    std::copy(std::begin(bdos), std::end(bdos), bus.m.begin() + 0xF000);
    Z80Cpu cpu(bus); bus.cpu = &cpu;
    const auto t0 = std::chrono::steady_clock::now();
    uint64_t clocks = 0;
    clocks += cpu.step();
    bus.m[0] = 0x76;
    while (!cpu.reg(Z80Cpu::HALT)) clocks += cpu.step();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::printf("\nwarm boot after %llu instructions, %.1f s (%.0f MHz emulated)\n",
                (unsigned long long)cpu.instructions(), s, clocks / s / 1e6);
    return 0;
}
