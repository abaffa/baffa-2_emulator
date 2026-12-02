// sdcard.h - SD card (SDHC, block addressed) in SPI mode, backed by a raw image file.
// Wired to the Z180 CSIO: CKS->SCK, TXS->MOSI, RXS->MISO; /CS from latch IC6B (port 0Ch bit 2).
// /CS is low after reset ("SD card enabled at reset").
#pragma once
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>
#include "../core/z180_cpu.h"

#ifdef _WIN32                     // 64-bit offsets: images larger than 2 GB
  #define SD_FSEEK _fseeki64
  #define SD_FTELL _ftelli64
#else
  #define SD_FSEEK fseeko
  #define SD_FTELL ftello
#endif

class SDCard : public ISpiDevice {
public:
    ~SDCard() override { if (f_) std::fclose(f_); }

    bool open(const std::string& path) {
        f_ = std::fopen(path.c_str(), "r+b");
        if (!f_) return false;
        SD_FSEEK(f_, 0, SEEK_END);
        blocks_ = uint32_t(SD_FTELL(f_) / 512);
        return true;
    }
    void setCS(bool low) {
        if (low && !cs_) { cmdLen_ = 0; }
        if (!low && cs_) { resp_.clear(); cmdLen_ = 0; }   // deselect: card stops driving MISO
        if (log && low != cs_) std::fprintf(log, "CS %s\n", low ? "select" : "deselect");
        cs_ = low;
    }
    uint32_t blocks() const { return blocks_; }
    std::FILE* log = nullptr;              // --sd-log: command trace
    bool selected() const { return cs_; }

    uint8_t spiTransfer(uint8_t mosi) override {
        if (!cs_ || !f_) return 0xFF;                   // no image = empty socket (MISO pull-up)
        uint8_t out = 0xFF;
        if (!resp_.empty()) { out = resp_.front(); resp_.pop_front(); }

        if (writing_) { handleWriteByte(mosi); return out; }

        if (cmdLen_ == 0 && (mosi & 0xC0) != 0x40) return out;  // wait for start bits 01
        cmd_[cmdLen_++] = mosi;
        if (cmdLen_ == 6) { cmdLen_ = 0; execute(); }
        return out;
    }

private:
    void r1(uint8_t v) { resp_.push_back(0xFF); resp_.push_back(v); }

    void execute() {
        const uint8_t idx = cmd_[0] & 0x3F;
        const uint32_t arg = uint32_t(cmd_[1]) << 24 | cmd_[2] << 16 | cmd_[3] << 8 | cmd_[4];
        const bool app = appCmd_; appCmd_ = false;
        const uint8_t st = idle_ ? 0x01 : 0x00;
        resp_.clear();
        struct Trace {                         // logs "CMDn arg -> R1 (+data bytes)" on scope exit
            SDCard& c; uint8_t idx; uint32_t arg; bool app;
            ~Trace() {
                if (!c.log) return;
                std::fprintf(c.log, "%sCMD%-2u arg=%08X ->", app ? "A" : " ", idx, arg);
                for (size_t i = 0; i < c.resp_.size() && i < 8; ++i) std::fprintf(c.log, " %02X", c.resp_[i]);
                if (c.resp_.size() > 8) std::fprintf(c.log, " ... (%zu bytes)", c.resp_.size());
                std::fprintf(c.log, "\n"); std::fflush(c.log);
            }
        } trace{*this, idx, arg, app};

        if (app && idx == 41) { idle_ = false; r1(0x00); return; }   // ACMD41: ready
        if (app && idx == 51) { r1(st); sendBlock(scr(), 8); return; } // ACMD51: SCR (RomWBW reads it)
        if (app && idx == 13) { r1(st); resp_.push_back(0x00);          // ACMD13: SD status (R2 + 64 bytes)
                                sendBlock(std::vector<uint8_t>(64, 0), 64); return; }
        switch (idx) {
        case 0:  idle_ = true; r1(0x01); break;                       // GO_IDLE
        case 1:  idle_ = false; r1(0x00); break;                      // SEND_OP_COND (MMC path)
        case 8:  r1(st); for (uint8_t b : {uint8_t(0), uint8_t(0), uint8_t(1), uint8_t(arg & 0xFF)}) resp_.push_back(b); break;
        case 55: appCmd_ = true; r1(st); break;
        case 58: r1(st); for (uint8_t b : {0xC0, 0xFF, 0x80, 0x00}) resp_.push_back(b); break; // OCR: CCS=1
        case 16: r1(st); break;                                       // SET_BLOCKLEN
        case 59: r1(st); break;                                       // CRC_ON_OFF
        case 9:  r1(st); sendBlock(csd(), 16); break;                 // SEND_CSD
        case 10: r1(st); sendBlock(std::vector<uint8_t>(16, 0x42), 16); break; // SEND_CID
        case 13: r1(st); resp_.push_back(0x00); break;                // SEND_STATUS (R2)
        case 17: {                                                    // READ_SINGLE_BLOCK
            if (arg >= blocks_) { r1(0x40); break; }
            std::vector<uint8_t> buf(512);
            SD_FSEEK(f_, int64_t(arg) * 512, SEEK_SET);
            if (std::fread(buf.data(), 1, 512, f_) != 512) { r1(0x08); break; }
            r1(0x00); sendBlock(buf, 512); break;
        }
        case 24:                                                      // WRITE_BLOCK
            if (arg >= blocks_) { r1(0x40); break; }
            r1(0x00); writing_ = true; wrAddr_ = arg; wrPos_ = -1; break;
        default: r1(0x04); break;                                     // illegal command
        }
    }

    void sendBlock(const std::vector<uint8_t>& d, size_t n) {
        resp_.push_back(0xFF); resp_.push_back(0xFE);                 // data token
        for (size_t i = 0; i < n; ++i) resp_.push_back(d[i]);
        resp_.push_back(0xFF); resp_.push_back(0xFF);                 // CRC (ignored)
    }

    void handleWriteByte(uint8_t b) {
        if (wrPos_ < 0) { if (b == 0xFE) { wrPos_ = 0; wrBuf_.assign(514, 0); } return; }
        wrBuf_[wrPos_++] = b;
        if (wrPos_ == 514) {                                          // 512 data + 2 CRC
            SD_FSEEK(f_, int64_t(wrAddr_) * 512, SEEK_SET);
            std::fwrite(wrBuf_.data(), 1, 512, f_); std::fflush(f_);
            if (log) { std::fprintf(log, "  write block %u done\n", wrAddr_); std::fflush(log); }
            writing_ = false;
            resp_.push_back(0x05);                                    // data accepted
            resp_.push_back(0x00);                                    // one busy byte
        }
    }

    static std::vector<uint8_t> scr() {                              // SD 3.0, SDHC security, 1/4-bit
        return {0x02, 0x35, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00};
    }

    std::vector<uint8_t> csd() const {                               // CSD v2.0
        std::vector<uint8_t> c(16, 0);
        const uint32_t csize = blocks_ / 1024 - 1;                    // (C_SIZE+1)*512K
        c[0] = 0x40; c[1] = 0x0E; c[2] = 0x00; c[3] = 0x32; c[4] = 0x5B; c[5] = 0x59;
        c[7] = (csize >> 16) & 0x3F; c[8] = (csize >> 8) & 0xFF; c[9] = csize & 0xFF;
        c[10] = 0x7F; c[11] = 0x80; c[12] = 0x0A; c[13] = 0x40; c[15] = 0x01;
        return c;
    }

    std::FILE* f_ = nullptr;
    uint32_t blocks_ = 0;
    bool cs_ = true, idle_ = true, appCmd_ = false, writing_ = false;
    uint8_t cmd_[6]{}; int cmdLen_ = 0;
    std::deque<uint8_t> resp_;
    uint32_t wrAddr_ = 0; int wrPos_ = -1; std::vector<uint8_t> wrBuf_;
};
