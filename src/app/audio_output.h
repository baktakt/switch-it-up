// Connects the engine to the sound card. There are two ways.
//
// Through SDL, which every device has: SDL's audio thread asks for a buffer
// of sound whenever the card wants one. On the Switch, SDL's audio driver
// sits on top of the system's audio renderer, and has to make its buffers
// long to keep that fed (see platform::audioBufferFrames()).
//
// Directly, where a device offers it (see platform::directAudioOpen()): a
// thread of this class hands the device's sound system small pieces at the
// pace it plays them, and AudioFeed (core/audio_feed.h) says how many. A hit
// is heard sooner that way. When it does not hold up, directState() says so,
// and the caller closes it and opens the other way.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <SDL.h>

#include "app/quick_pads.h"
#include "core/audio_feed.h"
#include "core/engine.h"

namespace siu {

class AudioOutput {
public:
    // Through SDL. `bufferFrames` is how many frames the sound card asks for
    // at a time, a power of two. Smaller means less delay between a hit and
    // its sound, but every buffer has to reach the card before the one in
    // front of it has run dry. platform::audioBufferFrames() knows what a
    // device can take.
    bool open(Engine& engine, int bufferFrames);
    // Directly. False when the device has no such way, or when it could not
    // be set up: `problem` then says why, and is empty for a device without.
    bool openDirect(Engine& engine, std::string& problem);
    void close();

    // The pads that do not wait for the picture (see app/quick_pads.h), or
    // null. Where the device can be read by the thread of the direct way,
    // that thread takes a turn with them at every tick. Call it while closed.
    void setQuickPads(QuickPads* pads) { quickPads_ = pads; }
    // The time now on the clock those turns are counted by, in nanoseconds.
    static uint64_t clockNanoseconds();
    bool isOpen() const { return device_ != 0 || feedThread_ != nullptr; }
    bool direct() const { return feedThread_ != nullptr; }
    // What the sound card agreed to. Only meaningful while open through SDL.
    const SDL_AudioSpec& spec() const { return spec_; }
    int bufferFrames() const { return bufferFrames_; }

    // The latest request for sound: how many frames had been asked for
    // before, and when it came, in seconds of SDL's performance counter. A
    // healthy card asks for kSampleRate frames every second: see AudioHealth.
    // False as long as nothing has been asked for.
    bool latestRequest(uint64_t& framesBefore, double& askedAt) const;

    // How the direct way is doing, for the UI thread.
    struct DirectState {
        AudioFeed::GaveUp gaveUp = AudioFeed::GaveUp::No;  // anything else: close it and use SDL
        bool measured = false;                             // the numbers below mean something
        int newsDelay = 0;          // ticks until the system tells that a piece was played, the longest seen...
        int shortestNewsDelay = 0;  // ...and the shortest
        int ahead = 0;              // pieces kept on their way
        uint32_t holes = 0;         // times the system ran out of sound, or played none for another reason
        uint32_t emptyTicks = 0;    // ticks without sound, all holes together
        uint32_t lateWakes = 0;     // times the thread woke up a tick or more late...
        int latestWake = 0;         // ...and the worst of them, in ticks
        uint32_t pauses = 0;        // times the app was away
        uint32_t raised = 0;        // times a piece more was put on the way
        uint32_t behind = 0;        // pieces the system had not played when the feed's books say it should have...
        uint32_t early = 0;         // ...and pieces it had played sooner than they allow: 0 and 0 if all is as assumed
        uint32_t slowTurns = 0;     // times the pieces were handed over a tick or more after the wake-up
        double longestTurn = 0.0;   // the longest that rendering and handing over ever took, in seconds
    };
    DirectState directState() const;

private:
    static void callback(void* user, Uint8* stream, int bytes);
    static int feedMain(void* user);
    void feedLoop();
    void publish(uint32_t slowTurns, uint64_t longestTurn);
    void noteRequest(int frames, uint64_t ticks);
    void render(Sint16* out, int frames);

    // The engine renders in pieces of this size at most, whatever is asked for.
    static constexpr int kChunkFrames = 512;

    Engine* engine_ = nullptr;
    SDL_AudioDeviceID device_ = 0;
    SDL_AudioSpec spec_ = {};
    int bufferFrames_ = 0;
    std::vector<float> mix_;
    bool threadGreeted_ = false;  // audio thread only: has the platform seen this thread yet?
    uint64_t asked_ = 0;          // audio thread only: frames asked for so far

    // The direct way: its thread, and what only that thread touches while it runs.
    SDL_Thread* feedThread_ = nullptr;
    std::atomic<bool> feedQuit_{false};
    AudioFeed feed_;
    QuickPads* quickPads_ = nullptr;
    bool quickPadsRead_ = false;  // this device lets the thread read the buttons

    // The latest request, written by the audio thread and read by the UI
    // thread. The count goes odd while the two values are being written, so
    // a reader can tell that it caught a matching pair.
    std::atomic<uint32_t> requestCount_{0};
    std::atomic<uint64_t> requestFrames_{0};
    std::atomic<uint64_t> requestTicks_{0};

    // The state of the direct way, written by its thread and read by the UI
    // thread, one number at a time: they are for the log and need not match.
    enum Shared {
        kGaveUp,
        kMeasured,
        kNewsDelay,
        kShortestNewsDelay,
        kAhead,
        kHoles,
        kEmptyTicks,
        kLateWakes,
        kLatestWake,
        kPauses,
        kRaised,
        kBehind,
        kEarly,
        kSlowTurns,
        kLongestTurnMicros,
        kSharedCount
    };
    std::atomic<uint32_t> shared_[kSharedCount] = {};
};

}  // namespace siu
