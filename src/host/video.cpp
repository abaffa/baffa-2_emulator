#include "video.h"

#ifdef HAVE_SDL2
#define SDL_MAIN_HANDLED
#include <SDL.h>

VideoOut::~VideoOut() {
    if (tex_) SDL_DestroyTexture(static_cast<SDL_Texture*>(tex_));
    if (ren_) SDL_DestroyRenderer(static_cast<SDL_Renderer*>(ren_));
    if (win_) SDL_DestroyWindow(static_cast<SDL_Window*>(win_));
    if (win_) SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

bool VideoOut::open(const std::string& title, int w, int h, int scale) {
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");   // keep Ctrl-C / SIGTERM working
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) { lastError = SDL_GetError(); return false; }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");    // crisp pixels
    SDL_Window* win = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       w * scale, h * scale, SDL_WINDOW_RESIZABLE);
    if (!win) { lastError = SDL_GetError(); return false; }
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!ren) { lastError = SDL_GetError(); SDL_DestroyWindow(win); return false; }
    SDL_RenderSetLogicalSize(ren, w, h);                // keeps 4:3-ish aspect when resized
    SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!tex) { lastError = SDL_GetError(); SDL_DestroyRenderer(ren); SDL_DestroyWindow(win); return false; }
    win_ = win; ren_ = ren; tex_ = tex; w_ = w; h_ = h; title_ = title;
    setTitle();
    SDL_StartTextInput();
    return true;
}

void VideoOut::present(const uint32_t* argb) {
    if (!win_) return;
    auto* ren = static_cast<SDL_Renderer*>(ren_);
    auto* tex = static_cast<SDL_Texture*>(tex_);
    SDL_UpdateTexture(tex, nullptr, argb, w_ * 4);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);
}

void VideoOut::present(const uint32_t* argb, int w, int h) {
    if (!win_) return;
    if (w != w_ || h != h_) {                           // new size: new texture
        auto* ren = static_cast<SDL_Renderer*>(ren_);
        SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!tex) return;
        SDL_DestroyTexture(static_cast<SDL_Texture*>(tex_));
        tex_ = tex; w_ = w; h_ = h;
        SDL_RenderSetLogicalSize(ren, w, h);
    }
    present(argb);
}

void VideoOut::setTitle() {
    if (!win_) return;
    const std::string t = title_ + (gameMode ? "  [JOGO: 1-0 - = setas Z Espaco | F12 = teclado]"
                                             : "  [TECLADO -> console | F12 = jogo]");
    SDL_SetWindowTitle(static_cast<SDL_Window*>(win_), t.c_str());
}

// keycode -> PadInput (0 = not a game key)
static int padFor(SDL_Keycode k) {
    if (k >= SDLK_1 && k <= SDLK_9) return int(k - SDLK_1) + 1;
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return int(k - SDLK_KP_1) + 1;
    switch (k) {
    case SDLK_0: case SDLK_KP_0: return 10;
    case SDLK_MINUS: case SDLK_KP_MINUS: return 11;
    case SDLK_EQUALS: case SDLK_KP_EQUALS: return 12;
    case SDLK_UP: return PAD_UP;       case SDLK_RIGHT: return PAD_RIGHT;
    case SDLK_DOWN: return PAD_DOWN;   case SDLK_LEFT: return PAD_LEFT;
    case SDLK_SPACE: return PAD_FIRE;  case SDLK_z: return PAD_FIRE2;
    default: return 0;
    }
}
// character typed -> PadInput, to swallow the SDL_TEXTINPUT of a game key
static int padForChar(char c) {
    if (c >= '1' && c <= '9') return c - '0';
    switch (c) { case '0': return 10; case '-': return 11; case '=': return 12;
                 case ' ': return PAD_FIRE; case 'z': case 'Z': return PAD_FIRE2; default: return 0; }
}

void VideoOut::poll(const std::function<void(uint8_t)>& onKey, const std::function<void(int, bool)>& onPad) {
    if (!win_) return;
    SDL_Event e;
    auto seq = [&](const char* s) { while (*s) onKey(uint8_t(*s++)); };
    auto releaseAll = [&] {
        for (int i = 0; i < 32; ++i) if (held_[i]) { held_[i] = false; if (onPad) onPad(i, false); }
    };
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT: closeRequested = true; break;
        case SDL_WINDOWEVENT:                             // keys only count while focused
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) releaseAll();
            break;
        case SDL_TEXTINPUT:                               // printable text (UTF-8: keep ASCII)
            for (const char* p = e.text.text; *p && textInput; ++p) {
                if (uint8_t(*p) >= 0x80) continue;
                if (gameMode && onPad && padForChar(*p)) continue;   // it is a game key
                onKey(uint8_t(*p));
            }
            break;
        case SDL_KEYUP:
            if (onKeyEvent && onKeyEvent(e.key.keysym.scancode, e.key.keysym.sym, e.key.keysym.mod, false)) break;
            if (gameMode && onPad) {
                const int pad = padFor(e.key.keysym.sym);
                if (pad && held_[pad]) { held_[pad] = false; onPad(pad, false); }
            }
            break;
        case SDL_KEYDOWN: {
            const SDL_Keycode k = e.key.keysym.sym;
            if (k == SDLK_F12) { gameMode = !gameMode; releaseAll(); setTitle(); break; }
            if (k == SDLK_F11 && viewKey) { viewToggled = true; releaseAll(); break; }
            if (onKeyEvent && onKeyEvent(e.key.keysym.scancode, k, e.key.keysym.mod, true)) break;
            if (gameMode && onPad) {
                if (const int pad = padFor(k)) {
                    if (!held_[pad]) { held_[pad] = true; onPad(pad, true); }
                    break;                                // not forwarded to the console
                }
            }
            const bool ctrl = e.key.keysym.mod & KMOD_CTRL;
            if (ctrl && k >= SDLK_a && k <= SDLK_z) { onKey(uint8_t(k - SDLK_a + 1)); break; }
            switch (k) {
            case SDLK_RETURN: case SDLK_KP_ENTER: onKey('\r'); break;
            case SDLK_BACKSPACE: onKey(0x08); break;
            case SDLK_TAB: onKey('\t'); break;
            case SDLK_ESCAPE: onKey(0x1B); break;
            case SDLK_DELETE: onKey(0x7F); break;
            case SDLK_UP: seq("\x1b[A"); break;
            case SDLK_DOWN: seq("\x1b[B"); break;
            case SDLK_RIGHT: seq("\x1b[C"); break;
            case SDLK_LEFT: seq("\x1b[D"); break;
            default: break;
            }
            break;
        }
        default: break;
        }
    }
}

#else   // ------------------------------------------------------------ no SDL2

VideoOut::~VideoOut() {}
bool VideoOut::open(const std::string&, int, int, int) {
    lastError = "built without SDL2 (define HAVE_SDL2 and link SDL2)";
    return false;
}
void VideoOut::present(const uint32_t*) {}
void VideoOut::present(const uint32_t*, int, int) {}
void VideoOut::poll(const std::function<void(uint8_t)>&, const std::function<void(int, bool)>&) {}
void VideoOut::setTitle() {}

#endif
