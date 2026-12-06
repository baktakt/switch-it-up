// Drift: the ambient machine. A drone that holds a chord of the chosen key
// and scale, fireflies that wander over a ladder of scale notes and ring a
// soft bell when they glow, and a haze (reverb) that blurs it all together.
//
// It runs inside Engine::render, next to the pads and the sequencer, so a
// drone keeps going while you play drums on top of it.
//
// Threading follows the engine: settings are atomics the UI may change at any
// time, notes played by hand travel through a lock-free queue, and the audio
// thread publishes where the fireflies are so the screen can draw them.
// render() never allocates, locks or does I/O. The delay lines of the haze
// are allocated once, in the constructor.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

#include "core/spsc_queue.h"

namespace siu {

namespace drift {

constexpr int kNumScales = 8;
constexpr int kMaxScaleNotes = 7;
constexpr int kMaxRungs = 2 * kMaxScaleNotes + 1;  // two octaves of the scale and the root on top
constexpr int kMaxFireflies = 6;
constexpr int kDroneVoices = 4;
constexpr int kBellVoices = 10;
constexpr int kMinOctave = -1;
constexpr int kMaxOctave = 1;
constexpr int kMaxLevel = 10;  // the 0..10 settings: level, tone, motion, wander, sparkle, haze
constexpr int kNumDroneSounds = 5;
constexpr int kNumBellSounds = 5;

struct Scale {
    const char* name;
    int count;
    int8_t semitones[kMaxScaleNotes];
};

const Scale& scale(int index);
const char* keyName(int key);  // "c", "c#" ... "b"

// What the drone and the bells can sound like. Sound 0 of each is the one
// the machine was born with.
const char* droneSoundName(int index);  // "warm", "hollow", "organ", "shimmer", "pure"
const char* bellSoundName(int index);   // "bell", "glass", "mallet", "pluck", "drop"

// Number of notes on the ladder for a scale: two octaves plus the top root.
int rungCount(int scaleIndex);
// The MIDI note of a rung. Rung 0 is the root one octave above the drone.
int rungNote(int key, int scaleIndex, int octave, int rung);
// The MIDI note of the drone's root.
int droneRoot(int key, int octave);

}  // namespace drift

class Drift {
public:
    Drift();

    // ---- Settings (any thread) ----------------------------------------------
    void setOn(bool on);  // the drone and the fireflies fade in and out over a few seconds
    bool on() const;
    void setKey(int key);  // 0 is c, 11 is b
    int key() const;
    void setScale(int index);
    int scale() const;
    void setOctave(int octave);
    int octave() const;
    void setLevel(int level);  // drone volume, 0..10
    int level() const;
    void setTone(int tone);  // how bright the drone is
    int tone() const;
    void setMotion(int motion);  // how much the drone breathes and moves
    int motion() const;
    void setFireflies(int count);  // 0..kMaxFireflies
    int fireflies() const;
    void setWander(int wander);  // how fast the fireflies move and glow
    int wander() const;
    void setSparkle(int sparkle);  // bell volume
    int sparkle() const;
    void setHaze(int haze);  // reverb amount and size
    int haze() const;
    // What the drone is made of. Goes round in a circle, like key and scale.
    // A change while the drone plays dips its volume for a moment instead of clicking.
    void setDroneSound(int index);
    int droneSound() const;
    // What a firefly or a finger rings. Notes that already ring keep their sound.
    void setBellSound(int index);
    int bellSound() const;

    // Plays a bell on a rung of the ladder, velocity 0..1. Works with the
    // drone off too.
    void playRung(int rung, float velocity, float pan = 0.0f);

    // ---- Published by the audio thread --------------------------------------
    struct FireflyView {
        float x = 0.5f, y = 0.5f;  // 0..1 inside the pond, y grows downwards
        float glow = 0.0f;         // 1 right after it rang, fades to 0
        bool visible = false;
    };
    FireflyView firefly(int index) const;
    uint32_t rungTriggerCount(int rung) const;  // goes up every time a rung rings
    float droneLevel() const;                   // 0..1, how far the drone has faded in
    float breath(int voice) const;              // -1..1, the slow movement of each drone voice

    // ---- Audio thread ---------------------------------------------------------
    // Adds `frames` frames of stereo audio to `out`.
    void render(float* out, int frames);

private:
    struct DroneVoice {
        float note = 0.0f;  // current pitch in MIDI notes, glides towards the target
        float phaseA = 0.0f, phaseB = 0.0f, phaseSub = 0.0f;
        float lfoPhase = 0.0f, lfoRate = 0.0f;
        float low = 0.0f, band = 0.0f;  // state of the filter
        float pan = 0.0f;
        bool started = false;
    };

    // One ringing note. The first three bell sounds are two sine waves, one
    // bending the other (FM); `index` is how hard. The pluck is a saw wave
    // behind a filter that closes, the drop a sine that falls onto its note:
    // for those, `index` is how open the filter is or how far above the note.
    struct BellVoice {
        float carrier = 0.0f, modulator = 0.0f;  // phases, 0..1
        float carrierStep = 0.0f, modulatorStep = 0.0f;
        float amp = 0.0f, ampDecay = 1.0f;
        float index = 0.0f, indexDecay = 1.0f;
        float filter = 0.0f;  // pluck: the state of its low-pass
        float attack = 0.0f;
        int sound = 0;
        float gainLeft = 0.0f, gainRight = 0.0f;
        uint64_t startedAt = 0;
        bool active = false;
    };

    struct Firefly {
        float x = 0.5f, y = 0.5f, vx = 0.0f, vy = 0.0f;
        float phase = 0.0f, rate = 0.3f;
        float glow = 0.0f;
        float presence = 0.0f;  // fades in and out when the count changes
    };

    struct Note {
        int8_t rung = 0;
        float velocity = 0.0f;
        float pan = 0.0f;
    };

    float random();  // 0..1
    void startBell(int rung, float velocity, float pan);
    void updateFireflies(float seconds);
    void renderDrone(float* left, float* right, int frames, float gainStart, float gainEnd);
    void renderBells(float* left, float* right, int frames);
    void renderHaze(float* left, float* right, int frames);
    void publish();

    // Shared with the UI thread
    std::atomic<bool> on_{false};
    std::atomic<int> key_{0};
    std::atomic<int> scale_{1};
    std::atomic<int> octave_{0};
    std::atomic<int> level_{6};
    std::atomic<int> tone_{4};
    std::atomic<int> motion_{5};
    std::atomic<int> fireflies_{3};
    std::atomic<int> wander_{4};
    std::atomic<int> sparkle_{6};
    std::atomic<int> haze_{6};
    std::atomic<int> droneSound_{0};
    std::atomic<int> bellSound_{0};
    SpscQueue<Note, 64> notes_;

    std::array<std::atomic<float>, drift::kMaxFireflies * 4> fireflyView_;  // x, y, glow, presence
    std::array<std::atomic<uint32_t>, drift::kMaxRungs> rungTriggers_;
    std::array<std::atomic<float>, drift::kDroneVoices> breath_;
    std::atomic<float> droneLevel_{0.0f};

    // Audio thread only
    std::array<DroneVoice, drift::kDroneVoices> drone_;
    std::array<BellVoice, drift::kBellVoices> bells_;
    std::array<Firefly, drift::kMaxFireflies> flies_;
    float fade_ = 0.0f;            // drone and firefly volume, follows on_ slowly
    int droneSoundNow_ = 0;        // the drone sound being rendered, follows droneSound_
    float droneSoundFade_ = 1.0f;  // dips to 0 while the drone changes its sound
    float hazeMix_ = 0.0f;         // follows the haze setting smoothly
    uint32_t seed_ = 0x9E3779B9u;
    uint64_t clock_ = 0;
    int quietFrames_ = 0;  // frames of silence going into the haze, to know when its tail is gone

    // The haze: four delay lines that feed each other.
    static constexpr int kHazeLines = 4;
    std::vector<float> hazeBuffer_;
    int hazeLength_[kHazeLines] = {};
    int hazeOffset_[kHazeLines] = {};
    int hazeWrite_ = 0;
    int hazeMask_ = 0;
    float hazeDamp_[kHazeLines] = {};

    // Scratch for one chunk of rendering, so the parts can be mixed separately.
    static constexpr int kChunk = 128;
    float dryLeft_[kChunk] = {}, dryRight_[kChunk] = {};
};

}  // namespace siu
