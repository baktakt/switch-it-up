#include "app/audio_output.h"

#include <algorithm>

#include "platform/platform.h"

namespace siu {

bool AudioOutput::open(Engine& engine, int bufferFrames) {
    close();
    engine_ = &engine;
    bufferFrames_ = bufferFrames;
    mix_.assign(static_cast<size_t>(kChunkFrames) * 2, 0.0f);
    threadGreeted_ = false;  // SDL starts a new thread for every device it opens

    SDL_AudioSpec wanted;
    SDL_zero(wanted);
    wanted.freq = kSampleRate;
    wanted.format = AUDIO_S16SYS;  // what the Switch plays natively, so SDL has nothing to convert
    wanted.channels = 2;
    wanted.samples = static_cast<Uint16>(bufferFrames);
    wanted.callback = &AudioOutput::callback;
    wanted.userdata = this;

    device_ = SDL_OpenAudioDevice(nullptr, 0, &wanted, &spec_, 0);
    if (device_ == 0) return false;
    SDL_PauseAudioDevice(device_, 0);
    return true;
}

void AudioOutput::close() {
    if (device_ != 0) SDL_CloseAudioDevice(device_);  // returns once the audio thread has stopped
    device_ = 0;
}

bool AudioOutput::latestRequest(uint64_t& framesBefore, double& askedAt) const {
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const uint32_t before = requestCount_.load();
        if (before == 0) return false;  // nothing asked for yet
        if (before & 1u) continue;      // the audio thread is writing right now
        const uint64_t frames = requestFrames_.load();
        const uint64_t ticks = requestTicks_.load();
        if (requestCount_.load() != before) continue;  // it wrote in between: the pair may not match
        framesBefore = frames;
        askedAt = static_cast<double>(ticks) / static_cast<double>(SDL_GetPerformanceFrequency());
        return true;
    }
    return false;  // the audio thread was writing every single time: try again next frame
}

void AudioOutput::callback(void* user, Uint8* stream, int bytes) {
    AudioOutput* self = static_cast<AudioOutput*>(user);
    if (!self->threadGreeted_) {
        self->threadGreeted_ = true;
        platform::audioThreadStarted();
    }
    Sint16* out = reinterpret_cast<Sint16*>(stream);
    int frames = bytes / static_cast<int>(2 * sizeof(Sint16));

    // Note this request for the UI thread, see latestRequest(). The count is odd while the
    // two values change. (All of these are plain atomic stores: nothing here can wait.)
    const uint32_t sequence = self->requestCount_.load();
    self->requestCount_.store(sequence + 1);
    self->requestFrames_.store(self->asked_);
    self->requestTicks_.store(SDL_GetPerformanceCounter());
    self->requestCount_.store(sequence + 2);
    self->asked_ += static_cast<uint64_t>(frames);

    while (frames > 0) {
        const int count = std::min(frames, kChunkFrames);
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
