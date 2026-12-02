// board.h - Baffa CPM SBC2 Rev.0 ("Baffa 2+", Z8S180) glue logic.
//
// PHYSICAL MEMORY (Z180 A0..A19, 1 MB) - IC5A 74LS139: A=A19, B=GND, G=/MREQ
//   00000h-7FFFFh  ROM  SST39SF040 512 KB (IC1)  /CS_ROM = Y0; WE via JP16
//   80000h-FFFFFh  RAM  AS6C4008   512 KB (IC2)  /CS_RAM = Y1
//
// EXTERNAL I/O (only A7..A0 decoded -> mirrored for every A15..A8)
//   0Ch  W  RTC latch (IC10 74LS174: b4 CE, b5 /WE, b6 SCLK, b7 DIN) + SD /CS = b2 (IC6B)
//   0Ch  R  RTC data on b0 (IC9A)
//   0Eh  W  RTC latch (A1 ignored by IC7) + status LED2 = b0 (IC6A, 0 = on)
//   0Eh  R  RTC data on b0
//   60h  W  PSG data write          (A3=0)   } IC17 Y3 (A7..A5 = 011), JP19 -> A4 don't care
//   68h  W  PSG register latch      (A3=1)   } IC15: G2A=/IORQ, G2B=A1 -> A1 must be 0
//   68h  R  PSG data read
//   (mirrors: 60h-7Fh with A1=0 for the PSG; 0Ch/0Eh need M1 high)
//
// SOUND CARD: two SN76489AN (write-only, 3.579545 MHz), first = LEFT, second = RIGHT.
//   Recommended jumpers (ColecoVision compatible, = RomWBW SNMODE_RC):
//     SN #1 at FFh, SN #2 at FBh. Decoded bits: A7..A5 = 111 and A2 (mask E4h).
//   Alternative: --sn-ports 00,01 (full decode).
// BAFFAVISION GAMEPORT: OUT 80h-9Fh keypad mode, OUT C0h-DFh joystick, IN E0h-FFh read.
// TMS9918 card: B0h-BFh, mirror A0h-AFh, A0 = MODE; /INT -> Z180 /INT0.
//
// Z180 INTERNAL I/O: 64 ports at ICR base (00h at reset, C0h under RomWBW); answers only
// when A15..A8 = 0, before any external decoder (handled in the core).
#pragma once
#include "machine.h"
#include "core/z180_cpu.h"
#include "dev/sdcard.h"

class Board : public Machine, public IZ180Bus {
public:
    explicit Board(const BoardConfig& cfg);

    // IZ180Bus
    uint8_t memRead(uint32_t phys) override;
    void    memWrite(uint32_t phys, uint8_t v) override;
    uint8_t ioRead(uint16_t port) override;
    void    ioWrite(uint16_t port, uint8_t v) override;

    // Machine
    const char* name() const override { return "Baffa 2+ (Z8S180)"; }
    void reset() override;
    uint64_t run(uint64_t phiCycles) override;
    double clockHz() const override { return cpu.phiHz(); }
    void attachSerial(int ch, ISerialEndpoint* ep) override { cpu.attachAsci(ch, ep); }
    bool openDisk(const std::string& path) override { return sd.open(path); }
    std::string diskInfo() const override;
    void setDiskLog(std::FILE* f) override { sd.log = f; }
    void setTrace(void (*fn)(uint16_t)) override { cpu.setTrace(fn); }
    uint32_t translate(uint16_t la) const override { return cpu.translate(la); }

    Z180Cpu cpu;
    SDCard sd;
    bool ledOn = true;                 // LED2 lit at reset (IC6A cleared)

private:
    void tmsIrqChanged(bool level) override { cpu.setInt(0, level); }
    bool psgSelected(uint16_t port) const { return (port & 0xE2) == (cfg.psgBase & 0xE0); }
};
