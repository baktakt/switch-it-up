#include "app/audio_output.h"

#include <algorithm>

namespace siu {

bool AudioOutput::open(Engine& engine) {
    engine_ = &engine;
    mix_.assign(static_cast<size_t>(kBufferFrames) * 2, 0.0f);

    SDL_AudioSpec wanted;
    SDL_zero(wanted);
    wanted.freq = kSampleRate;
    wanted.format = AUDIO_S16SYS;  // what the Switch plays natively, so SDL has nothing to convert
    wanted.channels = 2;
    wanted.samples = kBufferFrames;
    wanted.callback = &AudioOutput::callback;
    wanted.userdata = this;

    device_ = SDL_OpenAudioDevice(nullptr, 0, &wanted, &spec_, 0);
    if (device_ == 0) return false;
    SDL_PauseAudioDevice(device_, 0);
    return true;
}

void AudioOutput::close() {
    if (device_ != 0) SDL_CloseAudioDevice(device_);
    device_ = 0;
}

void AudioOutput::callback(void* user, Uint8* stream, int bytes) {
    AudioOutput* self = static_cast<AudioOutput*>(user);
    Sint16* out = reinterpret_cast<Sint16*>(stream);
    int frames = bytes / static_cast<int>(2 * sizeof(Sint16));

    while (frames > 0) {
        const int count = std::min(frames, kBufferFrames);
        self->engine_->render(self->mix_.data(), count);
        for (int i = 0; i < count * 2; ++i) {
            const float value = std::max(-1.0f, std::min(1.0f, self->mix_[static_cast<size_t>(i)]));
            out[i] = static_cast<Sint16>(value * 32767.0f);
        }
        out += count * 2;
        frames -= count;
    }
}

}  // namespace siu
