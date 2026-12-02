// flash_sst39.h - SST39SF040 512 KB flash (IC1) with JEDEC command state machine.
// WE is wired to /WR only when JP16 = "ROM Write Enabled"; RomWBW FLASH.COM uses this.
#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <fstream>
#include <algorithm>

class FlashSST39 {
public:
    static constexpr uint32_t SIZE = 512 * 1024;
    FlashSST39() : mem_(SIZE, 0xFF) {}

    bool load(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) return false;
        f.read(reinterpret_cast<char*>(mem_.data()), SIZE);
        return true;
    }
    bool save(const std::string& path) const {
        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(mem_.data()), SIZE);
        return bool(f);
    }

    bool writeEnabled = false;   // JP16
    bool dirty = false;

    uint8_t read(uint32_t a) const {
        a &= SIZE - 1;
        if (idMode_) return (a & 1) ? 0xB7 : 0xBF;      // device / manufacturer ID
        return mem_[a];
    }

    void write(uint32_t a, uint8_t v) {
        if (!writeEnabled) return;
        a &= SIZE - 1;
        const uint16_t ca = a & 0x7FFF;                 // command addresses use A14..A0
        switch (st_) {
        case 0: if (v == 0xF0) { idMode_ = false; } else if (ca == 0x5555 && v == 0xAA) st_ = 1; break;
        case 1: st_ = (ca == 0x2AAA && v == 0x55) ? 2 : 0; break;
        case 2:
            if (ca != 0x5555) { st_ = 0; break; }
            if (v == 0xA0) st_ = 3;                     // byte program
            else if (v == 0x80) st_ = 4;                // erase setup
            else if (v == 0x90) { idMode_ = true; st_ = 0; }
            else if (v == 0xF0) { idMode_ = false; st_ = 0; }
            else st_ = 0;
            break;
        case 3: mem_[a] &= v; dirty = true; st_ = 0; break;   // program can only clear bits
        case 4: st_ = (ca == 0x5555 && v == 0xAA) ? 5 : 0; break;
        case 5: st_ = (ca == 0x2AAA && v == 0x55) ? 6 : 0; break;
        case 6:
            if (v == 0x30) { std::fill_n(mem_.begin() + (a & ~0xFFFu), 0x1000, 0xFF); dirty = true; }
            else if (v == 0x10 && ca == 0x5555) { std::fill(mem_.begin(), mem_.end(), 0xFF); dirty = true; }
            st_ = 0; break;
        }
    }

private:
    std::vector<uint8_t> mem_;
    int st_ = 0;
    bool idMode_ = false;
};
