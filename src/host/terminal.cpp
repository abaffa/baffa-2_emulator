#include "terminal.h"
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------- common
bool AnsiTerminal::rxToCpu(uint8_t& b) {
    if (in_.empty()) return false;
    b = in_.front(); in_.pop_front(); return true;
}

void AnsiTerminal::txFromCpu(uint8_t b) {
    outBuf_[outLen_++] = char(b);
    if (outLen_ == sizeof outBuf_) flush();
}

void AnsiTerminal::key(uint8_t c) {
    if (escPending_) {
        escPending_ = false;
        if (c == 'q' || c == 'Q') { quitRequested = true; return; }
        if (c == 'r' || c == 'R') { resetRequested = true; return; }
        if (c != 0x1D) return;                    // Ctrl-] Ctrl-] sends a literal 0x1D
    } else if (c == 0x1D) { escPending_ = true; return; }
    if (mapLfToCr && c == '\n') c = '\r';
    if (mapDelToBs && c == 0x7F) c = 0x08;
    in_.push_back(c);
}

#ifdef _WIN32
// ================================================================ Windows
#ifndef NOMINMAX
#define NOMINMAX                  // keep windows.h from defining min()/max() macros
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#ifndef DISABLE_NEWLINE_AUTO_RETURN
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_INPUT
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#endif

AnsiTerminal::AnsiTerminal() {
    hin_ = GetStdHandle(STD_INPUT_HANDLE);
    hout_ = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD m = 0;
    if (GetConsoleMode(hin_, &m)) {
        console_ = true; inMode_ = m;
        // raw keys: no line editing, no echo, Ctrl-C goes to the guest; VT sequences for arrows
        m &= ~DWORD(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT |
                    ENABLE_MOUSE_INPUT | ENABLE_WINDOW_INPUT | ENABLE_QUICK_EDIT_MODE);
        m |= ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_EXTENDED_FLAGS;
        SetConsoleMode(hin_, m);
    }
    if (GetConsoleMode(hout_, &m)) {
        haveOut_ = true; outMode_ = m;
        SetConsoleMode(hout_, m | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                              DISABLE_NEWLINE_AUTO_RETURN);
        outCP_ = GetConsoleOutputCP();
        SetConsoleOutputCP(437);                  // PicoTerm uses the IBM PC (CP437) font
    }
}

AnsiTerminal::~AnsiTerminal() {
    flush();
    const char reset[] = "\x1b[0m\r\n";
    DWORD w; WriteFile(hout_, reset, DWORD(sizeof reset - 1), &w, nullptr);
    if (console_) SetConsoleMode(hin_, inMode_);
    if (haveOut_) { SetConsoleMode(hout_, outMode_); SetConsoleOutputCP(outCP_); }
}

void AnsiTerminal::flush() {
    if (!outLen_) return;
    DWORD w; WriteFile(hout_, outBuf_, DWORD(outLen_), &w, nullptr);
    outLen_ = 0;
}

void AnsiTerminal::poll(uint64_t) {
    flush();
    if (console_) {
        DWORD n = 0;
        while (GetNumberOfConsoleInputEvents(hin_, &n) && n > 0) {
            INPUT_RECORD rec[64]; DWORD got = 0;
            if (!ReadConsoleInputW(hin_, rec, n < 64 ? n : 64, &got)) break;
            for (DWORD i = 0; i < got; ++i) {
                if (rec[i].EventType != KEY_EVENT) continue;
                const KEY_EVENT_RECORD& k = rec[i].Event.KeyEvent;
                if (!k.bKeyDown || k.uChar.UnicodeChar == 0) continue;
                WCHAR wc = k.uChar.UnicodeChar;
                char c = '?';                     // map to CP437 for the guest
                WideCharToMultiByte(437, 0, &wc, 1, &c, 1, nullptr, nullptr);
                for (WORD r = 0; r < (k.wRepeatCount ? k.wRepeatCount : 1); ++r) key(uint8_t(c));
            }
        }
        return;
    }
    // redirected stdin (pipe or file)
    DWORD avail = 0;
    const DWORD type = GetFileType(hin_);
    if (type == FILE_TYPE_PIPE) { if (!PeekNamedPipe(hin_, nullptr, 0, nullptr, &avail, nullptr) || !avail) return; }
    else if (type != FILE_TYPE_DISK) return;
    char buf[256]; DWORD got = 0;
    if (ReadFile(hin_, buf, avail && avail < sizeof buf ? avail : DWORD(sizeof buf), &got, nullptr))
        for (DWORD i = 0; i < got; ++i) key(uint8_t(buf[i]));
}

// ---------------------------------------------------------------- HostSerial (COMx)
HostSerial::HostSerial(const char* dev, int baud) {
    std::string name = dev;
    if (name.rfind("\\\\.\\", 0) != 0) name = "\\\\.\\" + name;      // COM10+ need this prefix
    HANDLE h = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DCB dcb{}; dcb.DCBlength = sizeof dcb;
    GetCommState(h, &dcb);
    dcb.BaudRate = DWORD(baud); dcb.ByteSize = 8; dcb.Parity = NOPARITY; dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE; dcb.fParity = FALSE; dcb.fOutxCtsFlow = FALSE; dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE; dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutX = FALSE; dcb.fInX = FALSE;
    SetCommState(h, &dcb);
    COMMTIMEOUTS t{};
    t.ReadIntervalTimeout = MAXDWORD;          // ReadFile returns immediately with what is there
    t.WriteTotalTimeoutConstant = 50;
    SetCommTimeouts(h, &t);
    h_ = h;
}
HostSerial::~HostSerial() { if (h_) CloseHandle(HANDLE(h_)); }
bool HostSerial::ok() const { return h_ != nullptr; }
void HostSerial::txFromCpu(uint8_t b) { if (h_) { DWORD w; WriteFile(HANDLE(h_), &b, 1, &w, nullptr); } }
bool HostSerial::rxToCpu(uint8_t& b) {
    if (in_.empty()) return false;
    b = in_.front(); in_.pop_front(); return true;
}
void HostSerial::poll(uint64_t) {
    if (!h_) return;
    uint8_t buf[256]; DWORD got = 0;
    if (ReadFile(HANDLE(h_), buf, sizeof buf, &got, nullptr))
        for (DWORD i = 0; i < got; ++i) in_.push_back(buf[i]);
}

#else
// ================================================================ POSIX
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>

static_assert(sizeof(termios) <= 256, "termios storage too small");

AnsiTerminal::AnsiTerminal() {
    termios& saved = *reinterpret_cast<termios*>(saved_);
    if (isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &saved) == 0) {
        termios t = saved;
        cfmakeraw(&t);                 // OPOST stays off: the guest already sends CR/LF
        tcsetattr(STDIN_FILENO, TCSANOW, &t);
        raw_ = true;
    }
    fcntl(STDIN_FILENO, F_SETFL, fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
}

AnsiTerminal::~AnsiTerminal() {
    flush();
    if (raw_) tcsetattr(STDIN_FILENO, TCSANOW, reinterpret_cast<termios*>(saved_));
    std::fputs("\x1b[0m\r\n", stdout);
}

void AnsiTerminal::flush() {
    if (outLen_) { (void)!write(STDOUT_FILENO, outBuf_, outLen_); outLen_ = 0; }
}

void AnsiTerminal::poll(uint64_t) {
    flush();
    uint8_t buf[256];
    const ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
    for (ssize_t i = 0; i < n; ++i) key(buf[i]);
}

// ---------------------------------------------------------------- HostSerial (/dev/tty*)
HostSerial::HostSerial(const char* dev, int baud) {
    fd_ = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd_ < 0) return;
    termios t{}; tcgetattr(fd_, &t); cfmakeraw(&t);
    speed_t s = B115200;
    switch (baud) { case 9600: s = B9600; break; case 19200: s = B19200; break;
                    case 38400: s = B38400; break; case 57600: s = B57600; break; default: break; }
    cfsetispeed(&t, s); cfsetospeed(&t, s);
    t.c_cflag |= CLOCAL | CREAD;
    tcsetattr(fd_, TCSANOW, &t);
}
HostSerial::~HostSerial() { if (fd_ >= 0) close(fd_); }
bool HostSerial::ok() const { return fd_ >= 0; }
void HostSerial::txFromCpu(uint8_t b) { if (fd_ >= 0) (void)!write(fd_, &b, 1); }
bool HostSerial::rxToCpu(uint8_t& b) {
    if (in_.empty()) return false;
    b = in_.front(); in_.pop_front(); return true;
}
void HostSerial::poll(uint64_t) {
    if (fd_ < 0) return;
    uint8_t buf[256];
    const ssize_t n = read(fd_, buf, sizeof buf);
    for (ssize_t i = 0; i < n; ++i) in_.push_back(buf[i]);
}
#endif
