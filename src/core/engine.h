// The audio engine: pads, voices, the step sequencer and its clock.
//
// Threading model
// ---------------
// render() runs on the audio thread and owns the clock, so sequenced steps
// land on the exact sample. Everything else may be called from the UI thread:
//
//  * Events that must happen in order (pad hits, play, stop) travel through a
//    lock-free queue. (A pad hit that the audio thread finds itself needs no
//    queue: see playPad().)
//  * Settings, mixer levels and pattern data are plain atomics that both
//    threads may read and write at any time. Level changes glide over about
//    10 ms on the audio thread, so moving a fader never clicks.
//
// render() never allocates, locks or does I/O.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

#include "core/config.h"
#include "core/drift.h"
#include "core/limiter.h"
#include "core/sample.h"
#include "core/spsc_queue.h"
#include "core/sway.h"

namespace siu {

struct Step {
    uint8_t velocity = 0;  // 0 means no hit, otherwise 1..127
    int8_t pitch = 0;      // semitones, -kMaxStepPitch..kMaxStepPitch

    bool on() const { return velocity > 0; }
};

// The mixer's group faders. Every pad also has its own fader (see padLevel).
enum class Bus : int {
    Drums = 0,  // all pads together, whoever plays them
    Drift,      // the ambient machine: drone, bells and haze
    Sway,       // the instrument for two hands: chords, reeds and their echo
    Click,      // the metronome
    Main,       // everything, before the limiter
};
constexpr int kNumBuses = 5;

// The gain of a fader level: 0 is silent, kUnityMixLevel is 1. Levels follow
// a square curve, so the steps sound even: level 4 is about -12 dB, 10 about +4 dB.
float mixGain(int level);

class Engine {
public:
    Engine();

    // ---- Pads -------------------------------------------------------------
    // The sample must stay alive for as long as the engine may play it.
    void setPadSample(int pad, const Sample* sample);
    const Sample* padSample(int pad) const;

    void setPadPan(int pad, float pan);  // -1 left .. 1 right
    void setPadPitch(int pad, float semitones);
    void setPadDecay(int pad, float decay);  // 1 plays the whole sample, lower values fade it sooner
    void setPadChokeGroup(int pad, uint8_t group);
    float padPan(int pad) const;
    float padPitch(int pad) const;
    float padDecay(int pad) const;
    uint8_t padChokeGroup(int pad) const;

    // ---- Pattern data -----------------------------------------------------
    Step step(int pattern, int pad, int index) const;
    void setStep(int pattern, int pad, int index, Step value);
    void clearTrack(int pattern, int pad);
    void clearPattern(int pattern);
    bool trackHasSteps(int pattern, int pad) const;
    bool patternHasSteps(int pattern) const;

    // ---- Transport and settings (UI thread) ---------------------------------
    void triggerPad(int pad, float velocity);  // velocity 0..1
    void play();
    void stop();
    void togglePlay();
    // Switches pattern. While playing, the change waits for the next bar line.
    void requestPattern(int pattern);

    void setTempo(float bpm);
    float tempo() const;
    void setSwing(float swing);
    float swing() const;
    void setRecording(bool on);  // while playing, pad hits are written into the pattern
    bool recording() const;
    void setMetronome(bool on);
    bool metronome() const;

    // ---- Mixer (UI thread) ----------------------------------------------------
    // Levels are 0..kMaxMixLevel and clamped, kUnityMixLevel is the default.
    void setPadLevel(int pad, int level);
    int padLevel(int pad) const;
    void setBusLevel(Bus bus, int level);
    int busLevel(Bus bus) const;
    void resetMix();  // every fader back to kUnityMixLevel

    // ---- State published by the audio thread --------------------------------
    bool playing() const;
    int currentPattern() const;
    int queuedPattern() const;                // -1 when no change is pending
    int currentStep() const;                  // the step that fired last, -1 when stopped
    float barPosition() const;                // 0..kNumSteps, moves smoothly while playing
    uint32_t padTriggerCount(int pad) const;  // goes up by one for every voice started
    float padTriggerVelocity(int pad) const;  // velocity of the latest trigger, 0..1
    float peakLevel() const;                  // output peak of the latest block
    float busPeak(Bus bus) const;             // peak of a bus after its fader, latest block
    int activeVoices() const;

    // ---- The ambient machine ------------------------------------------------
    // Plays under the pads and the sequencer. See core/drift.h.
    Drift& drift() { return drift_; }
    const Drift& drift() const { return drift_; }

    // ---- The instrument for two hands ----------------------------------------
    // Plays chords and notes in drift's key and scale. See core/sway.h.
    Sway& sway() { return sway_; }
    const Sway& sway() const { return sway_; }

    // ---- Audio thread -------------------------------------------------------
    // Fills `frames` frames of interleaved stereo float audio at kSampleRate.
    void render(float* out, int frames);

    // A hit that sounds with the very next frame render() makes: for the
    // thread that calls render(), between two calls, when it has found the
    // hit itself (see app/quick_pads.h). `record` stands in for recording():
    // the caller knows whether this hit belongs into the pattern.
    void playPad(int pad, float velocity, bool record);

    // What render() hands out is this many frames behind the clock: the time
    // the limiter needs to see a loud moment coming.
    static constexpr int kLatencyFrames = Limiter::kLookahead;

private:
    struct Pad {
        std::atomic<const Sample*> sample{nullptr};
        std::atomic<int> level{kUnityMixLevel};
        std::atomic<float> pan{0.0f};
        std::atomic<float> pitch{0.0f};
        std::atomic<float> decay{1.0f};
        std::atomic<uint8_t> chokeGroup{0};
        std::atomic<uint32_t> triggerCount{0};
        std::atomic<float> triggerVelocity{0.0f};
    };

    struct Voice {
        const Sample* sample = nullptr;
        double position = 0.0;  // in source frames
        double rate = 1.0;      // source frames per output frame
        float gainLeft = 0.0f;
        float gainRight = 0.0f;
        float envelope = 1.0f;
        float envelopeStep = 1.0f;  // multiplied in every frame
        float level = 1.0f;         // the pad's fader, glides towards the current setting
        int release = -1;           // frames left of the fade-out, -1 while sounding
        int pad = -1;
        uint8_t chokeGroup = 0;
        uint64_t startedAt = 0;
        bool active = false;
    };

    enum class CommandType : uint8_t { PadOn, Play, Stop };
    struct Command {
        CommandType type = CommandType::PadOn;
        uint8_t pad = 0;
        float velocity = 0.0f;
    };

    static bool validPad(int pad) { return pad >= 0 && pad < kNumPads; }
    static bool validCell(int pattern, int pad, int index) {
        return pattern >= 0 && pattern < kNumPatterns && validPad(pad) && index >= 0 && index < kNumSteps;
    }
    static double stepTime(int index, double swing);

    void handleCommands();
    void hitPad(int pad, float velocity, bool record);
    void startTransport();
    void stopTransport();
    void fireStep();
    void recordHit(int pad, float velocity);
    void startVoice(int pad, float velocity, int pitch);
    void startClick(bool accent);
    void mixVoices(float* out, int frames);
    void mixClick(float* out, int frames);
    void addBus(Bus bus, float* out, const float* in, int frames, float& peak);
    void applyMaster(float* out, int frames);

    // Shared with the UI thread
    std::array<Pad, kNumPads> pads_;
    std::array<std::atomic<uint16_t>, kNumPatterns * kNumPads * kNumSteps> cells_;
    SpscQueue<Command, 256> commands_;

    std::atomic<float> tempo_{kDefaultTempo};
    std::atomic<float> swing_{0.5f};
    std::array<std::atomic<int>, kNumBuses> busLevels_;
    std::array<std::atomic<float>, kNumBuses> busPeaks_;
    std::atomic<bool> recording_{false};
    std::atomic<bool> metronome_{false};
    std::atomic<int> pattern_{0};
    std::atomic<int> queuedPattern_{-1};

    std::atomic<bool> playingFlag_{false};
    std::atomic<int> currentStep_{-1};
    std::atomic<float> barPosition_{0.0f};
    std::atomic<float> peak_{0.0f};
    std::atomic<int> activeVoices_{0};

    Drift drift_;
    Sway sway_{drift_};

    // Audio thread only
    std::array<Voice, kMaxVoices + kSpareVoices> voices_;
    std::array<int, kNumPads> skipOnce_;  // step a pad must not retrigger on, set by live recording
    bool playing_ = false;
    double position_ = 0.0;  // position in the bar, in steps
    int nextStep_ = 0;
    uint64_t clock_ = 0;  // counts started voices, used to find the oldest one
    Limiter limiter_;
    std::array<float, kNumBuses> busGains_;  // the bus faders, gliding towards their settings

    // Scratch for one chunk of rendering, so every bus can have its own fader.
    static constexpr int kChunk = 256;
    float busScratch_[kChunk * 2] = {};
    int clickFramesLeft_ = 0;
    float clickPhase_ = 0.0f;
    float clickFrequency_ = 0.0f;
    float clickGain_ = 0.0f;
};

}  // namespace siu
