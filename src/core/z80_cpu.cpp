#include "z80_cpu.h"

void Z80Cpu::reset() {
    z80_init(&z_);
    z_.read_byte = &rd; z_.write_byte = &wr;
    z_.port_in = &in;   z_.port_out = &out;
    z_.userdata = this;
    int_ = false;
}

int Z80Cpu::step() {
    z_.int_pending = int_;                 // level-triggered /INT
    z_.int_data = vec_;
    if (trace_ && !z_.halted) trace_(z_.pc);
    const unsigned long before = z_.cyc;
    z80_step(&z_);
    ++instr_;
    return int(z_.cyc - before);
}

uint16_t Z80Cpu::reg(Reg r) const {
    switch (r) {
    case PC: return z_.pc;  case SP: return z_.sp;
    case AF: {
        const uint8_t f = uint8_t(z_.sf << 7 | z_.zf << 6 | z_.yf << 5 | z_.hf << 4 |
                                  z_.xf << 3 | z_.pf << 2 | z_.nf << 1 | z_.cf);
        return uint16_t(z_.a << 8 | f);
    }
    case BC: return uint16_t(z_.b << 8 | z_.c);
    case DE: return uint16_t(z_.d << 8 | z_.e);
    case HL: return uint16_t(z_.h << 8 | z_.l);
    case IX: return z_.ix;  case IY: return z_.iy;
    case I: return z_.i;    case IM: return z_.interrupt_mode;
    case IFF1: return z_.iff1; case HALT: return z_.halted;
    }
    return 0;
}
