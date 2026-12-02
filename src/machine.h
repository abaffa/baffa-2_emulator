// machine.h - what the Baffa 2+ (Z180) and the Baffa-2 Z80 configuration have in common:
// ROM/RAM, DS1302, YM2149, and the BaffaVision expansion set (TMS9918, SN76489 card, gameport).
// The front end (main.cpp) only talks to this interface.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "core/serial.h"
#include "dev/flash_sst39.h"
#include "dev/ds1302.h"
#include "dev/ay8910.h"
#include "dev/tms9918.h"
#include "dev/sn76489.h"
#include "dev/gameport.h"

struct BoardConfig {
    // ---- Baffa 2+ (Z180)
    double xtalHz = 18432000.0;        // X1 oscillator -> EXTAL
    bool romWriteEnable = false;       // JP16 (Z180) / ROM write jumper (Z80 512K module)
    uint8_t psgBase = 0x60;            // Z180: JP18 (00h..E0h) ; JP19 = VCC
    bool psgClockDiv2 = true;          // JP20 on: YM2149 /2 with 3.579545 MHz crystal
    // ---- Baffa-2 Z80 (RC2014-style backplane)
    double z80ClockHz = 7372800.0;     // RC2014 standard clock
    uint8_t z80AyReg = 0xD8, z80AyData = 0xD0;   // YM2149 card, RomWBW AYMODE_RC2014
    bool tmsNmi = true;                // Z80: VDP /INT -> /NMI (ColecoVision / BaffaVision)
    // ---- BaffaVision expansion set (both machines)
    bool tmsEnabled = false;           // TMS9918 card present
    uint8_t tmsBase = 0xA0;            // decoded when (port & tmsMask) == tmsBase
    uint8_t tmsMask = 0xE0;            // A7..A5: B0h-BFh + mirror A0h-AFh; A0 = MODE
    bool snEnabled = true;             // SN76489 sound card (2 chips)
    double snClockHz = 3579545.0;
    uint8_t snPort[2] = {0xFF, 0xFB};  // SN #1 (left), SN #2 (right)
    uint8_t snMask = 0xE4;             // address bits the card decodes (A7, A6, A5, A2)
    bool gameportEnabled = true;       // BaffaVision Gameport
};

class Machine {
public:
    explicit Machine(const BoardConfig& c);
    virtual ~Machine() = default;

    virtual const char* name() const = 0;
    virtual void reset();
    virtual uint64_t run(uint64_t clocks) = 0;           // returns clocks executed
    virtual double clockHz() const = 0;                  // current CPU clock
    virtual void attachSerial(int ch, ISerialEndpoint* ep) = 0;
    virtual bool openDisk(const std::string& path) = 0;  // SD (Z180) or CF (Z80) image
    virtual std::string diskInfo() const = 0;
    virtual void setDiskLog(std::FILE* f) = 0;
    virtual void setTrace(void (*fn)(uint16_t pc)) = 0;
    virtual uint32_t translate(uint16_t logical) const = 0;
    virtual uint8_t ioRead(uint16_t port) = 0;
    virtual void ioWrite(uint16_t port, uint8_t v) = 0;

    bool takeFrame() { bool f = frameReady_; frameReady_ = false; return f; }   // new TMS frame?

    BoardConfig cfg;
    FlashSST39 rom;
    std::vector<uint8_t> ram;
    DS1302 rtc;
    AY8910 psg;
    TMS9918 tms;
    SN76489 sn[2];                     // [0] SN #1 left, [1] SN #2 right
    GamePort gameport;

protected:
    // BaffaVision cards, identical on both machines. Writes may hit several decoders at once
    // (the gameport only latches the mode), so expansionWrite never stops the caller.
    bool expansionRead(uint8_t p, uint8_t& v);
    void expansionWrite(uint8_t p, uint8_t v);
    // Split 'budget' clocks at every 60 Hz TMS frame; 'exec' runs the CPU for n clocks.
    template <class Exec> uint64_t runFrames(uint64_t budget, Exec exec);
    virtual void tmsIrqChanged(bool level) = 0;          // route VDP /INT to the CPU

    bool tmsSelected(uint8_t p) const { return cfg.tmsEnabled && (p & cfg.tmsMask) == cfg.tmsBase; }
    uint64_t frameClock_ = 0;
    bool frameReady_ = false;
};

template <class Exec>
uint64_t Machine::runFrames(uint64_t budget, Exec exec) {
    if (!cfg.tmsEnabled) return exec(budget);
    uint64_t done = 0;
    while (done < budget) {
        const uint64_t frame = uint64_t(clockHz() / 60.0);
        const uint64_t left = frameClock_ < frame ? frame - frameClock_ : 1;
        const uint64_t ran = exec(budget - done < left ? budget - done : left);
        done += ran; frameClock_ += ran;
        if (frameClock_ >= frame) {
            frameClock_ -= frame;
            tms.vblank();
            tmsIrqChanged(tms.irq());
            frameReady_ = true;
        }
    }
    return done;
}
