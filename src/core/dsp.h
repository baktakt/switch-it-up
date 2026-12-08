// Small building blocks that the synthesisers share: a sine table, a saw
// wave without the worst of its aliasing, and notes as frequencies.
//
// Everything here is safe on the audio thread: no allocation, no locks.
#pragma once

#include <cmath>

namespace siu {
namespace dsp {

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;
constexpr int kSineSize = 1024;

// One turn of a sine, with the first value again at the end so that
// reading between two entries never needs to wrap.
extern float gSine[kSineSize + 1];

// Fills the table. Call it before the first sine(): the synthesisers do so
// when they are created, which is long before the audio thread runs.
void buildSineTable();

// A sine of a phase in turns (0..1), from the table.
inline float sine(float phase) {
    const float position = phase * kSineSize;
    const int index = static_cast<int>(position);
    const float fraction = position - static_cast<float>(index);
    const int i = index & (kSineSize - 1);
    return gSine[i] + (gSine[i + 1] - gSine[i]) * fraction;
}

inline float wrap(float phase) { return phase - std::floor(phase); }

// Removes most of the aliasing of a saw at the wrap point.
inline float polyBlep(float t, float step) {
    if (t < step) {
        t /= step;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - step) {
        t = (t - 1.0f) / step;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

// A saw wave of a phase in turns that moves `step` turns per frame.
inline float saw(float phase, float step) { return 2.0f * phase - 1.0f - polyBlep(phase, step); }

// The frequency of a MIDI note. Note 69 is the a at 440 Hz.
inline float noteToHz(float note) { return 440.0f * std::exp2((note - 69.0f) / 12.0f); }

inline int clampInt(int value, int low, int high) { return value < low ? low : (value > high ? high : value); }

}  // namespace dsp
}  // namespace siu
