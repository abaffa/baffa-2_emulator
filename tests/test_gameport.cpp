// test_gameport.cpp - SDL window key mapping -> BaffaVision Gameport, through the board ports.
// Runs headless with SDL_VIDEODRIVER=dummy. Needs SDL2 (HAVE_SDL2).
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <SDL.h>
#include "board.h"
#include "host/video.h"

static void key(SDL_Keycode k, bool down, const char* text = nullptr) {
    SDL_Event e{}; e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.keysym.sym = k; e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    SDL_PushEvent(&e);
    if (down && text) { SDL_Event t{}; t.type = SDL_TEXTINPUT; std::snprintf(t.text.text, sizeof t.text.text, "%s", text); SDL_PushEvent(&t); }
}

int main() {
#ifdef _WIN32
    _putenv_s("SDL_VIDEODRIVER", "dummy");
#else
    setenv("SDL_VIDEODRIVER", "dummy", 1);
#endif
    Board b{BoardConfig{}};
    VideoOut v;
    if (!v.open("test", 64, 48, 1)) { std::printf("skip: %s\n", v.lastError.c_str()); return 0; }
    v.gameMode = true;
    std::string typed;
    auto pump = [&] {
        v.poll([&](uint8_t c) { typed += char(c); },
               [&](int pad, bool down) {
                   if (pad >= 1 && pad <= 12) b.gameport.setKey(pad, down);
                   else b.gameport.setButton(0, GamePort::Btn(pad - PAD_UP), down);
               });
    };
    auto rd = [&](uint8_t port) { return b.ioRead(uint16_t(0x5500 | port)); };   // any A15..A8

    assert(rd(0xFC) == 0x7F);                       // joystick mode, nothing pressed: D7=0, rest 1
    key(SDLK_UP, true); key(SDLK_SPACE, true, " "); pump();
    assert(rd(0xFC) == (0x7F & ~0x01 & ~0x40));     // UP (D0) + FIRE (D6) low
    assert(rd(0xFF) == 0x7F);                       // player 2 untouched
    key(SDLK_UP, false); key(SDLK_SPACE, false); key(SDLK_z, true, "z"); pump();
    assert(rd(0xFC) == 0x7F);                       // secondary trigger is not visible in joystick mode
    b.ioWrite(0x0080, 0);                           // keypad mode: D6 = secondary trigger
    assert(rd(0xFC) == (0x7F & ~0x40));
    assert(rd(0xED) == (0x7F & ~0x40));             // non-standard port, A1 = 0 -> player 1
    assert(rd(0xEE) == 0x7F);                       // A1 = 1 -> player 2
    key(SDLK_z, false); pump();
    key(SDLK_SPACE, true, " "); pump();
    assert(rd(0xFC) == 0x7F);                       // primary trigger not visible in keypad mode
    key(SDLK_SPACE, false); pump();
    b.ioWrite(0x00DF, 0); assert(rd(0xFC) == 0x7F); // DFh also selects joystick mode

    b.ioWrite(0x0080, 0);                           // keypad mode
    const uint8_t code[13] = {0, 0xD, 0x7, 0xC, 0x2, 0x3, 0xE, 0x5, 0x1, 0xB, 0xA, 0x9, 0x6};
    const SDL_Keycode keys[13] = {0, SDLK_1, SDLK_2, SDLK_3, SDLK_4, SDLK_5, SDLK_6, SDLK_7, SDLK_8,
                                  SDLK_9, SDLK_0, SDLK_MINUS, SDLK_EQUALS};
    const char* txt[13] = {"", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "="};
    for (int k = 1; k <= 12; ++k) {
        key(keys[k], true, txt[k]); pump();
        assert((rd(0xFC) & 0x0F) == code[k]);
        assert((rd(0xFF) & 0x0F) == code[k]);       // keypad is shared by both ports
        key(keys[k], false); pump();
        assert((rd(0xFC) & 0x0F) == 0x0F);
    }
    b.ioWrite(0x00C0, 0);                           // back to joystick mode
    key(SDLK_LEFT, true); pump(); assert((rd(0xE0) & 0x0F) == 0x07);   // mirror E0h, LEFT = D3

    SDL_Event f{}; f.type = SDL_WINDOWEVENT; f.window.event = SDL_WINDOWEVENT_FOCUS_LOST; SDL_PushEvent(&f);
    pump(); assert((rd(0xFC) & 0x0F) == 0x0F);      // focus lost releases everything
    assert(typed.empty());                          // game keys never reached the console

    v.gameMode = false;                             // F12 mode: keys go to the console instead
    key(SDLK_1, true, "1"); key(SDLK_UP, true); pump();
    assert(typed == "1\x1b[A");
    assert((rd(0xFC) & 0x0F) == 0x0F);
    std::puts("gameport + SDL key mapping ok");
    return 0;
}
