// main.cpp - Baffa 2+ (Baffa CPM SBC2 Rev.0) emulator front end.
//
//   PORT_A / ASCI0  -> this terminal (ANSI)          [PicoTerm replacement]
//   PORT_B / ASCI1  -> ESP modem emulation (TCP)     [or --modem-tty for a real ESP32]
//   PSG YM2149      -> SDL2 audio (or --wav capture)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include "board.h"
#include "board_z80.h"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX                  // keep windows.h from defining min()/max() macros
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>              // timeBeginPeriod: 1 ms sleeps for the throttle loop
#ifdef _MSC_VER
#pragma comment(lib, "winmm.lib")
#endif
#endif
#include "dev/esp_modem.h"
#include "host/audio.h"
#include "host/terminal.h"
#include "host/video.h"
#include "host/vt100.h"

using Clock = std::chrono::steady_clock;
static uint64_t nowMs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

static void usage() {
    std::puts(
        "baffa2emu --rom rom.bin [options]\n"
        "  --rom FILE          512 KB ROM image (RomWBW), SST39SF040\n"
        "  --z80               Baffa-2 with Z80 (RC2014 bus, 512K ROM/RAM, SIO/2, CF) instead of\n"
        "                      the Baffa 2+ (Z180). Also: build target baffa2z80 (--z180 to go back)\n"
        "  --z80-clock HZ      Z80 clock (default 7372800)\n"
        "  --tms-int nmi|int   Z80: VDP interrupt on /NMI (ColecoVision, default) or /INT\n"
        "  --sd FILE           disk image: SD card (Z180) or CompactFlash (Z80), RomWBW hd1k\n"
        "  --cf FILE           same as --sd\n"
        "  --sd-log FILE       trace every SD/IDE command to FILE\n"
        "  --rom-write         ROM write enabled (JP16 on the 2+); changes saved back to --rom\n"
        "  --modem-listen N    ESP modem accepts incoming TCP on port N (RING / ATA)\n"
        "  --modem-tty DEV     real ESP32 on a host serial port (/dev/ttyUSB0, COM3)\n"
        "  --wav FILE          record the audio (PSG + SN76489) to a WAV file instead of playing it\n"
        "  --psg-base HEX      Z180: YM2149 base set by JP18 (default 60)\n"
        "  --swap-ports        terminal on serial 1, modem on serial 0 (Z180: JP4/JP8; Z80: SIO B/A)\n"
        "  --no-throttle       run as fast as possible\n"
        "  --trace FILE        log every executed PC (logical, physical) to FILE\n"
        "  --vt100             console on VT100 Term (RP2040 VGA terminal: ANSI, 256 colours,\n"
        "                      graphics extension) in an SDL2 window instead of this terminal.\n"
        "                      With --tms the TMS9918 uses the same window (F11 switches)\n"
        "  --tms               add a TMS9918 card (B0h-BFh, mirror A0h-AFh, /INT0) in an SDL2 window\n"
        "  --tms-port HEX      TMS9918 at a single port pair instead (e.g. 98 = 98h/99h)\n"
        "  --scale N           TMS window scale (default 3)\n"
        "  --tms-test          show a TMS9918 test pattern (no CPU)\n"
        "  --no-sn             remove the SN76489 sound card\n"
        "  --sn-ports A,B[/M]  SN #1/#2 ports and decode mask (default FF,FB/E4; e.g. 00,01)\n"
        "  --sn-test           play notes on SN #1 (left) and SN #2 (right) (no CPU)\n"
        "  --no-gameport       remove the BaffaVision Gameport (80h/C0h/E0h-FFh)\n"
        "  --modem-test        talk to the modem emulator directly (no CPU)\n"
        "  --psg-test          play a short scale on the PSG (no CPU)\n"
        "Keys: Ctrl-] q quit, Ctrl-] r reset");
}

int main(int argc, char** argv) {
#ifdef _WIN32
    timeBeginPeriod(1);
    struct TimerGuard { ~TimerGuard() { timeEndPeriod(1); } } timerGuard;
#endif
    BoardConfig cfg;
    std::string romPath, sdPath, modemTty, wavPath, sdLogPath;
    int listenPort = 0;
    bool throttle = true, swap = false, modemTest = false, psgTest = false;
#ifdef BAFFA_DEFAULT_Z80
    bool useZ80 = true;
#else
    bool useZ80 = false;
#endif
    std::string tracePath;
    int scale = 3;
    bool tmsTest = false, snTest = false, useVt100 = false;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { if (i + 1 >= argc) { usage(); std::exit(1); } return argv[++i]; };
        if (a == "--rom") romPath = next();
        else if (a == "--sd" || a == "--cf") sdPath = next();
        else if (a == "--z80") useZ80 = true;
        else if (a == "--z180") useZ80 = false;
        else if (a == "--z80-clock") cfg.z80ClockHz = std::atof(next());
        else if (a == "--tms-int") cfg.tmsNmi = std::string(next()) != "int";
        else if (a == "--sd-log") sdLogPath = next();
        else if (a == "--rom-write") cfg.romWriteEnable = true;
        else if (a == "--modem-listen") listenPort = std::atoi(next());
        else if (a == "--modem-tty") modemTty = next();
        else if (a == "--wav") wavPath = next();
        else if (a == "--psg-base") cfg.psgBase = uint8_t(std::strtoul(next(), nullptr, 16));
        else if (a == "--swap-ports") swap = true;
        else if (a == "--no-throttle") throttle = false;
        else if (a == "--trace") tracePath = next();
        else if (a == "--tms") cfg.tmsEnabled = true;
        else if (a == "--vt100") useVt100 = true;
        else if (a == "--tms-port") { cfg.tmsEnabled = true; cfg.tmsBase = uint8_t(std::strtoul(next(), nullptr, 16) & 0xFE); cfg.tmsMask = 0xFE; }
        else if (a == "--scale") scale = std::max(1, std::atoi(next()));
        else if (a == "--tms-test") { tmsTest = true; cfg.tmsEnabled = true; }
        else if (a == "--no-sn") cfg.snEnabled = false;
        else if (a == "--sn-ports") {
            unsigned pa = 0, pb = 0, m = 0;
            const int got = std::sscanf(next(), "%x,%x/%x", &pa, &pb, &m);
            if (got < 2) { usage(); return 1; }
            cfg.snPort[0] = uint8_t(pa); cfg.snPort[1] = uint8_t(pb);
            cfg.snMask = got == 3 ? uint8_t(m) : 0xFF;           // without /mask: full decode
        }
        else if (a == "--no-gameport") cfg.gameportEnabled = false;
        else if (a == "--sn-test") snTest = true;
        else if (a == "--modem-test") modemTest = true;
        else if (a == "--psg-test") psgTest = true;
        else { usage(); return a == "-h" || a == "--help" ? 0 : 1; }
    }

    std::unique_ptr<Machine> machine;
    if (useZ80) machine = std::make_unique<BoardZ80>(cfg);
    else        machine = std::make_unique<Board>(cfg);
    Machine& board = *machine;
    SoundMixer mixer;
    mixer.add(&board.psg);
    if (cfg.snEnabled) { mixer.add(&board.sn[0], -1.0f); mixer.add(&board.sn[1], +1.0f); }  // L / R
    AudioOut audio(mixer);
    if (!wavPath.empty()) {                          // --wav: record instead of playing
        if (!audio.openWav(wavPath)) std::fprintf(stderr, "cannot open %s\n", wavPath.c_str());
    } else if (!audio.openDevice()) {
        std::fprintf(stderr, "warning: no audio output (build with SDL2, or use --wav FILE)\n");
    } else if (psgTest) {
        std::fprintf(stderr, "audio: %s\n", audio.backend());
    }

    // ---- serial endpoints
    std::unique_ptr<ISerialEndpoint> modem;
    if (!modemTty.empty()) {
        auto hs = std::make_unique<HostSerial>(modemTty.c_str(), 115200);
        if (!hs->ok()) { std::fprintf(stderr, "cannot open %s\n", modemTty.c_str()); return 1; }
        modem = std::move(hs);
    } else modem = std::make_unique<EspModem>(listenPort);

    // ---- standalone tests (useful while the CPU core is being written)
    if (psgTest) {
        const int notes[] = {262, 294, 330, 349, 392, 440, 494, 523};
        board.psg.latchAddress(7); board.psg.writeData(0x3E);   // tone A only
        board.psg.latchAddress(8); board.psg.writeData(0x0F);
        for (int f : notes) {
            const int tp = int(1789772.5 / (16.0 * f));
            board.psg.latchAddress(0); board.psg.writeData(uint8_t(tp));
            board.psg.latchAddress(1); board.psg.writeData(uint8_t(tp >> 8));
            for (int k = 0; k < 30; ++k) { audio.pump(0.01); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        }
        board.psg.latchAddress(8); board.psg.writeData(0);
        return 0;
    }

    // ---- TMS9918 window
    VideoOut video;
    video.gameMode = cfg.gameportEnabled;              // game keys go to the gameport by default
    const std::string machineTitle = useZ80 ? "Baffa-2 Z80" : "Baffa 2+";
    std::unique_ptr<Vt100Terminal> vt;                 // --vt100: console in the window
    if (useVt100 && !tmsTest) {
        if (!video.open(machineTitle + " - VT100 Term", Vt100Terminal::WIDTH, Vt100Terminal::HEIGHT, 1)) {
            std::fprintf(stderr, "--vt100 needs an SDL2 window: %s\n", video.lastError.c_str());
            return 1;
        }
        vt = std::make_unique<Vt100Terminal>();
        video.viewKey = cfg.tmsEnabled;                 // F11: VT100 <-> TMS9918
    } else if (cfg.tmsEnabled && !video.open(machineTitle + " - TMS9918", TMS9918::WIDTH, TMS9918::HEIGHT, scale)) {
        std::fprintf(stderr, "warning: TMS9918 window unavailable: %s\n", video.lastError.c_str());
    }
    if (tmsTest) {                                       // colour bars + a bouncing sprite
        TMS9918& t = board.tms;
        auto reg = [&](int r, uint8_t v) { t.writeControl(v); t.writeControl(uint8_t(0x80 | r)); };
        auto at = [&](uint16_t a) { t.writeControl(uint8_t(a)); t.writeControl(uint8_t(0x40 | (a >> 8))); };
        reg(0, 0x00); reg(1, 0xE2); reg(2, 0x06); reg(3, 0x80); reg(4, 0x00); reg(5, 0x36); reg(6, 0x07); reg(7, 0x04);
        at(0x0000); for (int i = 0; i < 2048; ++i) t.writeData((i & 7) < 4 ? 0xFF : 0xAA);   // patterns
        at(0x2000); for (int i = 0; i < 32; ++i) t.writeData(uint8_t(((i & 15) << 4) | 1)); // colours
        at(0x1800); for (int i = 0; i < 768; ++i) t.writeData(uint8_t(((i % 32) / 2) * 8));  // names
        at(0x3800); for (int i = 0; i < 32; ++i) t.writeData(0xFF);                          // sprite 0
        int x = 20, y = 40, dx = 2, dy = 1;
        while (!video.closeRequested && video.isOpen()) {
            at(0x1B00); t.writeData(uint8_t(y)); t.writeData(uint8_t(x)); t.writeData(0); t.writeData(15);
            t.writeData(0xD0);
            x += dx; y += dy; if (x < 1 || x > 238) dx = -dx; if (y < 1 || y > 174) dy = -dy;
            t.vblank(); video.present(t.frame());
            video.poll([](uint8_t) {});
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        return 0;
    }

    if (snTest) {                                        // one note per chip, via the board ports
        auto tone = [&](uint16_t port, double hz) {
            const int n = int(cfg.snClockHz / (32.0 * hz));
            board.ioWrite(port, uint8_t(0x80 | (n & 0x0F)));   // ch0 tone, low bits
            board.ioWrite(port, uint8_t((n >> 4) & 0x3F));     //          high bits
            board.ioWrite(port, 0x90);                          // ch0 volume 0 dB
        };
        auto wait = [&](int ms) { for (int t = 0; t < ms / 10; ++t) { audio.pump(0.01); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } };
        const uint16_t ports[2] = {cfg.snPort[0], cfg.snPort[1]};
        tone(ports[0], 261.63); wait(600);                      // C on SN #1 (left)
        tone(ports[1], 392.00); wait(600);                      // G on SN #2 (right)
        wait(600);                                              // both
        for (uint16_t p : ports) board.ioWrite(p, 0x9F);        // silence
        board.ioWrite(ports[0], 0xE4); board.ioWrite(ports[0], 0xF2);   // white noise, left
        wait(400);
        board.ioWrite(ports[0], 0xFF);
        return 0;
    }

    AnsiTerminal term;
    if (modemTest) {
        std::fputs("Modem test: type AT commands (ATDT host:port). Ctrl-] q quits.\r\n", stdout);
        while (!term.quitRequested) {
            const uint64_t t = nowMs();
            term.poll(t); modem->poll(t);
            uint8_t b;
            while (term.rxToCpu(b)) modem->txFromCpu(b);
            while (modem->rxToCpu(b)) term.txFromCpu(b);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return 0;
    }

    // ---- full machine
    if (romPath.empty() || !board.rom.load(romPath)) { usage(); return 1; }
    if (!sdLogPath.empty()) board.setDiskLog(std::fopen(sdLogPath.c_str(), "w"));
    if (!sdPath.empty()) {
        if (!board.openDisk(sdPath))
            std::fprintf(stderr, "warning: cannot open disk image %s (missing or read-only?)\r\n", sdPath.c_str());
        else
            std::fprintf(stderr, "%s: %s\r\n", sdPath.c_str(), board.diskInfo().c_str());
    } else {
        std::fprintf(stderr, "no --sd/--cf given: no disk\r\n");
    }
    board.attachSerial(swap ? 1 : 0, vt ? static_cast<ISerialEndpoint*>(vt.get()) : &term);
    board.attachSerial(swap ? 0 : 1, modem.get());
    std::fprintf(stderr, "machine: %s\r\n", board.name());
    board.reset();

    static std::FILE* traceFile = nullptr;
    static Machine* traceBoard = &board;
    if (!tracePath.empty() && (traceFile = std::fopen(tracePath.c_str(), "w")))
        board.setTrace([](uint16_t pc) {
            std::fprintf(traceFile, "%04X %05X\n", pc, unsigned(traceBoard->translate(pc)));
        });

    // --vt100: the window shows the terminal, or the TMS9918 while its display is enabled
    // (register 1 bit 6) or after F11. In the terminal view the keys go to VT100 Term.
    bool showTms = false, tmsDisplay = false;
    std::string vtTitle;
    uint64_t nextVtFrame = 0;
    if (vt) {
        video.gameMode = false;                         // F12 still turns the gameport on
        video.onKeyEvent = [&](int sc, int key, int mod, bool down) {
            return !showTms && vt->keyEvent(sc, key, mod, down);
        };
    }

    auto last = Clock::now();
    double debt = 0;                                  // PHI clocks owed to real time
    while (!term.quitRequested && !(vt && vt->quitRequested)) {
        if (term.resetRequested) { term.resetRequested = false; board.reset(); }
        if (vt && vt->resetRequested) { vt->resetRequested = false; board.reset(); }

        const auto now = Clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        const double phi = board.clockHz();    // Z180: 9.216 MHz at reset, 18.432 after CCR
        debt += throttle ? dt * phi : phi / 100.0;
        if (debt > phi / 10) debt = phi / 10;           // don't try to catch up > 100 ms

        if (debt >= 1) debt -= double(board.run(uint64_t(debt)));

        if (vt) {
            const bool on = cfg.tmsEnabled && (board.tms.reg(1) & 0x40);
            if (on != tmsDisplay) { tmsDisplay = on; showTms = on; nextVtFrame = 0; }
            if (video.viewToggled) { video.viewToggled = false; showTms = !showTms; nextVtFrame = 0; }
            const std::string title = machineTitle + (showTms ? " - TMS9918 (F11: VT100 Term)"
                                    : cfg.tmsEnabled ? " - VT100 Term (F11: TMS9918)" : " - VT100 Term");
            if (title != vtTitle) { vtTitle = title; video.setBaseTitle(title); }
            video.textInput = showTms || !vt->rawKeyboard();
            const bool tmsFrame = board.takeFrame();
            if (showTms) { if (tmsFrame) video.present(board.tms.frame(), TMS9918::WIDTH, TMS9918::HEIGHT); }
            else if (nowMs() >= nextVtFrame) {
                video.present(vt->frame(), Vt100Terminal::WIDTH, Vt100Terminal::HEIGHT);
                nextVtFrame = nowMs() + 16;
            }
        } else if (board.takeFrame()) video.present(board.tms.frame());
        video.poll([&](uint8_t c) { if (vt) vt->key(c); else term.inject(c); },  // keys typed in the window -> console
                   [&](int pad, bool down) {              // game keys -> BaffaVision Gameport
                       if (pad >= 1 && pad <= 12) board.gameport.setKey(pad, down);
                       else if (pad >= PAD_UP && pad <= PAD_FIRE2)
                           board.gameport.setButton(0, GamePort::Btn(pad - PAD_UP), down);
                   });
        if (video.closeRequested) break;

        const uint64_t ms = nowMs();
        term.poll(ms);
        if (vt) vt->poll(ms);
        modem->poll(ms);
        audio.pump(dt);

        if (throttle) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    if (cfg.romWriteEnable && board.rom.dirty) board.rom.save(romPath);
    return 0;
}
