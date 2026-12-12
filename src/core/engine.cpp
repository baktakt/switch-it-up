#include "core/engine.h"

#include <algorithm>
#include <cmath>

namespace siu {
namespace {

constexpr int kReleaseFrames = 144;  // 3 ms fade for choked and stolen voices
constexpr int kClickFrames = kSampleRate * 30 / 1000;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kMainHeadroom = 0.8f;  // the main fader at unity, leaves room before the limiter
// Per frame: faders glide to a new level over about 10 ms.
const float kFaderGlide = 1.0f - std::exp(-1.0f / (0.01f * kSampleRate));

// Written so that a NaN comes out as `low` instead of passing through.
template <typename T>
T clampTo(T value, T low, T high) {
    return value > low ? (value < high ? value : high) : low;
}

// Stores a setting within its limits. A NaN or an infinity, from a damaged
// file for example, is ignored: one of those in the clock would stall it.
void storeSetting(std::atomic<float>& target, float value, float low, float high) {
    if (std::isfinite(value)) target.store(clampTo(value, low, high));
}

uint16_t packStep(Step step) { return static_cast<uint16_t>(step.velocity | (static_cast<uint8_t>(step.pitch) << 8)); }

Step unpackStep(uint16_t cell) {
    Step step;
    step.velocity = static_cast<uint8_t>(cell & 0xFF);
    step.pitch = static_cast<int8_t>(cell >> 8);
    return step;
}

int clampLevel(int level) { return clampTo(level, 0, kMaxMixLevel); }

float busGainFor(Bus bus, int level) { return mixGain(level) * (bus == Bus::Main ? kMainHeadroom : 1.0f); }

int cellIndex(int pattern, int pad, int index) { return (pattern * kNumPads + pad) * kNumSteps + index; }

}  // namespace

float mixGain(int level) {
    const float x = static_cast<float>(clampLevel(level)) / static_cast<float>(kUnityMixLevel);
    return x * x;
}

Engine::Engine() {
    for (auto& cell : cells_) cell.store(0, std::memory_order_relaxed);
    skipOnce_.fill(-1);
    for (int bus = 0; bus < kNumBuses; ++bus) {
        busLevels_[bus].store(kUnityMixLevel, std::memory_order_relaxed);
        busPeaks_[bus].store(0.0f, std::memory_order_relaxed);
        busGains_[bus] = busGainFor(static_cast<Bus>(bus), kUnityMixLevel);
    }
}

// ---- Pads -------------------------------------------------------------------

void Engine::setPadSample(int pad, const Sample* sample) {
    if (validPad(pad)) pads_[pad].sample.store(sample, std::memory_order_release);
}

const Sample* Engine::padSample(int pad) const {
    return validPad(pad) ? pads_[pad].sample.load(std::memory_order_acquire) : nullptr;
}

void Engine::setPadPan(int pad, float pan) {
    if (validPad(pad)) storeSetting(pads_[pad].pan, pan, -1.0f, 1.0f);
}
void Engine::setPadPitch(int pad, float semitones) {
    if (validPad(pad)) storeSetting(pads_[pad].pitch, semitones, -48.0f, 48.0f);
}
void Engine::setPadDecay(int pad, float decay) {
    if (validPad(pad)) storeSetting(pads_[pad].decay, decay, 0.0f, 1.0f);
}
void Engine::setPadChokeGroup(int pad, uint8_t group) {
    if (validPad(pad)) pads_[pad].chokeGroup.store(group);
}
float Engine::padPan(int pad) const { return validPad(pad) ? pads_[pad].pan.load() : 0.0f; }
float Engine::padPitch(int pad) const { return validPad(pad) ? pads_[pad].pitch.load() : 0.0f; }
float Engine::padDecay(int pad) const { return validPad(pad) ? pads_[pad].decay.load() : 1.0f; }
uint8_t Engine::padChokeGroup(int pad) const { return validPad(pad) ? pads_[pad].chokeGroup.load() : 0; }

// ---- Pattern data -------------------------------------------------------------

Step Engine::step(int pattern, int pad, int index) const {
    if (!validCell(pattern, pad, index)) return Step{};
    return unpackStep(cells_[cellIndex(pattern, pad, index)].load(std::memory_order_relaxed));
}

void Engine::setStep(int pattern, int pad, int index, Step value) {
    if (!validCell(pattern, pad, index)) return;
    value.velocity = std::min<uint8_t>(value.velocity, 127);
    value.pitch = static_cast<int8_t>(clampTo<int>(value.pitch, -kMaxStepPitch, kMaxStepPitch));
    cells_[cellIndex(pattern, pad, index)].store(packStep(value), std::memory_order_relaxed);
}

void Engine::clearTrack(int pattern, int pad) {
    for (int index = 0; index < kNumSteps; ++index) setStep(pattern, pad, index, Step{});
}

void Engine::clearPattern(int pattern) {
    for (int pad = 0; pad < kNumPads; ++pad) clearTrack(pattern, pad);
}

bool Engine::trackHasSteps(int pattern, int pad) const {
    for (int index = 0; index < kNumSteps; ++index) {
        if (step(pattern, pad, index).on()) return true;
    }
    return false;
}

bool Engine::patternHasSteps(int pattern) const {
    for (int pad = 0; pad < kNumPads; ++pad) {
        if (trackHasSteps(pattern, pad)) return true;
    }
    return false;
}

// ---- Transport and settings -----------------------------------------------------

void Engine::triggerPad(int pad, float velocity) {
    if (!validPad(pad)) return;
    Command command;
    command.type = CommandType::PadOn;
    command.pad = static_cast<uint8_t>(pad);
    command.velocity = clampTo(velocity, 0.0f, 1.0f);
    commands_.push(command);
}

void Engine::play() {
    Command command;
    command.type = CommandType::Play;
    commands_.push(command);
}

void Engine::stop() {
    Command command;
    command.type = CommandType::Stop;
    commands_.push(command);
}

void Engine::togglePlay() {
    if (playing()) {
        stop();
    } else {
        play();
    }
}

void Engine::requestPattern(int pattern) {
    if (pattern < 0 || pattern >= kNumPatterns) return;
    queuedPattern_.store(pattern == pattern_.load() ? -1 : pattern);
}

void Engine::setTempo(float bpm) { storeSetting(tempo_, bpm, kMinTempo, kMaxTempo); }
float Engine::tempo() const { return tempo_.load(); }
void Engine::setSwing(float swing) { storeSetting(swing_, swing, kMinSwing, kMaxSwing); }
float Engine::swing() const { return swing_.load(); }
void Engine::setRecording(bool on) { recording_.store(on); }
bool Engine::recording() const { return recording_.load(); }
void Engine::setMetronome(bool on) { metronome_.store(on); }
bool Engine::metronome() const { return metronome_.load(); }

// ---- Mixer ---------------------------------------------------------------------------

void Engine::setPadLevel(int pad, int level) {
    if (validPad(pad)) pads_[pad].level.store(clampLevel(level));
}
int Engine::padLevel(int pad) const { return validPad(pad) ? pads_[pad].level.load() : 0; }

void Engine::setBusLevel(Bus bus, int level) {
    const int index = static_cast<int>(bus);
    if (index >= 0 && index < kNumBuses) busLevels_[index].store(clampLevel(level));
}
int Engine::busLevel(Bus bus) const {
    const int index = static_cast<int>(bus);
    return index >= 0 && index < kNumBuses ? busLevels_[index].load() : 0;
}

void Engine::resetMix() {
    for (int pad = 0; pad < kNumPads; ++pad) setPadLevel(pad, kUnityMixLevel);
    for (int bus = 0; bus < kNumBuses; ++bus) setBusLevel(static_cast<Bus>(bus), kUnityMixLevel);
}

// ---- Published state ---------------------------------------------------------------

bool Engine::playing() const { return playingFlag_.load(); }
int Engine::currentPattern() const { return pattern_.load(); }
int Engine::queuedPattern() const { return queuedPattern_.load(); }
int Engine::currentStep() const { return currentStep_.load(); }
float Engine::barPosition() const { return barPosition_.load(); }
uint32_t Engine::padTriggerCount(int pad) const {
    return validPad(pad) ? pads_[pad].triggerCount.load(std::memory_order_relaxed) : 0;
}
float Engine::padTriggerVelocity(int pad) const {
    return validPad(pad) ? pads_[pad].triggerVelocity.load(std::memory_order_relaxed) : 0.0f;
}
float Engine::peakLevel() const { return peak_.load(); }
float Engine::busPeak(Bus bus) const {
    const int index = static_cast<int>(bus);
    return index >= 0 && index < kNumBuses ? busPeaks_[index].load(std::memory_order_relaxed) : 0.0f;
}
int Engine::activeVoices() const { return activeVoices_.load(); }

// ---- Audio thread --------------------------------------------------------------------

// Where a step sits in the bar, in steps. Swing pushes every second 16th later.
double Engine::stepTime(int index, double swing) {
    if (index % 2 == 0) return static_cast<double>(index);
    return static_cast<double>(index - 1) + 2.0 * swing;
}

void Engine::render(float* out, int frames) {
    std::fill(out, out + static_cast<size_t>(frames) * 2, 0.0f);
    handleCommands();

    if (!playing_) {
        // Nothing to wait for: a requested pattern takes over right away.
        const int queued = queuedPattern_.load();
        if (queued >= 0) {
            pattern_.store(queued);
            queuedPattern_.store(-1);
        }
    }

    const double stepsPerFrame = static_cast<double>(tempo_.load()) * 4.0 / (60.0 * kSampleRate);
    const double swing = swing_.load();

    float drumsPeak = 0.0f, clickPeak = 0.0f, driftPeak = 0.0f, swayPeak = 0.0f;
    int done = 0;
    while (done < frames) {
        int count = std::min(frames - done, kChunk);
        if (playing_) {
            const double framesLeft = (stepTime(nextStep_, swing) - position_) / stepsPerFrame;
            const int untilStep = static_cast<int>(std::ceil(framesLeft - 1e-6));
            if (untilStep <= 0) {
                fireStep();
                continue;
            }
            count = std::min(count, untilStep);
        }
        float* target = out + static_cast<size_t>(done) * 2;
        const size_t samples = static_cast<size_t>(count) * 2;
        std::fill(busScratch_, busScratch_ + samples, 0.0f);
        mixVoices(busScratch_, count);
        addBus(Bus::Drums, target, busScratch_, count, drumsPeak);
        std::fill(busScratch_, busScratch_ + samples, 0.0f);
        mixClick(busScratch_, count);
        addBus(Bus::Click, target, busScratch_, count, clickPeak);
        // Sway is rendered here, between two steps, so its arpeggio starts on the sample too.
        std::fill(busScratch_, busScratch_ + samples, 0.0f);
        sway_.render(busScratch_, count, stepsPerFrame, swing, playing_);
        addBus(Bus::Sway, target, busScratch_, count, swayPeak);
        if (playing_) position_ += count * stepsPerFrame;
        done += count;
    }

    for (done = 0; done < frames; done += kChunk) {
        const int count = std::min(frames - done, kChunk);
        std::fill(busScratch_, busScratch_ + static_cast<size_t>(count) * 2, 0.0f);
        drift_.render(busScratch_, count);
        addBus(Bus::Drift, out + static_cast<size_t>(done) * 2, busScratch_, count, driftPeak);
    }
    busPeaks_[static_cast<int>(Bus::Drums)].store(drumsPeak, std::memory_order_relaxed);
    busPeaks_[static_cast<int>(Bus::Click)].store(clickPeak, std::memory_order_relaxed);
    busPeaks_[static_cast<int>(Bus::Drift)].store(driftPeak, std::memory_order_relaxed);
    busPeaks_[static_cast<int>(Bus::Sway)].store(swayPeak, std::memory_order_relaxed);
    applyMaster(out, frames);

    int active = 0;
    for (const Voice& voice : voices_) active += voice.active ? 1 : 0;
    activeVoices_.store(active, std::memory_order_relaxed);
    barPosition_.store(playing_ ? static_cast<float>(position_) : 0.0f, std::memory_order_relaxed);
}

void Engine::playPad(int pad, float velocity, bool record) {
    if (!validPad(pad)) return;
    // What the UI asked for before this hit comes before it: a beat that was just started is running.
    handleCommands();
    hitPad(pad, clampTo(velocity, 0.0f, 1.0f), record);
}

void Engine::hitPad(int pad, float velocity, bool record) {
    startVoice(pad, velocity, 0);
    if (playing_ && record) recordHit(pad, velocity);
}

void Engine::handleCommands() {
    Command command;
    while (commands_.pop(command)) {
        switch (command.type) {
            case CommandType::PadOn: hitPad(command.pad, command.velocity, recording_.load()); break;
            case CommandType::Play:
                if (!playing_) startTransport();
                break;
            case CommandType::Stop:
                if (playing_) stopTransport();
                break;
        }
    }
}

void Engine::startTransport() {
    playing_ = true;
    position_ = 0.0;
    nextStep_ = 0;
    skipOnce_.fill(-1);
    playingFlag_.store(true);
}

void Engine::stopTransport() {
    playing_ = false;
    skipOnce_.fill(-1);
    currentStep_.store(-1);
    playingFlag_.store(false);
}

void Engine::fireStep() {
    if (nextStep_ >= kNumSteps) {
        // Bar line: wrap around and take over a waiting pattern change.
        position_ -= kNumSteps;
        nextStep_ = 0;
        const int queued = queuedPattern_.load();
        if (queued >= 0) {
            pattern_.store(queued);
            queuedPattern_.store(-1);
        }
        return;
    }

    const int index = nextStep_;
    const int pattern = pattern_.load();
    for (int pad = 0; pad < kNumPads; ++pad) {
        if (skipOnce_[pad] == index) {
            skipOnce_[pad] = -1;  // this hit was just played live, don't double it
            continue;
        }
        const Step step = unpackStep(cells_[cellIndex(pattern, pad, index)].load(std::memory_order_relaxed));
        if (step.on()) startVoice(pad, step.velocity / 127.0f, step.pitch);
    }
    if (index % 4 == 0 && metronome_.load()) startClick(index == 0);
    sway_.step(index);

    currentStep_.store(index);
    nextStep_ = index + 1;
}

// Writes a live hit into the pattern, snapped to the nearest step.
void Engine::recordHit(int pad, float velocity) {
    const double swing = swing_.load();
    const int previous = nextStep_ - 1;
    const double sincePrevious = previous >= 0 ? position_ - stepTime(previous, swing) : 1e9;
    const double untilNext = stepTime(nextStep_, swing) - position_;

    int pattern = pattern_.load();
    int index = previous;
    if (untilNext < sincePrevious) {
        // The hit belongs to a step that has not fired yet.
        index = nextStep_ % kNumSteps;
        if (nextStep_ >= kNumSteps) {
            const int queued = queuedPattern_.load();
            if (queued >= 0) pattern = queued;
        }
        skipOnce_[pad] = index;
    }

    Step step;
    step.velocity = static_cast<uint8_t>(clampTo<int>(static_cast<int>(std::lround(velocity * 127.0f)), 1, 127));
    setStep(pattern, pad, index, step);
}

void Engine::startVoice(int pad, float velocity, int pitch) {
    Pad& source = pads_[pad];
    const Sample* sample = source.sample.load(std::memory_order_acquire);
    if (!sample || sample->empty()) return;

    source.triggerVelocity.store(velocity, std::memory_order_relaxed);
    source.triggerCount.fetch_add(1, std::memory_order_relaxed);

    const uint8_t chokeGroup = source.chokeGroup.load(std::memory_order_relaxed);
    Voice* slot = nullptr;
    Voice* oldest = nullptr;
    int sounding = 0;
    for (Voice& voice : voices_) {
        if (!voice.active) {
            if (!slot) slot = &voice;
            continue;
        }
        if (voice.release >= 0) continue;
        // A pad cuts its own previous hit, and so does anything in its choke group.
        if (voice.pad == pad || (chokeGroup != 0 && voice.chokeGroup == chokeGroup)) {
            voice.release = kReleaseFrames;
            continue;
        }
        ++sounding;
        if (!oldest || voice.startedAt < oldest->startedAt) oldest = &voice;
    }
    if (sounding >= kMaxVoices && oldest) oldest->release = kReleaseFrames;
    if (!slot) {
        // Every slot is busy: reuse the fading voice that is closest to silence.
        for (Voice& voice : voices_) {
            if (voice.release >= 0 && (!slot || voice.release < slot->release)) slot = &voice;
        }
        if (!slot) slot = &voices_[0];
    }

    const float gain = std::pow(clampTo(velocity, 0.0f, 1.0f), 1.7f);
    const float pan = source.pan.load(std::memory_order_relaxed);
    const float semitones = source.pitch.load(std::memory_order_relaxed) + static_cast<float>(pitch);
    const float decay = source.decay.load(std::memory_order_relaxed);

    Voice& voice = *slot;
    voice.sample = sample;
    voice.position = 0.0;
    voice.rate = static_cast<double>(sample->rate) / kSampleRate * std::pow(2.0, semitones / 12.0);
    if (sample->channels == 1) {
        // Equal power pan for mono sources.
        const float angle = (pan + 1.0f) * 0.25f * 3.14159265f;
        voice.gainLeft = gain * std::cos(angle) * 1.41421356f;
        voice.gainRight = gain * std::sin(angle) * 1.41421356f;
    } else {
        // Balance for stereo sources.
        voice.gainLeft = gain * std::min(1.0f, 1.0f - pan);
        voice.gainRight = gain * std::min(1.0f, 1.0f + pan);
    }
    voice.envelope = 1.0f;
    if (decay < 0.999f) {
        const float seconds = 0.02f + decay * decay * 2.0f;
        voice.envelopeStep = std::exp(-1.0f / (seconds * kSampleRate));
    } else {
        voice.envelopeStep = 1.0f;
    }
    voice.level = mixGain(source.level.load(std::memory_order_relaxed));
    voice.release = -1;
    voice.pad = pad;
    voice.chokeGroup = chokeGroup;
    voice.startedAt = ++clock_;
    voice.active = true;
}

void Engine::startClick(bool accent) {
    clickFramesLeft_ = kClickFrames;
    clickPhase_ = 0.0f;
    clickFrequency_ = accent ? 1760.0f : 1320.0f;
    clickGain_ = accent ? 0.5f : 0.3f;
}

void Engine::mixVoices(float* out, int frames) {
    for (Voice& voice : voices_) {
        if (!voice.active) continue;
        const float* data = voice.sample->data.data();
        const int length = voice.sample->frames();
        const bool stereo = voice.sample->channels == 2;
        const float level = mixGain(pads_[voice.pad].level.load(std::memory_order_relaxed));

        for (int i = 0; i < frames; ++i) {
            const int index = static_cast<int>(voice.position);
            if (index >= length) {
                voice.active = false;
                break;
            }
            const int next = index + 1 < length ? index + 1 : index;
            const float fraction = static_cast<float>(voice.position - index);

            float left, right;
            if (stereo) {
                left = data[2 * index] + (data[2 * next] - data[2 * index]) * fraction;
                right = data[2 * index + 1] + (data[2 * next + 1] - data[2 * index + 1]) * fraction;
            } else {
                left = right = data[index] + (data[next] - data[index]) * fraction;
            }

            voice.level += (level - voice.level) * kFaderGlide;
            float gain = voice.envelope * voice.level;
            if (voice.release >= 0) {
                if (voice.release == 0) {
                    voice.active = false;
                    break;
                }
                gain *= static_cast<float>(voice.release) * (1.0f / kReleaseFrames);
                --voice.release;
            }

            out[2 * i] += left * voice.gainLeft * gain;
            out[2 * i + 1] += right * voice.gainRight * gain;

            voice.envelope *= voice.envelopeStep;
            if (voice.envelope < 1e-4f) {
                voice.active = false;
                break;
            }
            voice.position += voice.rate;
        }
    }
}

void Engine::mixClick(float* out, int frames) {
    if (clickFramesLeft_ <= 0) return;
    const float phaseStep = kTwoPi * clickFrequency_ / kSampleRate;
    for (int i = 0; i < frames && clickFramesLeft_ > 0; ++i, --clickFramesLeft_) {
        const float fade = static_cast<float>(clickFramesLeft_) * (1.0f / kClickFrames);
        const float value = std::sin(clickPhase_) * fade * fade * clickGain_;
        clickPhase_ += phaseStep;
        out[2 * i] += value;
        out[2 * i + 1] += value;
    }
}

// Adds a bus to the mix through its fader and measures what comes out.
void Engine::addBus(Bus bus, float* out, const float* in, int frames, float& peak) {
    const int index = static_cast<int>(bus);
    const float target = busGainFor(bus, busLevels_[index].load(std::memory_order_relaxed));
    float gain = busGains_[index];
    for (int i = 0; i < frames; ++i) {
        gain += (target - gain) * kFaderGlide;
        const float left = in[2 * i] * gain;
        const float right = in[2 * i + 1] * gain;
        out[2 * i] += left;
        out[2 * i + 1] += right;
        peak = std::max(peak, std::max(std::fabs(left), std::fabs(right)));
    }
    if (std::fabs(target - gain) < 1e-4f) gain = target;  // about -80 dB away: done
    busGains_[index] = gain;
}

// The main fader, then the limiter: the output can never pass the limiter's
// ceiling, no matter how many pads are hit at once. See core/limiter.h.
void Engine::applyMaster(float* out, int frames) {
    const int main = static_cast<int>(Bus::Main);
    const float target = busGainFor(Bus::Main, busLevels_[main].load(std::memory_order_relaxed));
    float gain = busGains_[main];
    for (int i = 0; i < frames; ++i) {
        gain += (target - gain) * kFaderGlide;
        out[2 * i] *= gain;
        out[2 * i + 1] *= gain;
    }
    if (std::fabs(target - gain) < 1e-4f) gain = target;  // about -80 dB away: done
    busGains_[main] = gain;

    limiter_.process(out, frames);

    float blockPeak = 0.0f;
    for (int i = 0; i < frames * 2; ++i) blockPeak = std::max(blockPeak, std::fabs(out[i]));
    busPeaks_[main].store(blockPeak, std::memory_order_relaxed);
    peak_.store(blockPeak, std::memory_order_relaxed);
}

}  // namespace siu
