#include "audio.h"
#include <cstring>
#ifdef HAVE_SDL2
#define SDL_MAIN_HANDLED          // we keep our own main()
#include <SDL.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <thread>
#ifdef _MSC_VER
#pragma comment(lib, "winmm.lib")
#endif
#define HAVE_WAVEOUT 1

// Four 1024-frame stereo buffers (~93 ms at 44.1 kHz) kept queued by a small feeder thread.
struct AudioOut::WinOut {
    static constexpr int NBUF = 4, LEN = 1024;           // frames
    HWAVEOUT h = nullptr;
    WAVEHDR hdr[NBUF]{};
    int16_t pcm[NBUF][2 * LEN]{};
    float tmp[2 * LEN]{};
    std::atomic<bool> run{true};
    std::thread th;
};
#endif

AudioOut::~AudioOut() {
#ifdef HAVE_SDL2
    if (sdl_) SDL_CloseAudio();
#endif
#ifdef HAVE_WAVEOUT
    if (win_) {
        win_->run = false;
        if (win_->th.joinable()) win_->th.join();
        waveOutReset(win_->h);
        for (auto& hd : win_->hdr) waveOutUnprepareHeader(win_->h, &hd, sizeof hd);
        waveOutClose(win_->h);
        delete win_; win_ = nullptr;
    }
#endif
    finishWav();
}

bool AudioOut::openDevice() {
#ifdef HAVE_SDL2
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");   // keep Ctrl-C / SIGTERM working
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
    SDL_AudioSpec want{}, have{};
    want.freq = sr_; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = 1024;
    want.callback = &AudioOut::sdlCallback; want.userdata = this;
    if (SDL_OpenAudio(&want, &have) != 0) return false;
    SDL_PauseAudio(0);
    sdl_ = true;
    return true;
#elif defined(HAVE_WAVEOUT)
    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM; fmt.nChannels = 2; fmt.nSamplesPerSec = DWORD(sr_);
    fmt.wBitsPerSample = 16; fmt.nBlockAlign = 4; fmt.nAvgBytesPerSec = DWORD(sr_) * 4;
    auto* w = new WinOut;
    if (waveOutOpen(&w->h, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { delete w; return false; }
    for (int i = 0; i < WinOut::NBUF; ++i) {
        w->hdr[i].lpData = reinterpret_cast<LPSTR>(w->pcm[i]);
        w->hdr[i].dwBufferLength = sizeof w->pcm[i];
        waveOutPrepareHeader(w->h, &w->hdr[i], sizeof w->hdr[i]);
    }
    w->th = std::thread([this, w] {
        while (w->run) {
            for (int i = 0; i < WinOut::NBUF; ++i) {
                if (w->hdr[i].dwFlags & WHDR_INQUEUE) continue;   // still playing
                mix_.renderStereo(w->tmp, WinOut::LEN);
                for (int k = 0; k < 2 * WinOut::LEN; ++k) {
                    float v = w->tmp[k]; v = v > 1 ? 1 : (v < -1 ? -1 : v);
                    w->pcm[i][k] = int16_t(v * 32000);
                }
                waveOutWrite(w->h, &w->hdr[i], sizeof w->hdr[i]);
            }
            Sleep(5);
        }
    });
    win_ = w;
    return true;
#else
    return false;
#endif
}

void AudioOut::sdlCallback(void* user, uint8_t* stream, int len) {
    auto* self = static_cast<AudioOut*>(user);
    const int frames = len / int(2 * sizeof(float));
    self->mix_.renderStereo(reinterpret_cast<float*>(stream), frames);
}

static void le32(std::FILE* f, uint32_t v) { uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; std::fwrite(b, 1, 4, f); }
static void le16(std::FILE* f, uint16_t v) { uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; std::fwrite(b, 1, 2, f); }

bool AudioOut::openWav(const std::string& path) {
    wav_ = std::fopen(path.c_str(), "wb");
    if (!wav_) return false;
    std::fwrite("RIFF\0\0\0\0WAVEfmt ", 1, 16, wav_);
    le32(wav_, 16); le16(wav_, 1); le16(wav_, 2); le32(wav_, uint32_t(sr_)); le32(wav_, uint32_t(sr_ * 4));
    le16(wav_, 4); le16(wav_, 16);                       // PCM, stereo, 16 bit
    std::fwrite("data\0\0\0\0", 1, 8, wav_);
    return true;
}

void AudioOut::pump(double seconds) {
    if (sdl_ || win_ || !wav_) return;
    pending_ += seconds * sr_;
    const int n = int(pending_);
    if (n <= 0) return;
    pending_ -= n;
    tmp_.resize(size_t(2 * n));
    mix_.renderStereo(tmp_.data(), n);
    for (float s : tmp_) {
        s = s > 1 ? 1 : (s < -1 ? -1 : s);
        le16(wav_, uint16_t(int16_t(s * 32000)));
    }
    wavFrames_ += uint32_t(n);
}

void AudioOut::finishWav() {
    if (!wav_) return;
    std::fseek(wav_, 4, SEEK_SET);  le32(wav_, 36 + wavFrames_ * 4);
    std::fseek(wav_, 40, SEEK_SET); le32(wav_, wavFrames_ * 4);
    std::fclose(wav_); wav_ = nullptr;
}
