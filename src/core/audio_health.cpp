#include "core/audio_health.h"

#include <algorithm>

#include "core/config.h"

namespace siu {

void AudioHealth::startWindow(uint64_t framesBefore, double askedAt) {
    windowFrames_ = framesBefore;
    windowStart_ = askedAt;
}

bool AudioHealth::update(uint64_t framesBefore, double askedAt, double now) {
    // A clock or a counter that runs backwards means something was restarted: begin again.
    // So does a long pause between two calls: the window it fell into is thrown away.
    const bool paused = started_ && now - lastCall_ > kLongestPause;
    lastCall_ = now;
    if (!started_ || paused || askedAt < windowStart_ || framesBefore < windowFrames_) {
        started_ = true;
        startWindow(framesBefore, askedAt);
        return false;
    }
    // A window runs from one request of the card to a later one, so no part of a buffer is counted.
    const double elapsed = askedAt - windowStart_;
    if (elapsed < kWindowSeconds) return false;

    const double share = static_cast<double>(framesBefore - windowFrames_) / (elapsed * kSampleRate);
    startWindow(framesBefore, askedAt);
    if (!settled_) {
        settled_ = true;
        return false;
    }

    ++windows_;
    latestShare_ = share;
    lowestShare_ = std::min(lowestShare_, share);
    if (share >= kShortShare) {
        shortInARow_ = 0;
        return false;
    }
    ++shortWindows_;
    if (++shortInARow_ < kWindowsToReact) return false;
    shortInARow_ = 0;
    return true;
}

void AudioHealth::reset() { *this = AudioHealth(); }

bool validAudioBuffer(int frames) {
    return frames >= kMinAudioBuffer && frames <= kMaxAudioBuffer && (frames & (frames - 1)) == 0;
}

}  // namespace siu
