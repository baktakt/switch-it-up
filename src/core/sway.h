// Sway: an instrument for two hands. One hand holds a chord of drift's key
// and scale, the other plucks ten reeds that are tuned to that chord, so
// every note fits. An echo follows the tempo, and an arpeggiator can pluck
// the reeds under the hand in time with the sequencer.
//
// It runs inside Engine::render, next to the pads and drift, and has its own
// group fader in the mixer.
//
// Threading follows the engine: settings and what the hands do are atomics
// the UI may change at any time, plucked notes travel through a lock-free
// queue, and the audio thread publishes which reeds rang so the screen can
// draw them. render() never allocates, locks or does I/O. The delay lines of
// the strings and the echo are allocated once, in the constructor.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

#include "core/drift.h"
#include "core/spsc_queue.h"

namespace siu {

namespace sway {

constexpr int kNumChords = 8;       // two layers of four: one for each direction of the d-pad
constexpr int kChordsPerLayer = 4;  // down, left, up, right
constexpr int kNumStrings = 10;     // the reeds
constexpr int kHandSize = 4;        // the reeds under the hand: one for each face button
constexpr int kMaxChordNotes = 4;
constexpr int kMaxPadNotes = kMaxChordNotes + 1;  // the chord and a bass note under it
constexpr int kPadVoices = 12;                    // more than a chord needs, so the last chord can fade under the next
constexpr int kPluckVoices = 14;                  // one for each reed, and a few that fade while their reed rings again
constexpr int kMinOctave = -1;
constexpr int kMaxOctave = 1;
constexpr int kMaxLevel = 10;  // the 0..10 settings: chord level, tone, echo
constexpr int kMaxLift = 12;   // semitones the chord can climb or sink
constexpr int kNumShapes = 3;
constexpr int kNumChordSounds = 4;
constexpr int kNumNoteSounds = 5;
constexpr int kNumArps = 5;
constexpr int kNumPaces = 3;

// One of the eight chords. `tones` are notes of the octave (c is 0, b is 11),
// the root first.
struct Chord {
    int count = 0;
    int8_t tones[kMaxChordNotes] = {};
    char name[16] = {};  // "am", "g7", "c/e"
};

// The chord in a slot. Slots 0..3 are the main chords of the scale, home
// first; slots 4..7 are a shade of each: the chord that shares most notes
// with it, and for home the same chord in another colour.
Chord chord(int key, int scaleIndex, int shape, int slot);

const char* shapeName(int index);       // "plain", "rich", "open"
const char* chordSoundName(int index);  // "warm", "hollow", "organ", "glass"
const char* noteSoundName(int index);   // "harp", "pick", "felt", "keys", "glow"
const char* arpName(int index);         // "off", "up", "down", "bounce", "scatter"
const char* paceName(int index);        // "4th", "8th", "16th"

// The MIDI note of a reed: the notes of the chord from the key note upwards.
// A reed moves by a step or two when the chord changes, never by a leap.
int stringNote(const Chord& chord, int key, int octave, int string);
bool stringIsRoot(const Chord& chord, int key, int octave, int string);

// The notes the chord holds: a bass note, then the chord in the octave that
// starts `lift` semitones above its usual place. Returns how many.
int padNotes(const Chord& chord, int key, int octave, int lift, int* notes);

}  // namespace sway

class Sway {
public:
    // Plays in the key and scale of `drift`, which must outlive it.
    explicit Sway(const Drift& drift);

    // ---- Settings (any thread), saved with the project ------------------------
    void setOctave(int octave);
    int octave() const;
    void setShape(int index);  // plain triads, rich chords with a seventh, open chords without a third
    int shape() const;
    void setChordSound(int index);
    int chordSound() const;
    void setChordLevel(int level);  // 0 leaves only the reeds
    int chordLevel() const;
    void setNoteSound(int index);
    int noteSound() const;
    void setTone(int tone);  // how bright it all is
    int tone() const;
    void setEcho(int echo);
    int echo() const;
    void setArp(int index);
    int arp() const;
    void setPace(int index);
    int pace() const;

    // ---- Playing (UI thread) ----------------------------------------------------
    // The chord sounds until releaseChord(). The reeds stay tuned to it after that.
    void holdChord(int slot);
    void releaseChord();
    bool chordHeld() const;
    int chordSlot() const;
    sway::Chord chordNow() const;  // the chord of that slot, in the key, scale and shape of this moment

    // Plucks a reed, velocity 0..1, after `delayFrames` frames: a strum sends
    // its notes in one go and spreads them out with the delay.
    void pluck(int string, float velocity, int delayFrames = 0);

    // A flat hand on the reeds: what rings stops, and notes plucked while it lies there are short.
    void setDamped(bool damped);
    bool damped() const;

    void setHandStart(int string);  // the first of the reeds under the hand: where the arp plays
    int handStart() const;
    void setBloom(float notes, float chord);  // -1..1 each: how far each hand is raised. 0 changes nothing
    void setLift(float lift);                 // -1..1: the chord sinks or climbs through its inversions
    void setShimmer(float amount);            // 0..1: a wobble of the pitch, from shaking

    // ---- Published by the audio thread ------------------------------------------
    uint32_t stringTriggerCount(int string) const;  // goes up every time a reed is plucked
    float stringTriggerVelocity(int string) const;  // velocity of the latest pluck
    float padLevel() const;                         // 0..1, how far the chord has faded in

    // ---- Audio thread -----------------------------------------------------------
    // The sequencer reached a 16th note. The engine calls this while it plays;
    // while it is stopped sway counts 16th notes itself, at the same tempo.
    void step(int index);
    // Adds `frames` frames of stereo audio to `out`.
    void render(float* out, int frames, double stepsPerFrame, double swing, bool playing);

private:
    struct PadVoice {
        int note = -1;
        float env = 0.0f;
        float phaseA = 0.0f, phaseB = 0.0f;
        float detune = 1.003f;
        float gainLeft = 0.0f, gainRight = 0.0f;
        bool gate = false;
        bool active = false;
    };

    // One ringing note. A harp, pick or felt note is a string: a short delay
    // line that feeds itself through a filter. Keys and glow are sine waves.
    struct PluckVoice {
        int sound = 0;
        int string = -1;
        int note = 0;
        float gainLeft = 0.0f, gainRight = 0.0f;
        float attack = 1.0f, attackStep = 0.0f;
        float fade = 1.0f, fadeStep = 0.0f;  // a damped note fades to nothing
        float level = 0.0f;                  // peak of the latest block, to find the quietest voice
        uint64_t startedAt = 0;
        bool active = false;
        // strings
        int length = 0, write = 0;
        float allpass = 0.0f, allpassIn = 0.0f, allpassOut = 0.0f;
        float damp = 0.0f, dampIn = 0.0f, loss = 1.0f;
        // keys and glow
        float carrier = 0.0f, modulator = 0.0f, carrierStep = 0.0f, modulatorStep = 0.0f;
        float amp = 0.0f, ampDecay = 1.0f;
        float index = 0.0f, indexDecay = 1.0f, indexFloor = 0.0f;
    };

    struct PluckCommand {
        int8_t string = 0;
        float velocity = 0.0f;
        int32_t delay = 0;
    };

    float random();  // 0..1
    void refreshChord();
    void startPluck(int string, float velocity);
    void arpNote(int index);
    void renderBlock(float* out, int frames, double stepsPerFrame);
    void renderPad(float* left, float* right, int frames, bool held);
    void renderPlucks(float* left, float* right, int frames);
    void renderWobble(float* left, float* right, int frames);
    void renderEcho(float* left, float* right, int frames, double stepsPerFrame);
    bool silent() const;

    const Drift& drift_;

    // Shared with the UI thread
    std::atomic<int> octave_{0};
    std::atomic<int> shape_{0};
    std::atomic<int> chordSound_{0};
    std::atomic<int> chordLevel_{5};
    std::atomic<int> noteSound_{0};
    std::atomic<int> tone_{6};
    std::atomic<int> echo_{4};
    std::atomic<int> arp_{0};
    std::atomic<int> pace_{1};
    std::atomic<int> chordSlot_{0};
    std::atomic<bool> chordHeld_{false};
    std::atomic<bool> damped_{false};
    std::atomic<int> handStart_{3};
    std::atomic<float> noteBloom_{0.0f};
    std::atomic<float> chordBloom_{0.0f};
    std::atomic<float> lift_{0.0f};
    std::atomic<float> shimmer_{0.0f};
    SpscQueue<PluckCommand, 64> plucks_;

    std::array<std::atomic<uint32_t>, sway::kNumStrings> stringTriggers_;
    std::array<std::atomic<float>, sway::kNumStrings> stringVelocities_;
    std::atomic<float> padLevel_{0.0f};

    // Audio thread only
    static constexpr int kMaxPending = 32;
    static constexpr int kBlock = 64;  // frames between two looks at the settings

    std::array<PadVoice, sway::kPadVoices> pad_;
    std::array<PluckVoice, sway::kPluckVoices> voices_;
    std::vector<float> lines_;  // the delay lines of the strings, one after the other
    std::array<PluckCommand, kMaxPending> pending_;
    int pendingCount_ = 0;

    sway::Chord chordNow_;
    uint32_t chordId_ = 0xFFFFFFFFu;  // key, scale, shape and slot of chordNow_, packed
    int keyNow_ = 0, octaveNow_ = 0;

    float noteBloomNow_ = 0.0f, chordBloomNow_ = 0.0f, shimmerNow_ = 0.0f;
    int liftNow_ = 0;  // semitones, follows lift_ a step at a time
    int padSoundNow_ = 0;
    float padSoundFade_ = 1.0f;  // dips to 0 while the chord changes its sound
    float padGain_ = 0.0f;
    float padLow_[2] = {}, padBand_[2] = {};    // the filter all chord notes share, left and right
    float noteLow_[2] = {}, noteBand_[2] = {};  // and the one all plucked notes share

    std::vector<float> wobble_;  // a few milliseconds of both channels, read at a point that swings
    int wobbleWrite_ = 0;
    float wobblePhase_ = 0.0f;
    float wobbleDepth_ = 0.0f;
    bool wobbleUsed_ = false;  // something was written to it since it was last emptied

    std::vector<float> echoLines_;  // left, then right
    int echoWrite_ = 0;
    float echoDelay_ = 0.0f;  // frames, glides when the tempo changes
    float echoSend_ = 0.0f;
    float echoLow_[2] = {}, echoHigh_[2] = {};
    int echoQuiet_ = 1 << 30;  // frames since anything went round the echo
    int quietFrames_ = 1 << 30;

    bool wasPlaying_ = false;
    bool wasHeld_ = false;
    bool wasDamped_ = false;
    double freePosition_ = 0.0;  // the clock sway keeps while the sequencer is stopped, in steps
    int freeNext_ = 0;
    int arpCount_ = 0;
    int lastScatter_ = -1;
    int lastTick_ = 0;
    int framesSinceTick_ = 1 << 30;
    uint32_t seed_ = 0x2545F491u;
    uint64_t clock_ = 0;

    float scratchLeft_[kBlock] = {}, scratchRight_[kBlock] = {};
    float busLeft_[kBlock] = {}, busRight_[kBlock] = {};
    float excite_[1024] = {};
};

}  // namespace siu
