#include "app/audio_output.h"

#include <algorithm>
#include <cstring>

#include "platform/platform.h"

namespace siu {
namespace {

// A tick of the device's sound system: the time one piece plays.
constexpr uint64_t kTickNanoseconds = 1000000000ull * platform::kDirectAudioPieceFrames / kSampleRate;
// How long the feeding thread waits for a tick before it looks whether it should stop.
constexpr int kWaitMilliseconds = 100;
// This many waits in a row without a tick, two seconds, and the system has stopped ticking.
constexpr int kMostSilentWaits = 20;
// This many exchanges in a row that the system refused, and it will not take the sound.
constexpr int kMostRefusals = 10;

uint64_t toNanoseconds(uint64_t counter, uint64_t frequency) {
    return counter / frequency * 1000000000ull + counter % frequency * 1000000000ull / frequency;
}

}  // namespace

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

bool AudioOutput::openDirect(Engine& engine, std::string& problem) {
    close();
    if (!platform::directAudioOpen(problem)) return false;
    engine_ = &engine;
    bufferFrames_ = platform::kDirectAudioPieceFrames;
    mix_.assign(static_cast<size_t>(kChunkFrames) * 2, 0.0f);
    feed_.reset();
    quickPadsRead_ = quickPads_ && platform::quickInputAvailable();
    for (std::atomic<uint32_t>& value : shared_) value.store(0);
    feedQuit_.store(false);
    feedThread_ = SDL_CreateThread(&AudioOutput::feedMain, "sound feed", this);
    if (!feedThread_) {
        problem = SDL_GetError();
        platform::directAudioClose();
        return false;
    }
    return true;
}

void AudioOutput::close() {
    if (device_ != 0) SDL_CloseAudioDevice(device_);  // returns once the audio thread has stopped
    device_ = 0;
    if (feedThread_) {
        feedQuit_.store(true);
        SDL_WaitThread(feedThread_, nullptr);  // at most one wait for a tick away
        feedThread_ = nullptr;
        platform::directAudioClose();
    }
}

uint64_t AudioOutput::clockNanoseconds() {
    return toNanoseconds(SDL_GetPerformanceCounter(), SDL_GetPerformanceFrequency());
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

AudioOutput::DirectState AudioOutput::directState() const {
    DirectState state;
    state.gaveUp = static_cast<AudioFeed::GaveUp>(shared_[kGaveUp].load());
    state.measured = shared_[kMeasured].load() != 0;
    state.newsDelay = static_cast<int>(shared_[kNewsDelay].load());
    state.shortestNewsDelay = static_cast<int>(shared_[kShortestNewsDelay].load());
    state.ahead = static_cast<int>(shared_[kAhead].load());
    state.holes = shared_[kHoles].load();
    state.emptyTicks = shared_[kEmptyTicks].load();
    state.lateWakes = shared_[kLateWakes].load();
    state.latestWake = static_cast<int>(shared_[kLatestWake].load());
    state.pauses = shared_[kPauses].load();
    state.raised = shared_[kRaised].load();
    state.behind = shared_[kBehind].load();
    state.early = shared_[kEarly].load();
    state.slowTurns = shared_[kSlowTurns].load();
    state.longestTurn = static_cast<double>(shared_[kLongestTurnMicros].load()) / 1e6;
    return state;
}

// Notes a request for the UI thread, see latestRequest(). The count is odd while the two
// values change. (All of these are plain atomic stores: nothing here can wait.)
void AudioOutput::noteRequest(int frames, uint64_t ticks) {
    const uint32_t sequence = requestCount_.load();
    requestCount_.store(sequence + 1);
    requestFrames_.store(asked_);
    requestTicks_.store(ticks);
    requestCount_.store(sequence + 2);
    asked_ += static_cast<uint64_t>(frames);
}

void AudioOutput::render(Sint16* out, int frames) {
    while (frames > 0) {
        const int count = std::min(frames, kChunkFrames);
        engine_->render(mix_.data(), count);
        for (int i = 0; i < count * 2; ++i) {
            const float value = std::max(-1.0f, std::min(1.0f, mix_[static_cast<size_t>(i)]));
            out[i] = static_cast<Sint16>(value * 32767.0f);
        }
        out += count * 2;
        frames -= count;
    }
}

void AudioOutput::callback(void* user, Uint8* stream, int bytes) {
    AudioOutput* self = static_cast<AudioOutput*>(user);
    if (!self->threadGreeted_) {
        self->threadGreeted_ = true;
        platform::audioThreadStarted();
    }
    const int frames = bytes / static_cast<int>(2 * sizeof(Sint16));
    self->noteRequest(frames, SDL_GetPerformanceCounter());
    self->render(reinterpret_cast<Sint16*>(stream), frames);
}

int AudioOutput::feedMain(void* user) {
    static_cast<AudioOutput*>(user)->feedLoop();
    return 0;
}

// The thread of the direct way. Every tick of the device's sound system wakes it. It looks
// at the pads, asks the system how far it is, lets the feed decide how many pieces that
// calls for, renders them and hands them over. Like every audio thread it must not wait
// for anything else: no allocation, no locks, no files, no log.
void AudioOutput::feedLoop() {
    platform::audioThreadStarted();
    const uint64_t frequency = SDL_GetPerformanceFrequency();
    TickClock clock(kTickNanoseconds);
    int ticks = 0;  // since the feed was asked last
    int silentWaits = 0;
    int refusals = 0;
    bool counting = false;  // the feed counts from what the system had played before it got anything
    uint32_t slowTurns = 0;
    uint64_t longestTurn = 0;  // nanoseconds

    while (!feedQuit_.load() && feed_.gaveUp() == AudioFeed::GaveUp::No) {
        if (!platform::directAudioWait(kWaitMilliseconds)) {
            if (++silentWaits >= kMostSilentWaits) feed_.giveUp(AudioFeed::GaveUp::NoTicks);
            publish(slowTurns, longestTurn);
            continue;
        }
        silentWaits = 0;
        const uint64_t wokeAt = SDL_GetPerformanceCounter();
        ticks += clock.wake(toNanoseconds(wokeAt, frequency));

        // The pads first. A hit that is there now sounds in the piece that is rendered next,
        // without waiting for the UI to find it: see app/quick_pads.h.
        if (quickPadsRead_ && quickPads_->beginTurn()) {
            QuickSample sample;
            platform::readQuickInput(sample);
            QuickPads::Hit hits[QuickPads::kMaxHits];
            const int count = quickPads_->turn(sample, toNanoseconds(wokeAt, frequency), engine_->recording(), hits);
            for (int i = 0; i < count; ++i) engine_->playPad(hits[i].pad, hits[i].velocity, hits[i].record);
        }

        // The news first: only with it the feed can tell what is missing.
        uint32_t played = 0;
        int room = 0;
        bool taken = platform::directAudioUpdate(played, room);
        int queued = 0;
        if (taken) {
            if (!counting) {
                counting = true;
                feed_.reset(played);
            }
            const int pieces = feed_.step(played, ticks, room);
            ticks = 0;
            // While the feed is still measuring, its pieces are silence: the engine stands
            // still for that twentieth of a second, and whatever is played meanwhile sounds
            // as a whole right after it.
            const bool sound = feed_.measured();
            if (sound && pieces > 0) noteRequest(pieces * platform::kDirectAudioPieceFrames, wokeAt);
            for (; queued < pieces; ++queued) {
                int16_t* piece = platform::directAudioPiece();
                if (!piece) break;
                if (sound) {
                    render(piece, platform::kDirectAudioPieceFrames);
                } else {
                    std::memset(piece, 0, platform::kDirectAudioPieceFrames * 2 * sizeof(int16_t));
                }
                if (!platform::directAudioQueue()) break;
            }
            // Room that was promised and then not there: the feed's count is off from here on.
            if (queued < pieces) feed_.giveUp(AudioFeed::GaveUp::Refused);
            if (queued > 0) taken = platform::directAudioUpdate(played, room);
        }
        refusals = taken ? 0 : refusals + 1;
        if (refusals >= kMostRefusals) feed_.giveUp(AudioFeed::GaveUp::Refused);

        // How long all of that took. When the system has ticked in the meantime, the pieces
        // were late for the tick they were meant for, and the feed has to know.
        const uint64_t doneAt = SDL_GetPerformanceCounter();
        longestTurn = std::max(longestTurn, toNanoseconds(doneAt - wokeAt, frequency));
        const int late = clock.passed(toNanoseconds(doneAt, frequency));
        if (queued > 0 && late > 0) {
            feed_.lateHandOver(late);
            ++slowTurns;
        }
        publish(slowTurns, longestTurn);
    }
    publish(slowTurns, longestTurn);
}

void AudioOutput::publish(uint32_t slowTurns, uint64_t longestTurn) {
    shared_[kMeasured].store(feed_.measured() ? 1 : 0);
    shared_[kNewsDelay].store(static_cast<uint32_t>(feed_.newsDelay()));
    shared_[kShortestNewsDelay].store(static_cast<uint32_t>(feed_.shortestNewsDelay()));
    shared_[kAhead].store(static_cast<uint32_t>(feed_.ahead()));
    shared_[kHoles].store(feed_.holes());
    shared_[kEmptyTicks].store(feed_.emptyTicks());
    shared_[kLateWakes].store(feed_.lateWakes());
    shared_[kLatestWake].store(static_cast<uint32_t>(feed_.latestWake()));
    shared_[kPauses].store(feed_.pauses());
    shared_[kRaised].store(feed_.raised());
    shared_[kBehind].store(feed_.behind());
    shared_[kEarly].store(feed_.early());
    shared_[kSlowTurns].store(slowTurns);
    shared_[kLongestTurnMicros].store(static_cast<uint32_t>(std::min<uint64_t>(longestTurn / 1000, 0xFFFFFFFFu)));
    // Last, so that whoever sees it has the numbers that led to it.
    shared_[kGaveUp].store(static_cast<uint32_t>(feed_.gaveUp()));
}

}  // namespace siu
