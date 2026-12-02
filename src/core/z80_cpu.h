// z80_cpu.h - Zilog Z80 for the Baffa-2 Z80 machine, wrapping the superzazu/z80 core (MIT).
// Unlike the Z180 there is no MMU and no internal I/O: every port goes to the board.
#pragma once
#include <cstdint>

extern "C" {
#include "../../third_party/z80/z80.h"
}

class IZ80Bus {
public:
    virtual ~IZ80Bus() = default;
    virtual uint8_t memRead(uint16_t a) = 0;               // logical; the board does paging
    virtual void    memWrite(uint16_t a, uint8_t v) = 0;
    virtual uint8_t ioRead(uint8_t port) = 0;
    virtual void    ioWrite(uint8_t port, uint8_t v) = 0;
};

class Z80Cpu {
public:
    enum Reg { PC, SP, AF, BC, DE, HL, IX, IY, I, IM, IFF1, HALT };

    explicit Z80Cpu(IZ80Bus& bus) : bus_(bus) { reset(); }
    void reset();
    // Execute one instruction (and accept a pending interrupt). Returns T-states.
    int step();

    // /INT is level triggered: set it before each step. 'vector' is what the
    // interrupting device puts on the bus (IM2 low byte, or the opcode in IM0).
    void setInt(bool asserted, uint8_t vector = 0xFF) { int_ = asserted; vec_ = vector; }
    // /NMI is edge triggered.
    void nmiEdge() { z80_gen_nmi(&z_); }

    uint16_t reg(Reg r) const;
    void setTrace(void (*fn)(uint16_t pc)) { trace_ = fn; }
    uint64_t instructions() const { return instr_; }

private:
    static uint8_t rd(void* u, uint16_t a)             { return static_cast<Z80Cpu*>(u)->bus_.memRead(a); }
    static void    wr(void* u, uint16_t a, uint8_t v)  { static_cast<Z80Cpu*>(u)->bus_.memWrite(a, v); }
    static uint8_t in(z80* z, uint8_t p)               { return static_cast<Z80Cpu*>(z->userdata)->bus_.ioRead(p); }
    static void    out(z80* z, uint8_t p, uint8_t v)   { static_cast<Z80Cpu*>(z->userdata)->bus_.ioWrite(p, v); }

    IZ80Bus& bus_;
    z80 z_{};
    bool int_ = false;
    uint8_t vec_ = 0xFF;
    void (*trace_)(uint16_t) = nullptr;
    uint64_t instr_ = 0;
};
