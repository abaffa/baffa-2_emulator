// terminal.h - Host ANSI terminal on PORT_A (ASCI0), standing in for the PicoTerm VGA terminal.
// POSIX: stdin in raw mode (termios). Windows: console in VT mode (Windows Terminal, conhost 10+).
// Guest output goes to stdout unchanged (RomWBW / CP/M emit VT100/ANSI sequences).
// Ctrl-] (0x1D) is the emulator escape key: Ctrl-] q = quit, Ctrl-] r = reset.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include "../core/serial.h"

class AnsiTerminal : public ISerialEndpoint {
public:
    AnsiTerminal();
    ~AnsiTerminal() override;

    void txFromCpu(uint8_t b) override;
    bool rxToCpu(uint8_t& b) override;
    void poll(uint64_t nowMs) override;
    void inject(uint8_t c) { in_.push_back(c); }   // keys from another source (TMS window)

    bool quitRequested = false, resetRequested = false;
    bool mapLfToCr = true;     // Enter sends CR like a real serial terminal
    bool mapDelToBs = false;   // some CP/M programs prefer ^H

private:
    void flush();
    void key(uint8_t c);
    bool escPending_ = false;
    std::deque<uint8_t> in_;
    char outBuf_[4096]; size_t outLen_ = 0;
#ifdef _WIN32
    void* hin_ = nullptr; void* hout_ = nullptr;
    unsigned long inMode_ = 0, outMode_ = 0;
    unsigned int outCP_ = 0;
    bool console_ = false, haveOut_ = false;
#else
    alignas(16) unsigned char saved_[256];   // struct termios storage (opaque here)
    bool raw_ = false;
#endif
};

// Optional: wire an ASCI channel to a real host serial device, e.g. a physical ESP32
// running the WiFi modem firmware. POSIX: /dev/ttyUSB0. Windows: COM3.
class HostSerial : public ISerialEndpoint {
public:
    HostSerial(const char* dev, int baud);
    ~HostSerial() override;
    bool ok() const;
    void txFromCpu(uint8_t b) override;
    bool rxToCpu(uint8_t& b) override;
    void poll(uint64_t) override;
private:
#ifdef _WIN32
    void* h_ = nullptr;
#else
    int fd_ = -1;
#endif
    std::deque<uint8_t> in_;
};
