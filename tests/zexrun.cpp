// zexrun.cpp - runs CP/M test programs (prelim.com, zexdoc.com, zexall.com) on the Z180 core.
// Minimal CP/M shim: BDOS (CALL 5) functions 2 and 9 via OUT (0FFh); warm boot = HALT.
#include <algorithm>
#include <chrono>
#include <iterator>
#include <cstdio>
#include <vector>
#include "core/z180_cpu.h"

struct FlatBus : IZ180Bus {
    std::vector<uint8_t> m = std::vector<uint8_t>(1 << 20, 0);
    Z180Cpu* cpu = nullptr;
    uint8_t memRead(uint32_t a) override { return m[a & 0xFFFFF]; }
    void memWrite(uint32_t a, uint8_t v) override { m[a & 0xFFFFF] = v; }
    uint8_t ioRead(uint16_t) override { return 0xFF; }
    void ioWrite(uint16_t port, uint8_t) override {
        if ((port & 0xFF) != 0xFF) return;
        const uint8_t c = cpu->reg(Z180Cpu::BC) & 0xFF;
        const uint16_t de = cpu->reg(Z180Cpu::DE);
        if (c == 2) std::putchar(de & 0xFF);
        else if (c == 9) for (uint16_t a = de; m[a] != '$'; ++a) std::putchar(m[a]);
        std::fflush(stdout);
    }
};

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: zexrun program.com\n"); return 1; }
    FlatBus bus;
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) { std::perror(argv[1]); return 1; }
    const size_t n = std::fread(&bus.m[0x100], 1, 0xE000, f);
    std::fclose(f);

    const uint8_t boot[] = {0xC3, 0x00, 0x01, 0x00, 0x00, 0xC3, 0x00, 0xF0};  // JP 0100h / JP F000h
    std::copy(std::begin(boot), std::end(boot), bus.m.begin());
    const uint8_t bdos[] = {0xD3, 0xFF, 0xC9};                                 // OUT (FFh),A / RET
    std::copy(std::begin(bdos), std::end(bdos), bus.m.begin() + 0xF000);

    Z180Cpu cpu(bus, 18432000.0);
    bus.cpu = &cpu;
    cpu.reset();
    std::printf("loaded %zu bytes\n", n);

    const auto t0 = std::chrono::steady_clock::now();
    uint64_t clocks = cpu.run(100);
    bus.m[0] = 0x76;                                   // warm boot -> HALT
    while (!(cpu.reg(Z180Cpu::HALT) && cpu.reg(Z180Cpu::PC) <= 1)) clocks += cpu.run(1000000);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    const bool trap = cpu.internal(Z180Cpu::ITC) & 0x80;
    std::printf("\n%s after %llu instructions, %.2f G clocks, %.1f s (%.0f MHz emulated)\n",
                trap ? "TRAP (undefined opcode)" : "warm boot",
                (unsigned long long)cpu.instructions(), clocks / 1e9, s, clocks / s / 1e6);
    return trap ? 2 : 0;
}
