#include "core/kits.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "core/engine.h"

namespace siu {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kRate = static_cast<float>(kSampleRate);

using Buffer = std::vector<float>;

int samplesFor(float seconds) { return static_cast<int>(seconds * kRate); }

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------

// Deterministic white noise, so a kit sounds the same on every boot.
class Noise {
public:
    explicit Noise(uint32_t seed) : state_(seed ? seed : 1u) {}
    float next() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return static_cast<float>(state_ & 0xFFFFFFu) / 8388608.0f - 1.0f;
    }

private:
    uint32_t state_;
};

class Sine {
public:
    float next(float frequency) {
        const float value = std::sin(phase_);
        phase_ += kTwoPi * frequency / kRate;
        if (phase_ > kTwoPi) phase_ -= kTwoPi;
        return value;
    }

private:
    float phase_ = 0.0f;
};

// Smooths the step of a naive saw or square wave to keep aliasing down.
float polyBlep(float phase, float increment) {
    if (phase < increment) {
        const float t = phase / increment;
        return t + t - t * t - 1.0f;
    }
    if (phase > 1.0f - increment) {
        const float t = (phase - 1.0f) / increment;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

class Saw {
public:
    explicit Saw(float startPhase = 0.0f) : phase_(startPhase) {}
    float next(float frequency) {
        const float increment = frequency / kRate;
        const float value = 2.0f * phase_ - 1.0f - polyBlep(phase_, increment);
        phase_ += increment;
        if (phase_ >= 1.0f) phase_ -= 1.0f;
        return value;
    }

private:
    float phase_;
};

class Square {
public:
    explicit Square(float startPhase = 0.0f) : phase_(startPhase) {}
    float next(float frequency) {
        const float increment = frequency / kRate;
        float value = phase_ < 0.5f ? 1.0f : -1.0f;
        value += polyBlep(phase_, increment);
        float shifted = phase_ + 0.5f;
        if (shifted >= 1.0f) shifted -= 1.0f;
        value -= polyBlep(shifted, increment);
        phase_ += increment;
        if (phase_ >= 1.0f) phase_ -= 1.0f;
        return value;
    }

private:
    float phase_;
};

// State variable filter (trapezoidal integration). One call yields low, band and high pass.
class Filter {
public:
    struct Out {
        float low, band, high;
    };

    void set(float cutoff, float q) {
        cutoff = std::max(20.0f, std::min(cutoff, kRate * 0.45f));
        g_ = std::tan(kPi * cutoff / kRate);
        k_ = 1.0f / q;
        a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }

    Out process(float input) {
        const float v3 = input - ic2_;
        const float v1 = a1_ * ic1_ + a2_ * v3;
        const float v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
        ic1_ = 2.0f * v1 - ic1_;
        ic2_ = 2.0f * v2 - ic2_;
        return {v2, v1, input - k_ * v1 - v2};
    }

private:
    float g_ = 0.0f, k_ = 1.0f, a1_ = 0.0f, a2_ = 0.0f, a3_ = 0.0f;
    float ic1_ = 0.0f, ic2_ = 0.0f;
};

float decay(float time, float tau) { return std::exp(-time / tau); }

float drive(float value, float amount) { return std::tanh(value * amount) / std::tanh(amount); }

// ---------------------------------------------------------------------------
// Finishing
// ---------------------------------------------------------------------------

// Lowers the sample rate and bit depth for a gritty, toy-sampler tone.
void crush(Buffer& buffer, int hold, int bits) {
    const float levels = static_cast<float>(1 << (bits - 1));
    float held = 0.0f;
    for (size_t i = 0; i < buffer.size(); ++i) {
        if (i % static_cast<size_t>(hold) == 0) held = std::round(buffer[i] * levels) / levels;
        buffer[i] = held;
    }
}

// Removes any DC offset, scales to the wanted peak and fades the edges so a
// sound never starts or ends with a click.
void finish(Buffer& buffer, float peak, float fadeOutSeconds = 0.012f) {
    if (buffer.empty()) return;

    double sum = 0.0;
    for (float v : buffer) sum += v;
    const float mean = static_cast<float>(sum / static_cast<double>(buffer.size()));
    float highest = 0.0f;
    for (float& v : buffer) {
        v -= mean;
        highest = std::max(highest, std::fabs(v));
    }
    if (highest > 1e-6f) {
        const float scale = peak / highest;
        for (float& v : buffer) v *= scale;
    }

    const int size = static_cast<int>(buffer.size());
    const int fadeIn = std::min(size, 12);  // a quarter of a millisecond
    for (int i = 0; i < fadeIn; ++i) buffer[i] *= static_cast<float>(i) / static_cast<float>(fadeIn);
    const int fadeOut = std::min(size, samplesFor(fadeOutSeconds));
    for (int i = 0; i < fadeOut; ++i) {
        buffer[size - 1 - i] *= static_cast<float>(i) / static_cast<float>(fadeOut);
    }
}

KitSound sound(const char* name, SoundTag tag, Buffer buffer, float pan = 0.0f, uint8_t chokeGroup = 0) {
    KitSound result;
    result.sample.name = name;
    result.sample.rate = kSampleRate;
    result.sample.channels = 1;
    result.sample.data = std::move(buffer);
    result.tag = tag;
    result.pan = pan;
    result.chokeGroup = chokeGroup;
    return result;
}

// ---------------------------------------------------------------------------
// Recipes
// ---------------------------------------------------------------------------

struct DrumShape {
    float seconds;
    float startHz;   // pitch at the very start of the hit
    float endHz;     // pitch the body settles on
    float pitchTau;  // how fast the pitch drops
    float ampTau;    // how fast the body fades
    float driveAmount;
    float click;  // level of the noise transient
};

// A sine with a falling pitch: kicks, toms and bongos.
Buffer pitchedDrum(const DrumShape& shape, uint32_t seed) {
    Buffer buffer(static_cast<size_t>(samplesFor(shape.seconds)));
    Sine body;
    Noise noise(seed);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float frequency = shape.endHz + (shape.startHz - shape.endHz) * decay(t, shape.pitchTau);
        const float tone = body.next(frequency) * decay(t, shape.ampTau);
        const float transient = noise.next() * decay(t, 0.0025f) * shape.click;
        buffer[i] = drive(tone + transient, shape.driveAmount);
    }
    return buffer;
}

Buffer snare() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.34f)));
    Sine low, high;
    Noise noise(11);
    Filter wires, soften;
    wires.set(1100.0f, 0.7f);
    soften.set(9500.0f, 0.7f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float bend = 1.0f + 0.55f * decay(t, 0.011f);
        const float tone = (low.next(186.0f * bend) + 0.55f * high.next(293.0f * bend)) * decay(t, 0.055f);
        const float rattle = soften.process(wires.process(noise.next()).high).low * decay(t, 0.085f);
        buffer[i] = drive(0.75f * tone + 0.85f * rattle, 1.6f);
    }
    return buffer;
}

Buffer clap() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.42f)));
    Noise noise(23);
    Filter body, air;
    body.set(1150.0f, 1.5f);
    air.set(3200.0f, 0.8f);
    const float bursts[] = {0.0f, 0.011f, 0.022f};
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        float envelope = 0.0f;
        for (float start : bursts) {
            if (t >= start) envelope = std::max(envelope, decay(t - start, 0.0048f));
        }
        if (t >= 0.031f) envelope = std::max(envelope, 0.8f * decay(t - 0.031f, 0.085f));
        const float n = noise.next();
        buffer[i] = (body.process(n).band + 0.12f * air.process(n).high) * envelope;
    }
    return buffer;
}

// Six detuned squares plus noise: the classic recipe for hats and cymbals.
Buffer metal(float seconds, float ampTau, float tune, float highPass, float noiseLevel, uint32_t seed) {
    static const float kPartials[6] = {3157.0f, 4274.0f, 5399.0f, 6563.0f, 7828.0f, 9247.0f};
    Buffer buffer(static_cast<size_t>(samplesFor(seconds)));
    Square squares[6] = {Square(0.00f), Square(0.31f), Square(0.57f), Square(0.13f), Square(0.79f), Square(0.44f)};
    Noise noise(seed);
    Filter ring, hiss;
    ring.set(highPass, 0.9f);
    hiss.set(highPass * 1.3f, 0.7f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        float sum = 0.0f;
        for (int p = 0; p < 6; ++p) sum += squares[p].next(kPartials[p] * tune);
        const float tone = ring.process(sum / 6.0f).high;
        const float air = hiss.process(noise.next()).high;
        const float envelope = 0.8f * decay(t, ampTau) + 0.2f * decay(t, ampTau * 0.2f);
        buffer[i] = (tone + noiseLevel * air) * envelope;
    }
    return buffer;
}

Buffer rim() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.07f)));
    Sine high, low;
    Noise noise(31);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float tone = 0.8f * high.next(1730.0f) + 0.5f * low.next(512.0f);
        buffer[i] = tone * decay(t, 0.009f) + 0.5f * noise.next() * decay(t, 0.001f);
    }
    return buffer;
}

Buffer bell() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.6f)));
    Square a(0.0f), b(0.25f);
    Filter body;
    body.set(1900.0f, 2.2f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float raw = 0.5f * (a.next(562.0f) + b.next(845.0f));
        const float envelope = 0.7f * decay(t, 0.05f) + 0.3f * decay(t, 0.28f);
        buffer[i] = (body.process(raw).band + 0.25f * raw) * envelope;
    }
    return buffer;
}

Buffer shaker() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.16f)));
    Noise noise(41);
    Filter grain;
    grain.set(6800.0f, 0.9f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float envelope = (1.0f - decay(t, 0.006f)) * decay(t, 0.032f);
        buffer[i] = grain.process(noise.next()).band * envelope;
    }
    return buffer;
}

Buffer bass(float frequency) {
    Buffer buffer(static_cast<size_t>(samplesFor(0.85f)));
    Saw saw;
    Sine sub;
    Filter filter;
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        filter.set(170.0f + 2400.0f * decay(t, 0.08f), 1.8f);
        const float raw = 0.7f * saw.next(frequency) + 0.6f * sub.next(frequency);
        const float attack = std::min(1.0f, t / 0.002f);
        buffer[i] = drive(filter.process(raw).low * attack * decay(t, 0.3f), 1.5f);
    }
    return buffer;
}

Buffer blip(float frequency) {
    Buffer buffer(static_cast<size_t>(samplesFor(0.24f)));
    Sine sine;
    Square square;
    Filter soften;
    soften.set(3200.0f, 0.7f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float raw = sine.next(frequency) + 0.35f * square.next(frequency);
        buffer[i] = soften.process(raw).low * decay(t, 0.05f);
    }
    return buffer;
}

Buffer zap() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.32f)));
    Sine sine;
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        buffer[i] = sine.next(90.0f + 5200.0f * decay(t, 0.028f)) * decay(t, 0.08f);
    }
    return buffer;
}

Buffer tick() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.07f)));
    Noise noise(53);
    Filter filter;
    filter.set(5200.0f, 0.8f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        buffer[i] = filter.process(noise.next()).high * decay(t, 0.012f);
    }
    crush(buffer, 3, 10);
    return buffer;
}

Buffer fizz() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.55f)));
    Noise noise(59);
    Filter filter;
    filter.set(7400.0f, 0.7f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        buffer[i] = filter.process(noise.next()).band * decay(t, 0.13f);
    }
    crush(buffer, 2, 10);
    return buffer;
}

// A handful of sine partials with a fast decay: wood blocks and claves.
Buffer knock(float seconds, float frequency, float tau, std::initializer_list<float> partials) {
    Buffer buffer(static_cast<size_t>(samplesFor(seconds)));
    std::vector<Sine> sines(partials.size());
    Noise noise(61);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        float sum = 0.0f;
        float level = 1.0f;
        size_t index = 0;
        for (float ratio : partials) {
            sum += level * sines[index++].next(frequency * ratio);
            level *= 0.45f;
        }
        buffer[i] = sum * decay(t, tau) + 0.3f * noise.next() * decay(t, 0.0012f);
    }
    return buffer;
}

Buffer lofiSnare() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.3f)));
    Noise noise(67);
    Sine tone;
    Filter filter;
    filter.set(2100.0f, 0.8f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float body = tone.next(215.0f * (1.0f + 0.5f * decay(t, 0.008f))) * decay(t, 0.035f);
        buffer[i] = drive(filter.process(noise.next()).band * decay(t, 0.06f) + 0.6f * body, 2.0f);
    }
    crush(buffer, 3, 8);
    return buffer;
}

Buffer flick() {
    Buffer buffer(static_cast<size_t>(samplesFor(0.14f)));
    Noise noise(71);
    Filter filter;
    filter.set(2600.0f, 4.0f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        float envelope = decay(t, 0.004f);
        if (t >= 0.012f) envelope = std::max(envelope, decay(t - 0.012f, 0.014f));
        buffer[i] = filter.process(noise.next()).band * envelope;
    }
    return buffer;
}

struct Vowel {
    float pitch;  // Hz at the start
    float f1Start, f1End;
    float f2Start, f2End;
    float breath;  // level of the noisy onset
};

// A buzzy source through moving formant filters: a robot that almost talks.
Buffer voice(const Vowel& vowel, uint32_t seed) {
    const float seconds = 0.42f;
    Buffer buffer(static_cast<size_t>(samplesFor(seconds)));
    Saw source;
    Noise noise(seed);
    Filter f1, f2, f3, soften;
    soften.set(2600.0f, 0.7f);
    f3.set(2700.0f, 10.0f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float glide = std::min(1.0f, t / 0.15f);
        const float frequency = vowel.pitch * (1.0f + 0.08f * decay(t, 0.03f)) * (1.0f - 0.12f * t / seconds);
        f1.set(vowel.f1Start + (vowel.f1End - vowel.f1Start) * glide, 9.0f);
        f2.set(vowel.f2Start + (vowel.f2End - vowel.f2Start) * glide, 11.0f);
        const float raw = soften.process(source.next(frequency)).low + vowel.breath * noise.next() * decay(t, 0.02f);
        const float shaped = f1.process(raw).band + 0.6f * f2.process(raw).band + 0.25f * f3.process(raw).band;
        const float envelope = (1.0f - decay(t, 0.006f)) * decay(t, 0.13f);
        buffer[i] = shaped * envelope;
    }
    return buffer;
}

// Two-operator FM pluck, somewhere between a kalimba and a toy piano.
Buffer pluck(float frequency) {
    Buffer buffer(static_cast<size_t>(samplesFor(1.0f)));
    float carrier = 0.0f;
    float modulator = 0.0f;
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        const float index = 2.4f * decay(t, 0.06f) + 0.25f;
        buffer[i] = std::sin(carrier + index * std::sin(modulator)) * decay(t, 0.3f);
        carrier += kTwoPi * frequency / kRate;
        modulator += kTwoPi * frequency * 2.0f / kRate;
        if (carrier > kTwoPi) carrier -= kTwoPi;
        if (modulator > kTwoPi) modulator -= kTwoPi;
    }
    return buffer;
}

// A minor seventh chord of detuned saws through a closing filter.
Buffer stab() {
    static const float kNotes[4] = {130.81f, 155.56f, 196.00f, 233.08f};  // C, Eb, G, Bb
    Buffer buffer(static_cast<size_t>(samplesFor(0.9f)));
    Saw saws[8] = {Saw(0.0f), Saw(0.5f), Saw(0.2f), Saw(0.7f), Saw(0.35f), Saw(0.85f), Saw(0.1f), Saw(0.6f)};
    Filter filter;
    const float detune = std::pow(2.0f, 6.0f / 1200.0f);
    for (size_t i = 0; i < buffer.size(); ++i) {
        const float t = static_cast<float>(i) / kRate;
        float sum = 0.0f;
        for (int n = 0; n < 4; ++n) {
            sum += saws[2 * n].next(kNotes[n] * detune) + saws[2 * n + 1].next(kNotes[n] / detune);
        }
        filter.set(500.0f + 3500.0f * decay(t, 0.1f), 1.2f);
        const float attack = std::min(1.0f, t / 0.003f);
        buffer[i] = filter.process(sum / 8.0f).low * attack * decay(t, 0.22f);
    }
    return buffer;
}

KitSound finished(const char* name, SoundTag tag, Buffer buffer, float peak, float pan = 0.0f, uint8_t chokeGroup = 0) {
    finish(buffer, peak);
    return sound(name, tag, std::move(buffer), pan, chokeGroup);
}

}  // namespace

Kit buildBlobKit() {
    Kit kit;
    kit.name = "blob";
    kit.sounds.reserve(kPadsPerBank);

    // Bottom row: pads 1 to 4
    kit.sounds.push_back(
        finished("kick", SoundTag::Kick, pitchedDrum({0.5f, 170.0f, 47.0f, 0.05f, 0.17f, 2.0f, 0.3f}, 3), 0.95f));
    kit.sounds.push_back(finished("hat", SoundTag::Hat, metal(0.11f, 0.024f, 1.0f, 5200.0f, 0.5f, 5), 0.42f, 0.15f, 1));
    kit.sounds.push_back(finished("tom lo", SoundTag::Perc,
                                  pitchedDrum({0.6f, 141.0f, 88.0f, 0.04f, 0.2f, 1.2f, 0.15f}, 7), 0.8f, -0.3f));
    kit.sounds.push_back(
        finished("boom", SoundTag::Kick, pitchedDrum({1.5f, 120.0f, 41.0f, 0.06f, 0.5f, 1.4f, 0.1f}, 9), 0.9f));
    // Pads 5 to 8
    kit.sounds.push_back(finished("snare", SoundTag::Snare, snare(), 0.85f));
    kit.sounds.push_back(finished("clap", SoundTag::Snare, clap(), 0.75f, 0.05f));
    kit.sounds.push_back(
        finished("open hat", SoundTag::Hat, metal(0.6f, 0.17f, 1.0f, 5200.0f, 0.5f, 13), 0.4f, 0.15f, 1));
    kit.sounds.push_back(finished("rim", SoundTag::Perc, rim(), 0.6f, -0.1f));
    // Pads 9 to 12
    kit.sounds.push_back(finished("bell", SoundTag::Perc, bell(), 0.5f, 0.25f));
    kit.sounds.push_back(finished("shaker", SoundTag::Hat, shaker(), 0.4f, -0.25f));
    kit.sounds.push_back(
        finished("tom mid", SoundTag::Perc, pitchedDrum({0.5f, 208.0f, 130.0f, 0.04f, 0.18f, 1.2f, 0.15f}, 17), 0.8f));
    kit.sounds.push_back(finished("tom hi", SoundTag::Perc,
                                  pitchedDrum({0.45f, 296.0f, 185.0f, 0.04f, 0.16f, 1.2f, 0.15f}, 19), 0.8f, 0.3f));
    // Top row: pads 13 to 16
    kit.sounds.push_back(finished("bass", SoundTag::Tone, bass(65.41f), 0.8f));
    kit.sounds.push_back(finished("blip", SoundTag::Tone, blip(523.25f), 0.5f, 0.1f));
    kit.sounds.push_back(finished("zap", SoundTag::Voice, zap(), 0.55f, -0.1f));
    kit.sounds.push_back(finished("crash", SoundTag::Hat, metal(1.8f, 0.45f, 0.8f, 3600.0f, 1.1f, 29), 0.5f));
    return kit;
}

Kit buildBoltKit() {
    Kit kit;
    kit.name = "bolt";
    kit.sounds.reserve(kPadsPerBank);

    // Bottom row: pads 1 to 4
    Buffer thud = pitchedDrum({0.3f, 190.0f, 55.0f, 0.028f, 0.11f, 3.0f, 0.5f}, 37);
    crush(thud, 4, 8);
    kit.sounds.push_back(finished("thud", SoundTag::Kick, std::move(thud), 0.95f));
    kit.sounds.push_back(finished("tick", SoundTag::Hat, tick(), 0.45f, 0.2f, 2));
    kit.sounds.push_back(
        finished("wood", SoundTag::Perc, knock(0.14f, 820.0f, 0.02f, {1.0f, 1.506f, 3.01f}), 0.6f, -0.2f));
    kit.sounds.push_back(
        finished("sub", SoundTag::Tone, pitchedDrum({1.5f, 62.0f, 55.0f, 0.02f, 0.55f, 1.3f, 0.0f}, 43), 0.85f));
    // Pads 5 to 8
    kit.sounds.push_back(finished("snap", SoundTag::Snare, lofiSnare(), 0.85f));
    kit.sounds.push_back(finished("flick", SoundTag::Snare, flick(), 0.6f, 0.1f));
    kit.sounds.push_back(finished("fizz", SoundTag::Hat, fizz(), 0.4f, 0.2f, 2));
    kit.sounds.push_back(finished("clave", SoundTag::Perc, knock(0.14f, 2480.0f, 0.022f, {1.0f, 2.0f}), 0.5f, 0.25f));
    // Pads 9 to 12
    kit.sounds.push_back(finished("bongo lo", SoundTag::Perc,
                                  pitchedDrum({0.32f, 265.0f, 196.0f, 0.018f, 0.09f, 1.1f, 0.35f}, 47), 0.75f, -0.3f));
    kit.sounds.push_back(finished("bongo hi", SoundTag::Perc,
                                  pitchedDrum({0.28f, 397.0f, 294.0f, 0.018f, 0.08f, 1.1f, 0.35f}, 53), 0.75f, 0.3f));
    kit.sounds.push_back(
        finished("oh", SoundTag::Voice, voice({150.0f, 480.0f, 480.0f, 850.0f, 850.0f, 0.0f}, 59), 0.7f));
    kit.sounds.push_back(
        finished("hey", SoundTag::Voice, voice({185.0f, 620.0f, 400.0f, 1750.0f, 2250.0f, 0.5f}, 61), 0.7f));
    // Top row: pads 13 to 16
    kit.sounds.push_back(finished("note c", SoundTag::Tone, pluck(130.81f), 0.6f, -0.15f));
    kit.sounds.push_back(finished("note eb", SoundTag::Tone, pluck(155.56f), 0.6f));
    kit.sounds.push_back(finished("note g", SoundTag::Tone, pluck(196.00f), 0.6f, 0.15f));
    kit.sounds.push_back(finished("stab", SoundTag::Tone, stab(), 0.65f));
    return kit;
}

void assignKit(Engine& engine, int bank, const Kit& kit) {
    if (bank < 0 || bank >= kNumBanks) return;
    for (int i = 0; i < kPadsPerBank; ++i) {
        const int pad = bank * kPadsPerBank + i;
        if (i < static_cast<int>(kit.sounds.size())) {
            const KitSound& kitSound = kit.sounds[static_cast<size_t>(i)];
            engine.setPadSample(pad, &kitSound.sample);
            engine.setPadPan(pad, kitSound.pan);
            engine.setPadChokeGroup(pad, kitSound.chokeGroup);
        } else {
            engine.setPadSample(pad, nullptr);
        }
    }
}

}  // namespace siu
