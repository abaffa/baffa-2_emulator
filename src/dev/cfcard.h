// cfcard.h - CompactFlash in True-IDE mode, 8-bit PIO (RC2014 CF module, RomWBW IDEMODE_RC).
//   base+0 data  +1 error/features  +2 sector count  +3..+5 LBA 0-23  +6 drive/head (LBA 24-27)
//   +7 status/command
// Commands: IDENTIFY (ECh), READ SECTORS (20h/21h), WRITE SECTORS (30h/31h), SET FEATURES (EFh:
// 01h 8-bit on / 81h off, others accepted), RECALIBRATE (1xh), INIT PARAMS (91h), DEVICE DIAG (90h),
// power commands (E0h-E7h). Anything else aborts (ERR + ABRT).
// Only the master device exists; with the slave selected the registers float (reads 00h status).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

#ifdef _WIN32
  #define CF_FSEEK _fseeki64
  #define CF_FTELL _ftelli64
#else
  #define CF_FSEEK fseeko
  #define CF_FTELL ftello
#endif

class CFCard {
public:
    ~CFCard() { if (f_) std::fclose(f_); }
    std::FILE* log = nullptr;

    bool open(const std::string& path) {
        f_ = std::fopen(path.c_str(), "r+b");
        if (!f_) return false;
        CF_FSEEK(f_, 0, SEEK_END);
        sectors_ = uint32_t(CF_FTELL(f_) / 512);
        reset();
        return true;
    }
    uint32_t sectors() const { return sectors_; }

    void reset() {
        std::memset(r_, 0, sizeof r_);
        r_[2] = 1; r_[3] = 1;                          // ATA signature: count 1, sector 1, cyl 0
        status_ = present() ? 0x50 : 0x00;             // DRDY | DSC
        error_ = 0x01; pos_ = len_ = 0; writing_ = false;
    }

    uint8_t read(uint8_t reg) {
        reg &= 7;
        if (!selected()) return reg == 7 ? 0x00 : 0xFF;
        switch (reg) {
        case 0: {
            if (!(status_ & 0x08) || writing_) return 0xFF;
            const uint8_t v = buf_[pos_++];
            if (pos_ >= len_) nextReadSector();
            return v;
        }
        case 1: return error_;
        case 7: return status_;
        default: return r_[reg];
        }
    }

    void write(uint8_t reg, uint8_t v) {
        reg &= 7;
        if (reg == 0) {
            if (!selected() || !writing_ || !(status_ & 0x08)) return;
            buf_[pos_++] = v;
            if (pos_ >= 512) finishWriteSector();
            return;
        }
        if (reg == 7) { if (selected()) command(v); return; }
        r_[reg] = v;
    }

private:
    bool present() const { return f_ != nullptr; }
    bool selected() const { return present() && !(r_[6] & 0x10); }   // DEV bit: master only
    uint32_t lba() const { return uint32_t(r_[3]) | uint32_t(r_[4]) << 8 | uint32_t(r_[5]) << 16 | uint32_t(r_[6] & 0x0F) << 24; }
    void setLba(uint32_t l) { r_[3] = uint8_t(l); r_[4] = uint8_t(l >> 8); r_[5] = uint8_t(l >> 16);
                              r_[6] = uint8_t((r_[6] & 0xF0) | ((l >> 24) & 0x0F)); }
    void ok()    { status_ = 0x50; error_ = 0; }
    void abort() { status_ = 0x51; error_ = 0x04; }  // DRDY DSC ERR, ABRT

    void command(uint8_t c) {
        if (log) { std::fprintf(log, "IDE cmd %02X lba=%u count=%u\n", c, lba(), r_[2]); std::fflush(log); }
        writing_ = false;
        switch (c) {
        case 0xEC: identify(); break;
        case 0x20: case 0x21:
            remaining_ = r_[2] ? r_[2] : 256; cur_ = lba(); loadSector(); break;
        case 0x30: case 0x31:
            remaining_ = r_[2] ? r_[2] : 256; cur_ = lba();
            if (cur_ + remaining_ > sectors_) { abort(); error_ = 0x10; break; }   // IDNF
            writing_ = true; pos_ = 0; len_ = 512; status_ = 0x58; error_ = 0; break;
        case 0xEF:
            if (r_[1] == 0x01 || r_[1] == 0x81 || r_[1] == 0x02 || r_[1] == 0x82 ||
                r_[1] == 0x03 || r_[1] == 0x55 || r_[1] == 0xAA) ok();
            else abort();
            break;
        case 0x90: error_ = 0x01; status_ = 0x50; break;           // diagnostics passed
        case 0x91: case 0xC6: case 0x00: ok(); break;
        default:
            if ((c & 0xF0) == 0x10 || (c >= 0xE0 && c <= 0xE7)) ok();
            else abort();
            break;
        }
    }

    void identify() {
        std::memset(buf_, 0, 512);
        auto w = [&](int i, uint16_t v) { buf_[2 * i] = uint8_t(v); buf_[2 * i + 1] = uint8_t(v >> 8); };
        auto str = [&](int i, int words, const char* s) {               // ATA strings: byte-swapped
            char t[64]; std::memset(t, ' ', sizeof t);
            std::memcpy(t, s, std::min<size_t>(std::strlen(s), size_t(words * 2)));
            for (int k = 0; k < words; ++k) { buf_[2 * (i + k)] = uint8_t(t[2 * k + 1]); buf_[2 * (i + k) + 1] = uint8_t(t[2 * k]); }
        };
        const uint32_t cyl = std::min<uint32_t>(sectors_ / (16 * 63), 16383);
        w(0, 0x848A);                       // CompactFlash signature
        w(1, uint16_t(cyl)); w(3, 16); w(6, 63);
        str(10, 10, "BAFFA2EMU0001");
        str(23, 4, "1.0");
        str(27, 20, "Baffa-2 emulated CF card");
        w(47, 0x8001); w(49, 0x0200);       // LBA supported
        w(53, 0x0001); w(54, uint16_t(cyl)); w(55, 16); w(56, 63);
        w(57, uint16_t(sectors_)); w(58, uint16_t(sectors_ >> 16));
        w(60, uint16_t(sectors_)); w(61, uint16_t(sectors_ >> 16));
        pos_ = 0; len_ = 512; remaining_ = 0; status_ = 0x58; error_ = 0;
    }

    void loadSector() {
        if (cur_ >= sectors_) { abort(); error_ = 0x10; return; }
        CF_FSEEK(f_, int64_t(cur_) * 512, SEEK_SET);
        if (std::fread(buf_, 1, 512, f_) != 512) { abort(); error_ = 0x40; return; }   // UNC
        pos_ = 0; len_ = 512; status_ = 0x58; error_ = 0;
    }
    void nextReadSector() {
        if (remaining_ > 1) { --remaining_; ++cur_; setLba(cur_); loadSector(); }
        else { remaining_ = 0; status_ = 0x50; }
    }
    void finishWriteSector() {
        CF_FSEEK(f_, int64_t(cur_) * 512, SEEK_SET);
        std::fwrite(buf_, 1, 512, f_); std::fflush(f_);
        if (--remaining_ > 0) { ++cur_; setLba(cur_); pos_ = 0; status_ = 0x58; }
        else { writing_ = false; status_ = 0x50; }
    }

    std::FILE* f_ = nullptr;
    uint32_t sectors_ = 0, cur_ = 0, remaining_ = 0;
    uint8_t r_[8]{}, status_ = 0, error_ = 0;
    uint8_t buf_[512]{};
    size_t pos_ = 0, len_ = 0;
    bool writing_ = false;
};
