// The limiter at the end of the mix: it keeps the output under a ceiling
// without bending the waves.
//
// A mix of several sounds is often louder than a sound card can play. The
// simplest cure, turning a frame down the moment it is too loud, cuts the top
// off every wave that rises above the ceiling, and that is heard as
// distortion. This limiter knows what is coming instead:
//
//  * It delays the sound by kLookahead frames (2 ms) and uses that time to
//    turn the volume down smoothly before a loud frame arrives, in a curve
//    that is exactly at the right level when the frame is played.
//  * It holds the volume down for kHold frames (20 ms) after a peak. The
//    peaks of a bass note are that far apart, so the volume stays put from
//    one to the next instead of following every single wave.
//  * After that it lets the volume come back gradually.
//
// The output never passes the ceiling, whatever comes in. process() never
// allocates, locks or does I/O.
#pragma once

#include <array>
#include <cstdint>

#include "core/config.h"

namespace siu {

class Limiter {
public:
    static constexpr int kLookahead = 96;           // frames the output is behind the input: 2 ms
    static constexpr int kHold = kSampleRate / 50;  // frames the gain stays down after a peak: 20 ms
    static constexpr float kCeiling = 0.92f;        // no output frame is louder than this
    static constexpr float kReleaseSeconds = 0.1f;

    Limiter() { reset(); }

    // Forgets everything it heard: silence in the delay, the gain at 1.
    void reset();

    // Limits `frames` frames of interleaved stereo in place. What comes out
    // is what went in kLookahead frames earlier, turned down where needed.
    void process(float* stereo, int frames);

    // The gain of the latest frame: 1 while nothing is too loud.
    float gain() const { return gain_; }

private:
    // The two smoothing stages of the attack. Together they must not look
    // further back than the lookahead: kAttackA + kAttackB <= kLookahead + 2.
    static constexpr int kAttackA = kLookahead / 2;
    static constexpr int kAttackB = kLookahead / 2;
    // How long a loud frame keeps the gain down: from the moment it enters
    // the delay until kHold frames after it has been played.
    static constexpr int kWindow = kLookahead + kHold;
    static constexpr uint32_t kQueueSize = 2048;  // a power of two, larger than kWindow

    struct Need {
        uint32_t frame;  // when it was heard
        float gain;      // the gain that frame needs
    };

    std::array<float, kLookahead * 2> delay_;
    int delayAt_ = 0;

    // The lowest gain any frame of the last kWindow needs. The queue holds
    // the frames that still matter, the most demanding one in front.
    std::array<Need, kQueueSize> queue_;
    uint32_t queueFront_ = 0;
    uint32_t queueBack_ = 0;  // one past the newest entry
    uint32_t frame_ = 0;

    float released_ = 1.0f;  // that lowest gain, coming back slowly once a peak is over
    std::array<float, kAttackA> stageA_;
    std::array<float, kAttackB> stageB_;
    int stageAAt_ = 0;
    int stageBAt_ = 0;
    double sumA_ = 0.0;  // doubles: these sums run for hours and must not drift
    double sumB_ = 0.0;
    float gain_ = 1.0f;
};

}  // namespace siu
