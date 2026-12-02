// z180_cpu.cpp - C++ wrapper over the z180emu core (via z180_glue).
#include "z180_cpu.h"
#include "z180_glue.h"
#include <algorithm>
#include <stdexcept>

static Z180Cpu* g_instance = nullptr;

static inline uint8_t bitrev(uint8_t v) {
    v = uint8_t((v & 0xF0) >> 4 | (v & 0x0F) << 4);
    v = uint8_t((v & 0xCC) >> 2 | (v & 0x33) << 2);
    return uint8_t((v & 0xAA) >> 1 | (v & 0x55) << 1);
}

Z180Cpu::Z180Cpu(IZ180Bus& bus, double xtalHz) : bus_(bus), xtal_(xtalHz) {
    if (g_instance) throw std::logic_error("only one Z180Cpu per process (z180emu is single-instance)");
    g_instance = this;
    z180g_callbacks cb{};
    cb.user = this;
    cb.mem_read = &cbMemRead;  cb.mem_write = &cbMemWrite;
    cb.io_read = &cbIoRead;    cb.io_write = &cbIoWrite;
    cb.asci_rx = &cbAsciRx;    cb.asci_tx = &cbAsciTx;
    cb.csio_xfer = &cbCsio;    cb.trace = &cbTrace;
    z180g_create(&cb, uint32_t(xtalHz));
}

Z180Cpu::~Z180Cpu() { g_instance = nullptr; }

void Z180Cpu::setTrace(void (*fn)(uint16_t)) { trace_ = fn; z180g_trace_enable(fn != nullptr); }
void Z180Cpu::reset() { z180g_reset(); }
uint64_t Z180Cpu::run(uint64_t n) {
    uint64_t done = 0;
    while (done < n) {
        const int chunk = int(std::min<uint64_t>(n - done, 1u << 20));
        done += uint64_t(z180g_execute(chunk));
    }
    return done;
}

uint16_t Z180Cpu::reg(Reg r) const { return uint16_t(z180g_reg(int(r))); }
uint8_t  Z180Cpu::in(uint16_t p) { return z180g_in(p); }
void     Z180Cpu::out(uint16_t p, uint8_t v) { z180g_out(p, v); }
uint8_t  Z180Cpu::internal(uint8_t off) const { return z180g_internal(off); }
uint32_t Z180Cpu::translate(uint16_t la) const { return z180g_translate(la); }
uint64_t Z180Cpu::instructions() const { return z180g_instructions(); }
void Z180Cpu::setNmi(bool on) { z180g_set_nmi(on); }
void Z180Cpu::setInt(int line, bool on) { z180g_set_int(line, on); }

double Z180Cpu::phiHz() const {
    double f = (internal(CCR) & 0x80) ? xtal_ : xtal_ / 2.0;   // CCR.7: XTAL/1
    if (internal(CMR) & 0x80) f *= 2.0;                        // CMR.7: x2 multiplier
    return f;
}

// ---- callbacks from the C core ----------------------------------------------
uint8_t Z180Cpu::cbMemRead(void* u, uint32_t a)            { return static_cast<Z180Cpu*>(u)->bus_.memRead(a); }
void    Z180Cpu::cbMemWrite(void* u, uint32_t a, uint8_t v){ static_cast<Z180Cpu*>(u)->bus_.memWrite(a, v); }
uint8_t Z180Cpu::cbIoRead(void* u, uint16_t p)             { return static_cast<Z180Cpu*>(u)->bus_.ioRead(p); }
void    Z180Cpu::cbIoWrite(void* u, uint16_t p, uint8_t v) { static_cast<Z180Cpu*>(u)->bus_.ioWrite(p, v); }

int Z180Cpu::cbAsciRx(void* u, int ch) {
    auto* ep = static_cast<Z180Cpu*>(u)->asci_[ch & 1];
    uint8_t b;
    return (ep && ep->rxToCpu(b)) ? b : -1;
}
void Z180Cpu::cbAsciTx(void* u, int ch, uint8_t v) {
    if (auto* ep = static_cast<Z180Cpu*>(u)->asci_[ch & 1]) ep->txFromCpu(v);
}

// CSIO shifts LSB first; SPI devices expect MSB first. Software (RomWBW) reverses the
// bits, so we reverse back at the pin boundary exactly like the real wiring does.
int Z180Cpu::cbCsio(void* u, int tx) {
    auto* spi = static_cast<Z180Cpu*>(u)->spi_;
    if (tx >= 0) { if (spi) spi->spiTransfer(bitrev(uint8_t(tx))); return 0xFF; }
    return bitrev(spi ? spi->spiTransfer(0xFF) : 0xFF);   // TXS idles high while receiving
}

void Z180Cpu::cbTrace(void* u, uint16_t pc) {
    if (auto fn = static_cast<Z180Cpu*>(u)->trace_) fn(pc);
}
