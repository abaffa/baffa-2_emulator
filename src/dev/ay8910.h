// ay8910.h - YM2149 / AY-3-8910 PSG (U2).
// Clock: 3.579545 MHz crystal; with JP20 (YM2149 pin 26 low) the chip divides by 2.
// Bus decode (default jumpers, JP21 = A3, JP12 = CS, JP18 pin 7 = 60h):
//   OUT (68h) -> latch register address   (BDIR=1, BC1=1)
//   OUT (60h) -> write data               (BDIR=1, BC1=0)
//   IN  (68h) -> read data                (BDIR=0, BC1=1)
// Audio is rendered at the host sample rate; the CPU thread writes registers under a mutex.
#pragma once
#include <cstdint>
#include <mutex>
#include <cmath>
#include "sound.h"

class AY8910 : public ISoundSource {
public:
    explicit AY8910(double clockHz = 3579545.0 / 2.0) { setClock(clockHz); reset(); }

    void setClock(double hz) { clock_ = hz; }
    void setSampleRate(int sr) override { sr_ = sr; }
    void reset() { std::lock_guard<std::mutex> g(m_); for (auto& r : reg_) r = 0; reg_[7] = 0xFF; addr_ = 0; }

    void latchAddress(uint8_t a) { addr_ = a & 0x0F; }
    void writeData(uint8_t v) {
        static const uint8_t mask[16] = {0xFF,0x0F,0xFF,0x0F,0xFF,0x0F,0x1F,0xFF,
                                         0x1F,0x1F,0x1F,0xFF,0xFF,0x0F,0xFF,0xFF};
        std::lock_guard<std::mutex> g(m_);
        reg_[addr_] = v & mask[addr_];
        if (addr_ == 13) { envStep_ = 0; envHold_ = false; envAttack_ = (v & 4) ? 0 : 0x1F; }
    }
    uint8_t readData() { std::lock_guard<std::mutex> g(m_); return reg_[addr_]; }

    // IOA/IOB go to the IOBAR header; hook them here if you emulate something on it.
    uint8_t portA() const { return reg_[14]; }
    uint8_t portB() const { return reg_[15]; }

    // Render mono float samples in [-1, 1] (called from the audio thread).
    void render(float* out, int n) override {
        std::lock_guard<std::mutex> g(m_);
        const double step = clock_ / 8.0 / sr_;          // internal tick = clock/8
        for (int i = 0; i < n; ++i) {
            acc_ += step;
            while (acc_ >= 1.0) { acc_ -= 1.0; tickChip(); }
            float s = 0;
            for (int ch = 0; ch < 3; ++ch) {
                const bool toneOff = reg_[7] & (1 << ch), noiseOff = reg_[7] & (8 << ch);
                const bool on = (toneOut_[ch] || toneOff) && ((noise_ & 1) || noiseOff);
                const uint8_t vr = reg_[8 + ch];
                const int lvl = (vr & 0x10) ? envVol() : ((vr & 0x0F) * 2 + 1);
                if (on) s += vol(lvl);
            }
            const float x = s / 3.0f;
            out[i] = (x - dcTrack(x)) * 1.6f;           // remove DC (AC-coupled output caps)
        }
    }

private:
    float dcTrack(float x) { avg_ += (x - avg_) * 0.0005f; return avg_; }
    static float vol(int l) {                            // YM2149 32-step log table
        return l <= 0 ? 0.0f : float(std::pow(10.0, (l - 31) * 1.5 / 20.0));
    }
    int envVol() const {
        const int v = envStep_ & 0x1F;
        return (v ^ envAttack_) & 0x1F;
    }
    void tickChip() {
        for (int ch = 0; ch < 3; ++ch) {                 // tone: toggle every 'period' ticks
            int per = reg_[ch * 2] | (reg_[ch * 2 + 1] << 8); if (!per) per = 1;
            if (++toneCnt_[ch] >= per) { toneCnt_[ch] = 0; toneOut_[ch] ^= 1; }
        }
        if ((noiseDiv_ ^= 1) == 0) {                     // noise runs at half rate
            int per = reg_[6] & 0x1F; if (!per) per = 1;
            if (++noiseCnt_ >= per) {
                noiseCnt_ = 0;
                noise_ = (noise_ >> 1) | (((noise_ ^ (noise_ >> 3)) & 1) << 16);
            }
        }
        int ep = reg_[11] | (reg_[12] << 8); if (!ep) ep = 1;
        if (++envCnt_ >= ep) { envCnt_ = 0; envTick(); }
    }
    void envTick() {                                     // 32 steps per cycle (YM2149)
        if (envHold_) return;
        const uint8_t sh = reg_[13];
        if (++envStep_ < 32) return;
        const bool cont = sh & 8, alt = sh & 2, hold = sh & 1;
        if (!cont) { envHold_ = true; envStep_ = 31; envAttack_ = 0x1F; return; }  // ends at 0
        if (hold)  { envHold_ = true; envStep_ = 31; if (alt) envAttack_ ^= 0x1F; return; }
        envStep_ = 0; if (alt) envAttack_ ^= 0x1F;
    }

    std::mutex m_;
    double clock_ = 1789772.5, acc_ = 0; int sr_ = 44100;
    uint8_t reg_[16]{}; uint8_t addr_ = 0;
    int toneCnt_[3]{}; bool toneOut_[3]{};
    int noiseCnt_ = 0, noiseDiv_ = 0; uint32_t noise_ = 1;
    int envCnt_ = 0, envStep_ = 0; uint8_t envAttack_ = 0; bool envHold_ = false;
    float avg_ = 0;
};
