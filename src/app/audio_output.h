// Connects the engine to the sound card through SDL.
// On the Switch, SDL's audio driver sits on top of the system's audren service.
#pragma once

#include <vector>

#include <SDL.h>

#include "core/engine.h"

namespace siu {

class AudioOutput {
public:
    // Frames per callback. Smaller means less delay between a hit and its sound.
    static constexpr int kBufferFrames = 512;

    bool open(Engine& engine);
    void close();
    bool isOpen() const { return device_ != 0; }
    // What the sound card agreed to. Only meaningful while open.
    const SDL_AudioSpec& spec() const { return spec_; }

private:
    static void callback(void* user, Uint8* stream, int bytes);

    Engine* engine_ = nullptr;
    SDL_AudioDeviceID device_ = 0;
    SDL_AudioSpec spec_ = {};
    std::vector<float> mix_;
};

}  // namespace siu
