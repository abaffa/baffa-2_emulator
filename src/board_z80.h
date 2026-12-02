// board_z80.h - Baffa-2 homebrew (RC2014-style backplane) with a Z80, 512 KB ROM + 512 KB RAM,
// RomWBW / CP/M, and the BaffaVision expansion set.
//
// MEMORY: 512K ROM/RAM module, Zeta-2 style pager (RomWBW MEMMGR = MM_Z2)
//   78h-7Bh  W  page register for logical bank 0-3 (16 KB each): 0-31 ROM, 32-63 RAM
//   7Ch      W  bit 0 = paging enable. Disabled at reset: logical 0000h-FFFFh = ROM 00000h-0FFFFh
//
// I/O (RomWBW RCZ80 defaults + BaffaVision / ColecoVision ports)
//   10h-17h  CompactFlash, 8-bit IDE          (IDEMODE_RC, IDE0BASE = 10h)
//   78h-7Ch  memory pager
//   80h-83h  Z80 SIO/2: A ctrl, A data, B ctrl, B data (SIOMODE_RC) - A = console, B = ESP modem
//   80h-9Fh  W gameport keypad mode (latch only, no contention with the SIO)
//   A0h-BFh  TMS9918 (B0h-BFh + mirror), A0 = MODE  -> /NMI like the ColecoVision (--tms-int)
//   C0h      DS1302 RTC latch (DSRTCMODE_STD: b4 CE, b5 /WE, b6 CLK, b7 DIN; read b0)
//   C0h-DFh  W gameport joystick mode
//   D8h/D0h  YM2149 register select / data (AYMODE_RC2014)
//   E0h-FFh  R gameport;  W SN76489 #1 FFh (left) / #2 FBh (right), mask E4h
//   Interrupts: SIO -> /INT (IM1 or IM2 with vector); TMS -> /NMI (or /INT with --tms-int int)
#pragma once
#include "machine.h"
#include "core/z80_cpu.h"
#include "dev/cfcard.h"
#include "dev/z80sio.h"

class BoardZ80 : public Machine, public IZ80Bus {
public:
    explicit BoardZ80(const BoardConfig& cfg);

    // IZ80Bus
    uint8_t memRead(uint16_t a) override;
    void    memWrite(uint16_t a, uint8_t v) override;
    uint8_t ioRead(uint8_t port) override;
    void    ioWrite(uint8_t port, uint8_t v) override;

    // Machine
    const char* name() const override { return "Baffa-2 (Z80, 512K ROM/RAM)"; }
    void reset() override;
    uint64_t run(uint64_t clocks) override;
    double clockHz() const override { return cfg.z80ClockHz; }
    void attachSerial(int ch, ISerialEndpoint* ep) override { sio.attach(ch, ep); }
    bool openDisk(const std::string& path) override { return cf.open(path); }
    std::string diskInfo() const override;
    void setDiskLog(std::FILE* f) override { cf.log = f; }
    void setTrace(void (*fn)(uint16_t)) override { cpu.setTrace(fn); }
    uint32_t translate(uint16_t la) const override { return phys(la); }
    uint8_t ioRead(uint16_t port) override { return ioRead(uint8_t(port)); }
    void ioWrite(uint16_t port, uint8_t v) override { ioWrite(uint8_t(port), v); }

    Z80Cpu cpu;
    Z80SIO sio;
    CFCard cf;
    uint8_t page[4]{};                 // Z2 page registers
    bool pagingOn = false;

private:
    uint32_t phys(uint16_t la) const {
        if (!pagingOn) return la;                                   // ROM 0-64K at reset
        return uint32_t(page[la >> 14] & 0x3F) << 14 | (la & 0x3FFF);
    }
    void tmsIrqChanged(bool level) override;
    bool tmsLine_ = false;
};
