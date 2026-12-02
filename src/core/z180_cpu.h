// z180_cpu.h - Z8S180 CPU for baffa2emu.
//
// The instruction core and on-chip peripherals come from z180emu (Michal Tomek), itself a
// C port of Juergen Buchmueller's MAME Z180 core: full Z80 + Z180 opcode set (IN0/OUT0, TST,
// TSTIO, MLT, SLP, OTIM/OTDM...), Z180 cycle tables, TRAP, MMU, PRT0/1, DMA0/1, ASCI0/1,
// interrupt vectoring (IL/ITC). baffa2emu adds CSIO data transfer (for the SD card) and
// cycle-based ASCI clocking. See third_party/z180emu/PATCHES.md.
//
// The core keeps global state, so only one Z180Cpu may exist per process.
#pragma once
#include <cstdint>
#include "serial.h"

class IZ180Bus {
public:
    virtual ~IZ180Bus() = default;
    virtual uint8_t memRead(uint32_t phys) = 0;            // 20-bit physical address
    virtual void    memWrite(uint32_t phys, uint8_t v) = 0;
    virtual uint8_t ioRead(uint16_t port) = 0;             // external I/O only
    virtual void    ioWrite(uint16_t port, uint8_t v) = 0;
};

class ISpiDevice {
public:
    virtual ~ISpiDevice() = default;
    virtual uint8_t spiTransfer(uint8_t mosi) = 0;         // MSB first, as the device sees it
};

class Z180Cpu {
public:
    // Internal register offsets used by the board/front end
    enum : uint8_t { CNTR = 0x0A, TRDR = 0x0B, TCR = 0x10, CMR = 0x1E, CCR = 0x1F,
                     IL = 0x33, ITC = 0x34, CBR = 0x38, BBR = 0x39, CBAR = 0x3A, ICR = 0x3F };
    enum Reg { PC, SP, AF, BC, DE, HL, IX, IY, I, R, IM, IFF1, HALT };

    Z180Cpu(IZ180Bus& bus, double xtalHz);
    ~Z180Cpu();
    Z180Cpu(const Z180Cpu&) = delete;
    Z180Cpu& operator=(const Z180Cpu&) = delete;

    void attachAsci(int ch, ISerialEndpoint* ep) { asci_[ch & 1] = ep; }
    void attachSpi(ISpiDevice* d) { spi_ = d; }
    void setTrace(void (*fn)(uint16_t pc)) ;

    void reset();
    uint64_t run(uint64_t phiCycles);                     // returns clocks executed

    uint16_t reg(Reg r) const;
    uint8_t  in(uint16_t port);                            // as the CPU would (ICR aware)
    void     out(uint16_t port, uint8_t v);
    uint8_t  internal(uint8_t offset) const;               // side-effect-free registers only
    uint32_t translate(uint16_t logical) const;            // MMU
    double   phiHz() const;                                // XTAL/2 at reset, XTAL with CCR.7
    uint64_t instructions() const;

    void setNmi(bool on);
    void setInt(int line, bool on);

private:
    static uint8_t cbMemRead(void* u, uint32_t a);
    static void    cbMemWrite(void* u, uint32_t a, uint8_t v);
    static uint8_t cbIoRead(void* u, uint16_t p);
    static void    cbIoWrite(void* u, uint16_t p, uint8_t v);
    static int     cbAsciRx(void* u, int ch);
    static void    cbAsciTx(void* u, int ch, uint8_t v);
    static int     cbCsio(void* u, int tx);
    static void    cbTrace(void* u, uint16_t pc);

    IZ180Bus& bus_;
    double xtal_;
    ISerialEndpoint* asci_[2]{nullptr, nullptr};
    ISpiDevice* spi_ = nullptr;
    void (*trace_)(uint16_t) = nullptr;
};
