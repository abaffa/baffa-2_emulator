// sound.h - common interface for sound chips and a stereo mixer.
#pragma once
#include <vector>

class ISoundSource {
public:
    virtual ~ISoundSource() = default;
    virtual void setSampleRate(int sr) = 0;
    // Write n mono samples in about [-1, 1] (overwrite, not add). Called from the audio thread.
    virtual void render(float* out, int n) = 0;
};

// Mixes mono sources into interleaved stereo (L, R). pan: -1 = left, 0 = centre, +1 = right.
class SoundMixer {
public:
    void add(ISoundSource* s, float pan = 0.0f) {
        src_.push_back({s, pan < 0 ? 1.0f : 1.0f - pan, pan > 0 ? 1.0f : 1.0f + pan});
        s->setSampleRate(sr_);
    }
    void setSampleRate(int sr) { sr_ = sr; for (auto& e : src_) e.s->setSampleRate(sr); }
    int sampleRate() const { return sr_; }

    void renderStereo(float* lr, int frames) {
        if (int(tmp_.size()) < frames) tmp_.resize(size_t(frames));
        for (int i = 0; i < 2 * frames; ++i) lr[i] = 0;
        for (auto& e : src_) {
            e.s->render(tmp_.data(), frames);
            for (int i = 0; i < frames; ++i) { lr[2 * i] += tmp_[i] * e.l; lr[2 * i + 1] += tmp_[i] * e.r; }
        }
        for (int i = 0; i < 2 * frames; ++i) {            // soft limit so several chips don't clip hard
            const float x = lr[i] * gain;
            lr[i] = x / (1.0f + (x < 0 ? -x : x) * 0.25f);
        }
    }
    float gain = 0.8f;

private:
    struct Entry { ISoundSource* s; float l, r; };
    std::vector<Entry> src_;
    std::vector<float> tmp_;
    int sr_ = 44100;
};
