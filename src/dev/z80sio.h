// z80sio.h - Zilog Z80 SIO/2, asynchronous mode (RC2014 SIO/2 module layout):
//   base+0 channel A control   base+1 channel A data
//   base+2 channel B control   base+3 channel B data
// Implemented: WR0 pointer and commands, WR1 interrupt enables (+ status affects vector),
// WR2 vector, WR3 Rx enable, WR5 Tx enable / RTS / DTR; RR0, RR1, RR2.
// Interrupts: Rx (first char / all chars), Tx buffer empty; IM2 vector with the standard
// "status affects vector" encoding. Baud rate is fixed by the board clock (CLK/64): bytes are
// paced at 'byteClocks' CPU clocks per character so the guest sees realistic timing.
#pragma once
#include <cstdint>
#include "../core/serial.h"

class Z80SIO {
public:
    void attach(int ch, ISerialEndpoint* ep) { ch_[ch & 1].ep = ep; }
    void reset() { for (auto& c : ch_) { auto* ep = c.ep; c = Chan{}; c.ep = ep; } }
    uint32_t byteClocks = 640;         // 7.3728 MHz / 115200 baud * 10 bits

    uint8_t read(uint8_t off) {
        Chan& c = ch_[(off >> 1) & 1];
        if (off & 1) {                                     // data
            c.rxAvail = false;
            return c.rxData;
        }
        const uint8_t ptr = c.ptr; c.ptr = 0;               // control: RR[ptr]
        switch (ptr) {
        case 0: {
            uint8_t v = 0;
            if (c.rxAvail) v |= 0x01;
            if (&c == &ch_[0] && irq()) v |= 0x02;         // INT pending (channel A only)
            if (!c.txBusy) v |= 0x04;                      // Tx buffer empty
            if (!c.ep || c.ep->dcd()) v |= 0x08;           // DCD
            if (!c.ep || c.ep->cts()) v |= 0x20;           // CTS
            return v;
        }
        case 1: return c.txBusy ? 0x00 : 0x01;              // all sent
        case 2: return &c == &ch_[1] ? vector() : 0x00;   // RR2 only on channel B
        default: return 0x00;
        }
    }

    void write(uint8_t off, uint8_t v) {
        Chan& c = ch_[(off >> 1) & 1];
        if (off & 1) {                                     // data -> transmitter
            c.tx = v; c.txBusy = true; c.txTimer = byteClocks; c.txIntPending = false;
            return;
        }
        if (c.ptr == 0) {                                  // WR0
            c.ptr = v & 7;
            switch ((v >> 3) & 7) {
            case 3: { auto* ep = c.ep; c = Chan{}; c.ep = ep; break; }   // channel reset
            case 4: c.rxIntArmed = true; break;            // enable int on next Rx char
            case 5: c.txIntPending = false; break;         // reset TxINT pending
            default: break;                                // ext/status, error reset, RETI
            }
            return;
        }
        c.wr[c.ptr] = v; c.ptr = 0;
    }

    void tick(uint32_t clocks) {
        for (auto& c : ch_) {
            if (c.txBusy) {
                if (c.txTimer > clocks) c.txTimer -= clocks;
                else {
                    c.txBusy = false;
                    if ((c.wr[5] & 0x08) && c.ep) c.ep->txFromCpu(c.tx);      // Tx enable
                    if (c.wr[1] & 0x02) c.txIntPending = true;
                }
            }
            if (c.rxTimer > clocks) c.rxTimer -= clocks;
            else {
                c.rxTimer = byteClocks;
                uint8_t b;
                if ((c.wr[3] & 0x01) && !c.rxAvail && c.ep && c.ep->rxToCpu(b)) {   // Rx enable
                    c.rxData = b; c.rxAvail = true;
                }
            }
        }
    }

    bool irq() const { return source() >= 0; }
    // IM2 vector (WR2 of channel B, with status affects vector in WR1B bit 2)
    uint8_t vector() const {
        const uint8_t base = ch_[1].wr[2];
        if (!(ch_[1].wr[1] & 0x04)) return base;
        int s = source(); if (s < 0) s = 3;                // "no interrupt" = special Rx B code
        return uint8_t((base & 0xF1) | (s << 1));
    }

private:
    struct Chan {
        ISerialEndpoint* ep = nullptr;
        uint8_t wr[8]{};
        uint8_t ptr = 0, rxData = 0, tx = 0;
        bool rxAvail = false, txBusy = false, txIntPending = false, rxIntArmed = false;
        uint32_t txTimer = 0, rxTimer = 0;
    };
    // highest-priority pending source as the 3-bit vector code, -1 = none
    // codes: B tx 0, B ext 1, B rx 2, B special 3, A tx 4, A ext 5, A rx 6, A special 7
    int source() const {
        for (int i = 0; i < 2; ++i) {
            const Chan& c = ch_[i];
            const int base = i == 0 ? 4 : 0;
            const uint8_t mode = (c.wr[1] >> 3) & 3;       // Rx int: 0 off, 1 first, 2/3 all
            if (c.rxAvail && (mode >= 2 || (mode == 1 && c.rxIntArmed))) return base + 2;
            if (c.txIntPending && (c.wr[1] & 0x02)) return base + 0;
        }
        return -1;
    }
    Chan ch_[2];
};
