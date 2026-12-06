// Connects the engine to the sound card through SDL.
// On the Switch, SDL's audio driver sits on top of the system's audren service.
#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include <SDL.h>

#include "core/engine.h"

namespace siu {

class AudioOutput {
public:
    // `bufferFrames` is how many frames the sound card asks for at a time, a
    // power of two. Smaller means less delay between a hit and its sound, but
    // every buffer has to reach the card before the one in front of it has
    // run dry. platform::audioBufferFrames() knows what a device can take.
    bool open(Engine& engine, int bufferFrames);
    void close();
    bool isOpen() const { return device_ != 0; }
    // What the sound card agreed to. Only meaningful while open.
    const SDL_AudioSpec& spec() const { return spec_; }
    int bufferFrames() const { return bufferFrames_; }

    // The latest request of the sound card: how many frames it had asked for
    // before, and when it came, in seconds of SDL's performance counter. A
    // healthy card asks for kSampleRate frames every second: see AudioHealth.
    // False as long as the card has not asked for anything.
    bool latestRequest(uint64_t& framesBefore, double& askedAt) const;

private:
    static void callback(void* user, Uint8* stream, int bytes);

    // The engine renders in pieces of this size, whatever the card asks for.
    static constexpr int kChunkFrames = 512;

    Engine* engine_ = nullptr;
    SDL_AudioDeviceID device_ = 0;
    SDL_AudioSpec spec_ = {};
    int bufferFrames_ = 0;
    std::vector<float> mix_;
    bool threadGreeted_ = false;  // audio thread only: has the platform seen this thread yet?
    uint64_t asked_ = 0;          // audio thread only: frames asked for so far

    // The latest request, written by the audio thread and read by the UI
    // thread. The count goes odd while the two values are being written, so
    // a reader can tell that it caught a matching pair.
    std::atomic<uint32_t> requestCount_{0};
    std::atomic<uint64_t> requestFrames_{0};
    std::atomic<uint64_t> requestTicks_{0};
};

}  // namespace siu
