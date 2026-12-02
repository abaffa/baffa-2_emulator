// sn76489.h - TI SN76489AN programmable sound generator (write-only).
// 3 square-wave tone channels (10-bit period) + 1 noise channel, 16 attenuation steps of 2 dB.
// Clock is usually 3.579545 MHz; the chip divides it by 16 internally.
//
// Write protocol:
//   1 c c t d d d d   LATCH: channel c (0-2 tone, 3 noise), t = 1 volume / 0 tone-or-noise,
//                     dddd = attenuation, low 4 bits of the tone period, or noise control
//   0 x d d d d d d   DATA: high 6 bits of the tone period (or volume/noise again for the
//                     latched register)
// Noise control: bit 2 = white (1) / periodic (0); bits 1-0 = rate N/512, N/1024, N/2048, tone 2.
// LFSR: 15 bits, taps on bits 0 and 1 (TI variant; Sega's 16-bit/0x0009 variant differs).
#pragma once
#include <cmath>
#include <cstdint>
#include <mutex>
#include "sound.h"

class SN76489 : public ISoundSource {
public:
    explicit SN76489(double clockHz = 3579545.0) : clock_(clockHz) { reset(); }

    void reset() {
        std::lock_guard<std::mutex> g(m_);
        for (int i = 0; i < 4; ++i) { vol_[i] = 0x0F; period_[i] = 0; count_[i] = 0; out_[i] = false; }
        noiseCtl_ = 0; lfsr_ = 0x4000; latchCh_ = 0; latchVol_ = false;
    }

    void write(uint8_t v) {
        std::lock_guard<std::mutex> g(m_);
        if (v & 0x80) {                                   // latch + low data
            latchCh_ = (v >> 5) & 3; latchVol_ = v & 0x10;
            if (latchVol_) vol_[latchCh_] = v & 0x0F;
            else if (latchCh_ == 3) { noiseCtl_ = v & 0x07; lfsr_ = 0x4000; }
            else period_[latchCh_] = uint16_t((period_[latchCh_] & 0x3F0) | (v & 0x0F));
        } else {                                          // data byte
            if (latchVol_) vol_[latchCh_] = v & 0x0F;
            else if (latchCh_ == 3) { noiseCtl_ = v & 0x07; lfsr_ = 0x4000; }
            else period_[latchCh_] = uint16_t((period_[latchCh_] & 0x00F) | ((v & 0x3F) << 4));
        }
    }

    void setClock(double hz) { clock_ = hz; }
    void setSampleRate(int sr) override { sr_ = sr; }

    void render(float* out, int n) override {
        std::lock_guard<std::mutex> g(m_);
        const double step = clock_ / 16.0 / sr_;          // chip ticks per output sample
        for (int i = 0; i < n; ++i) {
            acc_ += step;
            while (acc_ >= 1.0) { acc_ -= 1.0; tick(); }
            float s = 0;
            for (int ch = 0; ch < 4; ++ch) {
                const bool high = ch < 3 ? out_[ch] : (lfsr_ & 1);
                if (high) s += level(vol_[ch]);
            }
            const float x = s / 4.0f;
            avg_ += (x - avg_) * 0.0005f;                 // AC coupling
            out[i] = (x - avg_) * 1.6f;
        }
    }

private:
    static float level(uint8_t att) {                     // 2 dB per step, 15 = off
        return att >= 15 ? 0.0f : float(std::pow(10.0, -2.0 * att / 20.0));
    }
    void tick() {
        for (int ch = 0; ch < 3; ++ch) {
            if (count_[ch] > 0) --count_[ch];
            if (count_[ch] == 0) {
                const uint16_t p = period_[ch];
                count_[ch] = p ? p : 0x400;               // period 0 behaves as 1024 on the TI part
                out_[ch] = p <= 1 ? true : !out_[ch];     // period 0/1: constant level (PCM trick)
            }
        }
        if (count_[3] > 0) --count_[3];
        if (count_[3] == 0) {
            const uint8_t r = noiseCtl_ & 3;
            count_[3] = r == 3 ? (period_[2] ? period_[2] : 0x400) : uint16_t(0x10 << r);
            out_[3] = !out_[3];
            if (out_[3]) {                                // shift on the rising edge
                const uint16_t fb = (noiseCtl_ & 4) ? ((lfsr_ ^ (lfsr_ >> 1)) & 1) : (lfsr_ & 1);
                lfsr_ = uint16_t((lfsr_ >> 1) | (fb << 14));
            }
        }
    }

    std::mutex m_;
    double clock_, acc_ = 0; int sr_ = 44100;
    uint8_t vol_[4]{}; uint16_t period_[4]{}; uint16_t count_[4]{}; bool out_[4]{};
    uint8_t noiseCtl_ = 0; uint16_t lfsr_ = 0x4000;
    uint8_t latchCh_ = 0; bool latchVol_ = false;
    float avg_ = 0;
};
