#include "vt100.h"
#include <cstdio>
#include "vt100_host.h"
#ifdef HAVE_SDL2
#define SDL_MAIN_HANDLED
#include <SDL.h>
#endif

Vt100Terminal::Vt100Terminal() : fb_(size_t(WIDTH) * HEIGHT) {
    vt_init([](const uint8_t* d, int n, void* self) {           // answers to the guest
                auto* t = static_cast<Vt100Terminal*>(self);
                t->in_.insert(t->in_.end(), d, d + n);
            },
            [](void*) { std::fputc('\a', stderr); },            // BEL: the host's bell
            this);
}

void Vt100Terminal::txFromCpu(uint8_t b) { vt_putc(b); }

bool Vt100Terminal::rxToCpu(uint8_t& b) {
    if (in_.empty()) return false;
    b = in_.front(); in_.pop_front();
    return true;
}

void Vt100Terminal::poll(uint64_t nowMs) {
    vt_tick(uint32_t(nowMs));
    if (double(nowMs) >= nextVblank_) {                       // 60 Hz, like the VGA output
        vt_vblank();
        nextVblank_ = nextVblank_ + 1000.0 / 60 < double(nowMs) ? double(nowMs) + 1000.0 / 60
                                                                 : nextVblank_ + 1000.0 / 60;
    }
}

const uint32_t* Vt100Terminal::frame() { vt_render(fb_.data()); return fb_.data(); }

bool Vt100Terminal::rawKeyboard() const { return vt_keyboard_raw() != 0; }

void Vt100Terminal::key(uint8_t c) {
    if (skipText_) { skipText_ = false; return; }               // already sent by keyEvent
    if (rawKeyboard()) return;
    if (escPending_) {                                          // Ctrl-] q / r / Ctrl-]
        escPending_ = false;
        if (c == 'q' || c == 'Q') { quitRequested = true; return; }
        if (c == 'r' || c == 'R') { resetRequested = true; return; }
        if (c != 0x1D) return;
    } else if (c == 0x1D) { escPending_ = true; return; }
    in_.push_back(c);
}

#ifdef HAVE_SDL2
bool Vt100Terminal::keyEvent(int scancode, int keycode, int mod, bool down) {
    if (rawKeyboard()) {                                         // ESC _ K 1: 01 u / 02 u
        if (scancode > 0 && scancode < 256) { in_.push_back(down ? 1 : 2); in_.push_back(uint8_t(scancode)); }
        return true;
    }
    if (!down) return false;
    auto send = [&](const char* s) { while (*s) in_.push_back(uint8_t(*s++)); };
    if ((mod & KMOD_CTRL) && keycode == SDLK_RIGHTBRACKET) { key(0x1D); return true; }
    if (keycode == SDLK_RETURN) { send(vt_newline_mode() ? "\r\n" : "\r"); return true; }
    int k = -1, kp = -1;
    switch (keycode) {
    case SDLK_UP: k = VTK_UP; break;          case SDLK_DOWN: k = VTK_DOWN; break;
    case SDLK_RIGHT: k = VTK_RIGHT; break;    case SDLK_LEFT: k = VTK_LEFT; break;
    case SDLK_HOME: k = VTK_HOME; break;      case SDLK_END: k = VTK_END; break;
    case SDLK_INSERT: k = VTK_INSERT; break;  case SDLK_DELETE: k = VTK_DELETE; break;
    case SDLK_PAGEUP: k = VTK_PGUP; break;    case SDLK_PAGEDOWN: k = VTK_PGDN; break;
    case SDLK_KP_0: kp = VTK_KP0; break;      case SDLK_KP_PERIOD: kp = VTK_KP_DOT; break;
    case SDLK_KP_ENTER: kp = VTK_KP_ENTER; break;
    case SDLK_KP_MINUS: kp = VTK_KP_MINUS; break;  case SDLK_KP_PLUS: kp = VTK_KP_PLUS; break;
    case SDLK_KP_MULTIPLY: kp = VTK_KP_STAR; break; case SDLK_KP_DIVIDE: kp = VTK_KP_SLASH; break;
    default:
        if (keycode >= SDLK_F1 && keycode <= SDLK_F12) k = VTK_F1 + int(keycode - SDLK_F1);
        else if (keycode >= SDLK_KP_1 && keycode <= SDLK_KP_9) kp = VTK_KP1 + int(keycode - SDLK_KP_1);
    }
    if (k >= 0) { if (const char* s = vt_key_sequence(static_cast<enum vt_key>(k))) send(s); return true; }
    if (kp >= 0) {
        const char* s = vt_key_sequence(static_cast<enum vt_key>(kp));   // application keypad only
        if (s) { send(s); skipText_ = kp != VTK_KP_ENTER; return true; }
        if (kp == VTK_KP_ENTER) { send(vt_newline_mode() ? "\r\n" : "\r"); return true; }
    }
    return false;                                               // normal typing
}
#else
bool Vt100Terminal::keyEvent(int, int, int, bool) { return false; }
#endif
