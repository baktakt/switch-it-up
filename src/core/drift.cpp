#include "core/drift.h"

#include <algorithm>
#include <cmath>

#include "core/config.h"

namespace siu {
namespace drift {
namespace {

// clang-format off
const Scale kScales[kNumScales] = {
    {"major",       7, {0, 2, 4, 5, 7, 9, 11}},
    {"minor",       7, {0, 2, 3, 5, 7, 8, 10}},
    {"dorian",      7, {0, 2, 3, 5, 7, 9, 10}},
    {"lydian",      7, {0, 2, 4, 6, 7, 9, 11}},
    {"mixolydian",  7, {0, 2, 4, 5, 7, 9, 10}},
    {"phrygian",    7, {0, 1, 3, 5, 7, 8, 10}},
    {"penta major", 5, {0, 2, 4, 7, 9, 0, 0}},
    {"penta minor", 5, {0, 3, 5, 7, 10, 0, 0}},
};
// clang-format on

const char* const kKeyNames[12] = {"c", "c#", "d", "d#", "e", "f", "f#", "g", "g#", "a", "a#", "b"};

// The order is what project files store: add new sounds at the end.
enum DroneSound : int { Warm, Hollow, Organ, Shimmer, Pure };
enum BellSound : int { Bell, Glass, Mallet, Pluck, Drop };
const char* const kDroneSoundNames[kNumDroneSounds] = {"warm", "hollow", "organ", "shimmer", "pure"};
const char* const kBellSoundNames[kNumBellSounds] = {"bell", "glass", "mallet", "pluck", "drop"};

}  // namespace

const Scale& scale(int index) { return kScales[std::max(0, std::min(kNumScales - 1, index))]; }

const char* keyName(int key) { return kKeyNames[((key % 12) + 12) % 12]; }

const char* droneSoundName(int index) { return kDroneSoundNames[std::max(0, std::min(kNumDroneSounds - 1, index))]; }

const char* bellSoundName(int index) { return kBellSoundNames[std::max(0, std::min(kNumBellSounds - 1, index))]; }

int rungCount(int scaleIndex) { return 2 * scale(scaleIndex).count + 1; }

int droneRoot(int key, int octave) { return 48 + key + 12 * octave; }  // c3 when key and octave are 0

int rungNote(int key, int scaleIndex, int octave, int rung) {
    const Scale& s = scale(scaleIndex);
    rung = std::max(0, std::min(rungCount(scaleIndex) - 1, rung));
    return droneRoot(key, octave) + 12 + 12 * (rung / s.count) + s.semitones[rung % s.count];
}

}  // namespace drift

namespace {

using namespace drift;

constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kPi = 3.14159265358979323846f;
constexpr int kSineSize = 1024;
constexpr int kHazeLineSize = 8192;  // per line, a power of two
constexpr int kHazeLengths[4] = {2203, 2687, 3251, 3923};
constexpr int kDiffuserLengths[3] = {142, 379, 277};
constexpr float kDiffuserGain = 0.6f;

float gSine[kSineSize + 1];

void buildSineTable() {
    static bool built = false;
    if (built) return;
    for (int i = 0; i <= kSineSize; ++i) gSine[i] = std::sin(kTwoPi * static_cast<float>(i) / kSineSize);
    built = true;
}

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

inline float saw(float phase, float step) { return 2.0f * phase - 1.0f - polyBlep(phase, step); }

inline float noteToHz(float note) { return 440.0f * std::exp2((note - 69.0f) / 12.0f); }

int clampInt(int value, int low, int high) { return value < low ? low : (value > high ? high : value); }

// The fifth of the scale, or the closest note to it when the scale has none.
int fifthOf(const Scale& s) {
    int best = s.semitones[0];
    for (int i = 0; i < s.count; ++i) {
        if (std::abs(s.semitones[i] - 7) < std::abs(best - 7)) best = s.semitones[i];
    }
    return best;
}

}  // namespace

Drift::Drift() {
    buildSineTable();
    for (auto& value : fireflyView_) value.store(0.0f, std::memory_order_relaxed);
    for (auto& count : rungTriggers_) count.store(0, std::memory_order_relaxed);
    for (auto& value : breath_) value.store(0.0f, std::memory_order_relaxed);

    // Each drone voice moves at its own slow pace, so the chord never repeats exactly.
    const float pans[kDroneVoices] = {0.0f, -0.45f, 0.45f, 0.15f};
    for (int i = 0; i < kDroneVoices; ++i) {
        drone_[static_cast<size_t>(i)].lfoPhase = random();
        drone_[static_cast<size_t>(i)].lfoRate = 0.035f + 0.03f * static_cast<float>(i) + 0.02f * random();
        drone_[static_cast<size_t>(i)].pan = pans[i];
    }
    for (Firefly& fly : flies_) {
        fly.x = 0.15f + 0.7f * random();
        fly.y = 0.15f + 0.7f * random();
        fly.phase = random();
        fly.rate = 0.1f + 0.15f * random();
    }

    hazeBuffer_.assign(static_cast<size_t>(kHazeLines + 1) * kHazeLineSize, 0.0f);
    hazeMask_ = kHazeLineSize - 1;
    for (int i = 0; i < kHazeLines; ++i) {
        hazeLength_[i] = kHazeLengths[i];
        hazeOffset_[i] = i * kHazeLineSize;
    }
}

// ---- Settings -------------------------------------------------------------------

void Drift::setOn(bool on) { on_.store(on); }
bool Drift::on() const { return on_.load(); }
void Drift::setKey(int key) { key_.store(((key % 12) + 12) % 12); }
int Drift::key() const { return key_.load(); }
void Drift::setScale(int index) { scale_.store(((index % kNumScales) + kNumScales) % kNumScales); }
int Drift::scale() const { return scale_.load(); }
void Drift::setOctave(int octave) { octave_.store(clampInt(octave, kMinOctave, kMaxOctave)); }
int Drift::octave() const { return octave_.load(); }
void Drift::setLevel(int level) { level_.store(clampInt(level, 0, kMaxLevel)); }
int Drift::level() const { return level_.load(); }
void Drift::setTone(int tone) { tone_.store(clampInt(tone, 0, kMaxLevel)); }
int Drift::tone() const { return tone_.load(); }
void Drift::setMotion(int motion) { motion_.store(clampInt(motion, 0, kMaxLevel)); }
int Drift::motion() const { return motion_.load(); }
void Drift::setFireflies(int count) { fireflies_.store(clampInt(count, 0, kMaxFireflies)); }
int Drift::fireflies() const { return fireflies_.load(); }
void Drift::setWander(int wander) { wander_.store(clampInt(wander, 0, kMaxLevel)); }
int Drift::wander() const { return wander_.load(); }
void Drift::setSparkle(int sparkle) { sparkle_.store(clampInt(sparkle, 0, kMaxLevel)); }
int Drift::sparkle() const { return sparkle_.load(); }
void Drift::setHaze(int haze) { haze_.store(clampInt(haze, 0, kMaxLevel)); }
int Drift::haze() const { return haze_.load(); }
void Drift::setDroneSound(int index) {
    droneSound_.store(((index % kNumDroneSounds) + kNumDroneSounds) % kNumDroneSounds);
}
int Drift::droneSound() const { return droneSound_.load(); }
void Drift::setBellSound(int index) { bellSound_.store(((index % kNumBellSounds) + kNumBellSounds) % kNumBellSounds); }
int Drift::bellSound() const { return bellSound_.load(); }

void Drift::playRung(int rung, float velocity, float pan) {
    if (rung < 0 || rung >= kMaxRungs || !std::isfinite(velocity) || !std::isfinite(pan)) return;
    Note note;
    note.rung = static_cast<int8_t>(rung);
    note.velocity = std::max(0.0f, std::min(1.0f, velocity));
    note.pan = std::max(-1.0f, std::min(1.0f, pan));
    notes_.push(note);
}

// ---- Published state ------------------------------------------------------------

Drift::FireflyView Drift::firefly(int index) const {
    FireflyView view;
    if (index < 0 || index >= kMaxFireflies) return view;
    const size_t base = static_cast<size_t>(index) * 4;
    view.x = fireflyView_[base].load(std::memory_order_relaxed);
    view.y = fireflyView_[base + 1].load(std::memory_order_relaxed);
    const float presence = fireflyView_[base + 3].load(std::memory_order_relaxed);
    view.glow = fireflyView_[base + 2].load(std::memory_order_relaxed) * presence;
    view.visible = presence > 0.02f;
    return view;
}

uint32_t Drift::rungTriggerCount(int rung) const {
    return rung >= 0 && rung < kMaxRungs ? rungTriggers_[static_cast<size_t>(rung)].load(std::memory_order_relaxed) : 0;
}

float Drift::droneLevel() const { return droneLevel_.load(std::memory_order_relaxed); }

float Drift::breath(int voice) const {
    return voice >= 0 && voice < kDroneVoices ? breath_[static_cast<size_t>(voice)].load(std::memory_order_relaxed)
                                              : 0.0f;
}

// ---- Audio thread -----------------------------------------------------------------

float Drift::random() {
    // xorshift32: cheap, and the same every run, which keeps the tests repeatable.
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return static_cast<float>(seed_ >> 8) * (1.0f / 16777216.0f);
}

void Drift::startBell(int rung, float velocity, float pan) {
    const int note = rungNote(key_.load(std::memory_order_relaxed), scale_.load(std::memory_order_relaxed),
                              octave_.load(std::memory_order_relaxed), rung);
    BellVoice* slot = nullptr;
    for (BellVoice& bell : bells_) {
        if (!bell.active) {
            slot = &bell;
            break;
        }
        if (!slot || bell.startedAt < slot->startedAt) slot = &bell;
    }

    const float hz = noteToHz(static_cast<float>(note));
    const float gain = std::pow(velocity, 1.5f);
    const float angle = (pan + 1.0f) * 0.25f * kPi;
    // Seconds until a note has faded by 60 dB, and until `index` has fallen to a third.
    const auto fadeIn = [](float seconds) { return std::exp(-6.9f / (seconds * kSampleRate)); };
    const auto settleIn = [](float seconds) { return std::exp(-1.0f / (seconds * kSampleRate)); };
    // High notes get less of the bending: its overtones would fold back as noise.
    const float tame = std::min(1.0f, 1800.0f / hz);

    BellVoice& bell = *slot;
    // A voice that is stolen keeps its phase, which avoids a click.
    bell.sound = clampInt(bellSound_.load(std::memory_order_relaxed), 0, kNumBellSounds - 1);
    bell.carrierStep = hz / kSampleRate;
    switch (bell.sound) {
        case Glass:  // overtones that are not in tune with the note: thin and glassy
            bell.modulatorStep = 3.53f * hz / kSampleRate;
            bell.amp = gain * 0.3f;
            bell.ampDecay = fadeIn(2.6f);
            bell.index = (1.0f + 0.8f * velocity) * tame;
            bell.indexDecay = settleIn(0.7f);
            break;
        case Mallet:  // a knock of wood, then almost a pure tone
            bell.modulatorStep = 4.0f * hz / kSampleRate;
            bell.amp = gain * 0.4f;
            bell.ampDecay = fadeIn(1.3f);
            bell.index = (1.3f + 1.0f * velocity) * tame;
            bell.indexDecay = settleIn(0.04f);
            break;
        case Pluck:  // a string: bright when it is picked, dull soon after
            bell.modulatorStep = 0.0f;
            bell.amp = gain * 0.42f;
            bell.ampDecay = fadeIn(1.9f);
            bell.index = 3.0f + 9.0f * velocity;  // how far above the note the filter starts
            bell.indexDecay = settleIn(0.16f);
            break;
        case Drop:  // a drop of water: falls onto its note and is gone
            bell.modulatorStep = 0.0f;
            bell.amp = gain * 0.5f;
            bell.ampDecay = fadeIn(0.7f);
            bell.index = 0.45f + 0.3f * velocity;  // how far above the note it starts
            bell.indexDecay = settleIn(0.03f);
            break;
        default:  // the bell
            bell.modulatorStep = 2.0f * hz / kSampleRate;
            bell.amp = gain * 0.3f;
            bell.ampDecay = fadeIn(3.2f);
            bell.index = 1.6f + 1.2f * velocity;
            bell.indexDecay = settleIn(0.35f);
            break;
    }
    bell.attack = bell.active ? std::min(bell.attack, 1.0f) : 0.0f;
    bell.gainLeft = std::cos(angle) * 1.41421356f;
    bell.gainRight = std::sin(angle) * 1.41421356f;
    bell.startedAt = ++clock_;
    bell.active = true;

    const int clamped = clampInt(rung, 0, kMaxRungs - 1);
    rungTriggers_[static_cast<size_t>(clamped)].fetch_add(1, std::memory_order_relaxed);
}

void Drift::updateFireflies(float seconds) {
    const int count = fireflies_.load(std::memory_order_relaxed);
    const bool on = on_.load(std::memory_order_relaxed);
    const float wander = static_cast<float>(wander_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float sparkle = static_cast<float>(sparkle_.load(std::memory_order_relaxed)) / kMaxLevel;
    const int rungs = rungCount(scale_.load(std::memory_order_relaxed));

    const float maxSpeed = 0.015f + 0.11f * wander;  // pond widths per second
    const float push = maxSpeed * 1.5f;
    const float glowPace = 0.35f + 1.5f * wander;
    const float presenceStep = std::min(1.0f, seconds / 1.2f);
    const float glowFade = std::exp(-seconds * 1.6f);

    for (int i = 0; i < kMaxFireflies; ++i) {
        Firefly& fly = flies_[static_cast<size_t>(i)];
        const float target = (on && i < count) ? 1.0f : 0.0f;
        // A linear fade, so a firefly that leaves is gone after a second or so.
        fly.presence = target > fly.presence ? std::min(target, fly.presence + presenceStep)
                                             : std::max(target, fly.presence - presenceStep);
        fly.glow *= glowFade;
        if (fly.presence < 0.001f && target == 0.0f) continue;

        // Wander: a gentle random push, a speed limit and soft walls.
        fly.vx += (random() - 0.5f) * push * seconds * 4.0f;
        fly.vy += (random() - 0.5f) * push * seconds * 4.0f;
        const float speed = std::sqrt(fly.vx * fly.vx + fly.vy * fly.vy);
        if (speed > maxSpeed) {
            fly.vx *= maxSpeed / speed;
            fly.vy *= maxSpeed / speed;
        }
        fly.x += fly.vx * seconds;
        fly.y += fly.vy * seconds;
        if (fly.x < 0.06f || fly.x > 0.94f) {
            fly.x = std::max(0.06f, std::min(0.94f, fly.x));
            fly.vx = fly.x < 0.5f ? std::fabs(fly.vx) : -std::fabs(fly.vx);
        }
        if (fly.y < 0.04f || fly.y > 0.96f) {
            fly.y = std::max(0.04f, std::min(0.96f, fly.y));
            fly.vy = fly.y < 0.5f ? std::fabs(fly.vy) : -std::fabs(fly.vy);
        }

        fly.phase += seconds * fly.rate * glowPace;
        if (fly.phase >= 1.0f) {
            fly.phase -= std::floor(fly.phase);
            fly.rate = 0.1f + 0.15f * random();
            if (fly.presence > 0.5f && sparkle > 0.0f) {
                // Glow: ring the rung the firefly floats over. The top of the pond is high.
                const int rung = clampInt(static_cast<int>(std::lround((1.0f - fly.y) * static_cast<float>(rungs - 1))),
                                          0, rungs - 1);
                const float velocity =
                    (0.35f + 0.35f * random()) * sparkle * fly.presence * std::min(1.0f, fade_ * 1.5f);
                if (velocity > 0.01f) startBell(rung, velocity, (fly.x - 0.5f) * 1.4f);
                fly.glow = 1.0f;
            }
        }
    }
}

void Drift::renderDrone(float* left, float* right, int frames, float gainStart, float gainEnd) {
    const Scale& s = drift::scale(scale_.load(std::memory_order_relaxed));
    const int root = droneRoot(key_.load(std::memory_order_relaxed), octave_.load(std::memory_order_relaxed));
    const int targets[kDroneVoices] = {root, root + fifthOf(s), root + 12, root + 12 + s.semitones[2]};
    const float tone = static_cast<float>(tone_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float motion = static_cast<float>(motion_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float seconds = static_cast<float>(frames) / kSampleRate;
    const float glide = 1.0f - std::exp(-seconds / 0.7f);
    const float voiceGains[kDroneVoices] = {0.34f, 0.26f, 0.22f, 0.16f};
    const int sound = droneSoundNow_;
    const float gainStep = (gainEnd - gainStart) / static_cast<float>(frames);
    // The same height of wave is not the same loudness: these even the sounds out.
    static const float kLoudness[kNumDroneSounds] = {1.0f, 1.0f, 0.93f, 0.77f, 0.83f};
    // The sine an octave under the root. Every sound has it, some need less.
    static const float kSub[kNumDroneSounds] = {0.6f, 0.6f, 0.5f, 0.45f, 0.5f};

    for (int v = 0; v < kDroneVoices; ++v) {
        DroneVoice& voice = drone_[static_cast<size_t>(v)];
        const float target = static_cast<float>(targets[v]);
        if (!voice.started) {
            voice.note = target;
            voice.started = true;
        }
        voice.note += (target - voice.note) * glide;  // a change of key slides instead of jumping

        voice.lfoPhase = wrap(voice.lfoPhase + seconds * voice.lfoRate * (0.5f + motion));
        const float lfo = sine(voice.lfoPhase);
        const float lfoSlow = sine(wrap(voice.lfoPhase * 0.5f + 0.25f));
        breath_[static_cast<size_t>(v)].store(lfo, std::memory_order_relaxed);

        // The filter opens and closes with the breath of the voice.
        const float cutoff = std::min(
            15000.0f, 180.0f * std::exp2(tone * 4.6f + motion * 1.4f * lfo) * (1.0f + 0.02f * voice.note / 12.0f));
        const float g = std::tan(kPi * cutoff / kSampleRate);
        const float k = 1.2f;
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;

        const float hz = noteToHz(voice.note);
        const float detune = 1.0f + 0.0035f * (0.6f + motion) * (1.0f + 0.3f * lfoSlow);
        const float stepA = hz * detune / kSampleRate;
        // Shimmer bends wave A with a wave an octave up, which is a hair flat so the colour keeps turning.
        const float stepB = (sound == Shimmer ? 2.0f : 1.0f) * hz / detune / kSampleRate;
        const float stepSub = hz * 0.5f / kSampleRate;
        const float bend = (0.35f + 1.5f * tone) * (1.0f + 0.35f * motion * lfo) * 0.159f;  // shimmer only, in turns
        // Organ and pure are made of sines, which a filter cannot brighten: tone adds their high partials instead.
        const float pipes = 0.2f * std::max(0.0f, tone - 0.3f);
        const float octaves = 0.3f * tone;
        const float sub = kSub[sound];  // a soft sub under the root, for the lowest voice only
        const float amp = voiceGains[v] * kLoudness[sound] * (1.0f + 0.3f * motion * lfoSlow);
        const float angle = (voice.pan + 1.0f) * 0.25f * kPi;
        const float gainLeft = amp * std::cos(angle) * 1.41421356f;
        const float gainRight = amp * std::sin(angle) * 1.41421356f;

        float phaseA = voice.phaseA, phaseB = voice.phaseB, phaseSub = voice.phaseSub;
        float ic1 = voice.low, ic2 = voice.band;
        for (int i = 0; i < frames; ++i) {
            float input;
            switch (sound) {
                case Hollow: {
                    // Two square waves, each made of a saw minus the same saw half a turn on.
                    const float halfA = phaseA + 0.5f - (phaseA >= 0.5f ? 1.0f : 0.0f);
                    const float halfB = phaseB + 0.5f - (phaseB >= 0.5f ? 1.0f : 0.0f);
                    input = 0.3f * (saw(phaseA, stepA) - saw(halfA, stepA) + saw(phaseB, stepB) - saw(halfB, stepB));
                    break;
                }
                case Organ:
                    // Pipes: the note, its octave, the fifth above that and two octaves, a second rank
                    // beside it, and two small high pipes that tone pulls out.
                    input = 0.5f * sine(phaseA) + 0.28f * sine(2.0f * phaseA) + 0.16f * sine(3.0f * phaseA) +
                            0.1f * sine(4.0f * phaseA) + 0.22f * sine(phaseB) +
                            pipes * (sine(6.0f * phaseA) + 0.6f * sine(8.0f * phaseB));
                    break;
                case Shimmer: input = 0.8f * sine(wrap(phaseA + bend * sine(phaseB))); break;
                case Pure:
                    // Sines only. Tone adds the octaves above the note, which are sines too.
                    input = 0.75f * sine(phaseA) + 0.25f * sine(phaseB) +
                            octaves * (sine(2.0f * phaseB) + 0.4f * sine(4.0f * phaseA));
                    break;
                default: input = 0.5f * (saw(phaseA, stepA) + saw(phaseB, stepB)); break;
            }
            if (v == 0) input += sub * sine(phaseSub);
            phaseA += stepA;
            phaseA -= phaseA >= 1.0f ? 1.0f : 0.0f;
            phaseB += stepB;
            phaseB -= phaseB >= 1.0f ? 1.0f : 0.0f;
            phaseSub += stepSub;
            phaseSub -= phaseSub >= 1.0f ? 1.0f : 0.0f;

            // State variable low-pass (trapezoidal), stable at any cutoff.
            const float v3 = input - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;

            const float gain = gainStart + gainStep * static_cast<float>(i);
            left[i] += v2 * gainLeft * gain;
            right[i] += v2 * gainRight * gain;
        }
        voice.phaseA = phaseA;
        voice.phaseB = phaseB;
        voice.phaseSub = phaseSub;
        voice.low = std::fabs(ic1) < 1e-15f ? 0.0f : ic1;
        voice.band = std::fabs(ic2) < 1e-15f ? 0.0f : ic2;
    }
}

void Drift::renderBells(float* left, float* right, int frames) {
    for (BellVoice& bell : bells_) {
        if (!bell.active) continue;
        const float attackStep = 1.0f / (0.004f * kSampleRate);
        if (bell.sound == Pluck) {
            // A saw behind a low-pass that starts far above the note and sinks towards it.
            const float perMultiple = kTwoPi * bell.carrierStep;
            for (int i = 0; i < frames; ++i) {
                const float open = std::min(0.9f, perMultiple * (1.5f + bell.index));
                bell.filter += open * (saw(bell.carrier, bell.carrierStep) - bell.filter);
                const float value = bell.filter * bell.amp * bell.attack;
                left[i] += value * bell.gainLeft;
                right[i] += value * bell.gainRight;

                bell.carrier += bell.carrierStep;
                bell.carrier -= bell.carrier >= 1.0f ? 1.0f : 0.0f;
                bell.attack = std::min(1.0f, bell.attack + attackStep);
                bell.amp *= bell.ampDecay;
                bell.index *= bell.indexDecay;
            }
            if (std::fabs(bell.filter) < 1e-15f) bell.filter = 0.0f;
        } else if (bell.sound == Drop) {
            // A sine that starts above its note and falls onto it within a blink.
            for (int i = 0; i < frames; ++i) {
                const float value = sine(bell.carrier) * bell.amp * bell.attack;
                left[i] += value * bell.gainLeft;
                right[i] += value * bell.gainRight;

                bell.carrier += bell.carrierStep * (1.0f + bell.index);
                bell.carrier -= bell.carrier >= 1.0f ? 1.0f : 0.0f;
                bell.attack = std::min(1.0f, bell.attack + attackStep);
                bell.amp *= bell.ampDecay;
                bell.index *= bell.indexDecay;
            }
        } else {
            // Bell, glass and mallet: one sine bends another, less and less as the note rings.
            for (int i = 0; i < frames; ++i) {
                const float modulation = sine(bell.modulator) * bell.index;
                const float value = sine(wrap(bell.carrier + modulation * 0.159f)) * bell.amp * bell.attack;
                left[i] += value * bell.gainLeft;
                right[i] += value * bell.gainRight;

                bell.carrier += bell.carrierStep;
                bell.carrier -= bell.carrier >= 1.0f ? 1.0f : 0.0f;
                bell.modulator += bell.modulatorStep;
                bell.modulator -= bell.modulator >= 1.0f ? 1.0f : 0.0f;
                bell.attack = std::min(1.0f, bell.attack + attackStep);
                bell.amp *= bell.ampDecay;
                bell.index *= bell.indexDecay;
            }
        }
        if (bell.amp < 1e-4f) bell.active = false;
    }
}

// Four delay lines that feed into each other through a Hadamard matrix, with
// a low-pass in the loop so the tail darkens as it fades. Three all-pass
// filters smear the input first, so single bells do not ring metallic.
void Drift::renderHaze(float* left, float* right, int frames) {
    const float haze = static_cast<float>(haze_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float seconds = static_cast<float>(frames) / kSampleRate;
    hazeMix_ += (haze - hazeMix_) * (1.0f - std::exp(-seconds / 0.3f));

    const float decayTime = 1.2f + 10.0f * hazeMix_ * hazeMix_;  // seconds to fade by 60 dB
    float feedback[kHazeLines];
    for (int l = 0; l < kHazeLines; ++l) {
        feedback[l] = std::pow(10.0f, -3.0f * static_cast<float>(hazeLength_[l]) / (decayTime * kSampleRate));
    }
    const float wet = 0.85f * hazeMix_;
    const float dry = 1.0f - 0.35f * hazeMix_;
    const float damping = 0.35f;

    float* buffer = hazeBuffer_.data();
    float* diffuser = buffer + kHazeLines * kHazeLineSize;  // the last line holds the three all-passes
    const int diffuserOffsets[3] = {0, 512, 1536};
    const int mask = hazeMask_;
    int write = hazeWrite_;

    for (int i = 0; i < frames; ++i) {
        float input = 0.5f * (left[i] + right[i]);
        for (int d = 0; d < 3; ++d) {
            float* line = diffuser + diffuserOffsets[d];
            const int length = kDiffuserLengths[d];
            const int position = write % length;
            const float delayed = line[position];
            const float stored = input + delayed * kDiffuserGain;
            line[position] = stored;
            input = delayed - stored * kDiffuserGain;
        }

        float out[kHazeLines];
        for (int l = 0; l < kHazeLines; ++l) {
            const float value = buffer[hazeOffset_[l] + ((write - hazeLength_[l]) & mask)];
            hazeDamp_[l] += (value - hazeDamp_[l]) * (1.0f - damping);
            out[l] = hazeDamp_[l];
        }
        const float s01 = out[0] + out[1], d01 = out[0] - out[1];
        const float s23 = out[2] + out[3], d23 = out[2] - out[3];
        const float mixed[kHazeLines] = {s01 + s23, d01 + d23, s01 - s23, d01 - d23};
        for (int l = 0; l < kHazeLines; ++l) {
            buffer[hazeOffset_[l] + (write & mask)] = input + 0.5f * mixed[l] * feedback[l];
        }

        const float wetLeft = (out[0] + out[2]) * 0.6f;
        const float wetRight = (out[1] + out[3]) * 0.6f;
        left[i] = left[i] * dry + wetLeft * wet;
        right[i] = right[i] * dry + wetRight * wet;
        ++write;
    }
    hazeWrite_ = write & 0x3FFFFFFF;  // keeps the counter from overflowing
    for (float& value : hazeDamp_) {
        if (std::fabs(value) < 1e-15f) value = 0.0f;
    }
}

void Drift::publish() {
    for (int i = 0; i < kMaxFireflies; ++i) {
        const Firefly& fly = flies_[static_cast<size_t>(i)];
        const size_t base = static_cast<size_t>(i) * 4;
        fireflyView_[base].store(fly.x, std::memory_order_relaxed);
        fireflyView_[base + 1].store(fly.y, std::memory_order_relaxed);
        fireflyView_[base + 2].store(fly.glow, std::memory_order_relaxed);
        fireflyView_[base + 3].store(fly.presence, std::memory_order_relaxed);
    }
    droneLevel_.store(fade_, std::memory_order_relaxed);
}

void Drift::render(float* out, int frames) {
    bool played = false;
    Note note;
    while (notes_.pop(note)) {
        startBell(note.rung, note.velocity, note.pan);
        played = true;
    }

    const bool on = on_.load(std::memory_order_relaxed);
    bool anyBell = played;
    for (const BellVoice& bell : bells_) anyBell = anyBell || bell.active;
    bool anyFirefly = false;
    for (const Firefly& fly : flies_) anyFirefly = anyFirefly || fly.presence > 0.001f;

    // Nothing sounds and the haze has died away: skip the work entirely.
    const int hazeTail = 12 * kSampleRate;
    if (!on && fade_ < 1e-4f && !anyBell && !anyFirefly && quietFrames_ > hazeTail) {
        fade_ = 0.0f;
        publish();
        return;
    }

    const float level = static_cast<float>(level_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float droneGain = 0.55f * level * std::sqrt(level);

    int done = 0;
    while (done < frames) {
        const int count = std::min(kChunk, frames - done);
        const float seconds = static_cast<float>(count) / kSampleRate;
        const bool silent = fade_ <= 0.0f;  // asked before the fade moves: the drone made no sound until now
        // Fade in over about three seconds, out over about four.
        fade_ += ((on ? 1.0f : 0.0f) - fade_) * (1.0f - std::exp(-seconds / (on ? 1.0f : 1.4f)));
        if (!on && fade_ < 1e-4f) fade_ = 0.0f;

        updateFireflies(seconds);

        // Another drone sound was chosen: the drone dips to silence in about
        // 30 ms, swaps, and comes back, which is quicker than a click is loud.
        const int wantedSound = clampInt(droneSound_.load(std::memory_order_relaxed), 0, kNumDroneSounds - 1);
        if (silent) {
            droneSoundNow_ = wantedSound;  // nothing to hide the swap from
            droneSoundFade_ = 1.0f;
        }
        const float dipStart = droneSoundFade_;
        const float dipStep = seconds / 0.03f;
        droneSoundFade_ =
            wantedSound != droneSoundNow_ ? std::max(0.0f, dipStart - dipStep) : std::min(1.0f, dipStart + dipStep);

        std::fill(dryLeft_, dryLeft_ + count, 0.0f);
        std::fill(dryRight_, dryRight_ + count, 0.0f);
        const float droneNow = droneGain * fade_ * fade_;
        if (fade_ > 0.0f) renderDrone(dryLeft_, dryRight_, count, droneNow * dipStart, droneNow * droneSoundFade_);
        if (droneSoundFade_ <= 0.0f) droneSoundNow_ = wantedSound;
        bool sounding = fade_ > 0.0f;
        for (const BellVoice& bell : bells_) sounding = sounding || bell.active;
        renderBells(dryLeft_, dryRight_, count);
        quietFrames_ = sounding ? 0 : std::min(quietFrames_ + count, 1 << 30);
        renderHaze(dryLeft_, dryRight_, count);

        float* target = out + static_cast<size_t>(done) * 2;
        for (int i = 0; i < count; ++i) {
            target[2 * i] += dryLeft_[i];
            target[2 * i + 1] += dryRight_[i];
        }
        done += count;
    }
    publish();
}

}  // namespace siu
