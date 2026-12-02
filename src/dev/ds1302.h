// ds1302.h - DS1302 RTC (IC8) bit-banged through the 74LS174 latch at port 0Ch.
//   write 0Ch/0Eh: bit7 = DATA in, bit6 = SCLK, bit5 = /WE (0 = CPU drives I/O), bit4 = CE
//   read  0Ch/0Eh: bit0 = DATA out (74LS125 IC9A)
// Clock registers follow host time plus an offset set by guest writes.
#pragma once
#include <cstdint>
#include <ctime>
#include <array>

class DS1302 {
public:
    // Called with the latched value whenever the CPU writes the RTC port.
    void latch(uint8_t v) {
        const bool ce = v & 0x10, clk = v & 0x40, din = v & 0x80;
        weLow_ = !(v & 0x20);
        if (!ce) { ce_ = false; bitPos_ = 0; cmd_ = 0; haveCmd_ = false; clk_ = clk; return; }
        if (!ce_) { ce_ = true; bitPos_ = 0; cmd_ = 0; haveCmd_ = false; burstIdx_ = 0; }

        if (clk && !clk_) onRise(din);
        else if (!clk && clk_) onFall();
        clk_ = clk;
    }
    uint8_t readBit() const { return outBit_ ? 1 : 0; }

private:
    static void localTime(std::time_t t, std::tm& tm) {
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
    }
    static uint8_t bcd(int v) { return uint8_t(((v / 10) << 4) | (v % 10)); }
    static int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

    uint8_t readReg(int r) {
        std::time_t t = std::time(nullptr) + offset_;
        std::tm tm{}; localTime(t, tm);
        switch (r) {
        case 0: return bcd(tm.tm_sec) | (halt_ ? 0x80 : 0);
        case 1: return bcd(tm.tm_min);
        case 2: return bcd(tm.tm_hour);                 // 24h mode
        case 3: return bcd(tm.tm_mday);
        case 4: return bcd(tm.tm_mon + 1);
        case 5: return bcd(tm.tm_wday == 0 ? 7 : tm.tm_wday);
        case 6: return bcd(tm.tm_year % 100);
        case 7: return wp_ ? 0x80 : 0;
        case 8: return tcs_;
        default: return 0;
        }
    }
    void writeReg(int r, uint8_t v) {
        if (wp_ && r != 7) return;
        std::time_t now = std::time(nullptr);
        std::time_t cur = now + offset_;
        std::tm tm{}; localTime(cur, tm);
        switch (r) {
        case 0: tm.tm_sec = unbcd(v & 0x7F); halt_ = v & 0x80; break;
        case 1: tm.tm_min = unbcd(v); break;
        case 2: tm.tm_hour = unbcd(v & 0x3F); break;
        case 3: tm.tm_mday = unbcd(v); break;
        case 4: tm.tm_mon = unbcd(v) - 1; break;
        case 5: return;
        case 6: tm.tm_year = 100 + unbcd(v); break;
        case 7: wp_ = v & 0x80; return;
        case 8: tcs_ = v; return;
        default: return;
        }
        offset_ = std::mktime(&tm) - now;
    }

    uint8_t currentByte() {
        const int a = (cmd_ >> 1) & 0x1F;
        const bool ram = cmd_ & 0x40;
        if (a == 31) return ram ? ram_[burstIdx_ % 31] : readReg(burstIdx_);  // burst
        return ram ? ram_[a % 31] : readReg(a);
    }
    void storeByte(uint8_t v) {
        const int a = (cmd_ >> 1) & 0x1F;
        const bool ram = cmd_ & 0x40;
        const int idx = (a == 31) ? burstIdx_ : a;
        if (ram) { if (!wp_) ram_[idx % 31] = v; } else writeReg(idx, v);
    }

    void onRise(bool din) {
        if (!haveCmd_) {
            if (din) cmd_ |= 1 << bitPos_;
            if (++bitPos_ == 8) {
                haveCmd_ = true; bitPos_ = 0;
                if (cmd_ & 1) { shift_ = currentByte(); }   // read: first bit appears on next fall
            }
        } else if (!(cmd_ & 1)) {
            if (din) shift_ |= 1 << bitPos_; else shift_ &= ~(1 << bitPos_);
            if (++bitPos_ == 8) { storeByte(shift_); shift_ = 0; bitPos_ = 0; ++burstIdx_; }
        }
    }
    void onFall() {
        if (!haveCmd_ || !(cmd_ & 1)) return;
        outBit_ = (shift_ >> bitPos_) & 1;
        if (++bitPos_ == 8) { bitPos_ = 0; ++burstIdx_; shift_ = currentByte(); }
    }

    bool ce_ = false, clk_ = false, weLow_ = false, haveCmd_ = false, outBit_ = false;
    bool wp_ = false, halt_ = false;
    uint8_t cmd_ = 0, shift_ = 0, tcs_ = 0x5C;
    int bitPos_ = 0, burstIdx_ = 0;
    long long offset_ = 0;
    std::array<uint8_t, 31> ram_{};
};
