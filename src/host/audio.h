// audio.h - Host audio (stereo, 44.1 kHz) for the YM2149 and the SN76489 card.
//   SDL2 backend when compiled with -DHAVE_SDL2 (Linux, macOS, Windows via vcpkg);
//   on Windows without SDL2, native waveOut (winmm) - no extra dependency;
//   otherwise optional WAV capture driven by the emulation loop.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
#include "../dev/sound.h"

class AudioOut {
public:
    explicit AudioOut(SoundMixer& mix, int sampleRate = 44100) : mix_(mix), sr_(sampleRate) { mix_.setSampleRate(sr_); }
    ~AudioOut();

    bool openDevice();                  // live playback; false if no backend/device
    const char* backend() const { return sdl_ ? "SDL2" : win_ ? "waveOut" : "none"; }
    bool openWav(const std::string& path);
    // Without SDL, call this from the main loop with elapsed host time to feed the WAV file.
    void pump(double seconds);

private:
    static void sdlCallback(void* user, uint8_t* stream, int len);
    void finishWav();

    SoundMixer& mix_;                   // PSG (centre) + SN76489 left/right
    int sr_;
    bool sdl_ = false;
    struct WinOut;                      // waveOut state (Windows, no SDL2)
    WinOut* win_ = nullptr;
    std::FILE* wav_ = nullptr; uint32_t wavFrames_ = 0;
    double pending_ = 0;
    std::vector<float> tmp_;
};
