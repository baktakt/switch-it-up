#include "core/limiter.h"

#include <algorithm>
#include <cmath>

namespace siu {
namespace {

// Per frame: how fast the gain comes back after the hold, as a share of the way
// it still has to go, and the smallest step it takes. Without a smallest step
// the gain would stop a little short of 1 and stay there for good: the steps at
// the end of such a curve are smaller than a float near 1 can hold.
const float kRelease = 1.0f - std::exp(-1.0f / (Limiter::kReleaseSeconds * kSampleRate));
constexpr float kSmallestStep = 1e-6f;
// Louder than anything the engine can mix, which stays below 100 even with every
// voice and every fader at full blast. What comes in is kept within this, so that
// no gain is ever smaller than kCeiling / kLoudest: with gains that size the
// running sums below are exact, and stay exact however long the app runs.
constexpr float kLoudest = 1e4f;

}  // namespace

void Limiter::reset() {
    delay_.fill(0.0f);
    delayAt_ = 0;
    queueFront_ = queueBack_ = 0;
    frame_ = 0;
    released_ = 1.0f;
    stageA_.fill(1.0f);
    stageB_.fill(1.0f);
    stageAAt_ = stageBAt_ = 0;
    sumA_ = kAttackA;
    sumB_ = kAttackB;
    gain_ = 1.0f;
}

void Limiter::process(float* stereo, int frames) {
    static_assert(kAttackA + kAttackB <= kLookahead + 2, "the attack must fit into the lookahead");
    static_assert(kQueueSize > static_cast<uint32_t>(kWindow) && (kQueueSize & (kQueueSize - 1)) == 0,
                  "the queue must hold a whole window and be a power of two");
    const uint32_t mask = kQueueSize - 1;

    for (int i = 0; i < frames; ++i) {
        float left = stereo[2 * i];
        float right = stereo[2 * i + 1];
        // A frame that is not a number would poison the sums below for good: let it be silence.
        left = std::isfinite(left) ? std::max(-kLoudest, std::min(kLoudest, left)) : 0.0f;
        right = std::isfinite(right) ? std::max(-kLoudest, std::min(kLoudest, right)) : 0.0f;

        // The gain this frame needs to stay under the ceiling.
        const float peak = std::max(std::fabs(left), std::fabs(right));
        const float need = peak > kCeiling ? kCeiling / peak : 1.0f;

        // The lowest gain needed by any frame of the last kWindow. A frame that needs
        // less than the ones heard before it makes those irrelevant: they leave the queue.
        while (queueBack_ != queueFront_ && queue_[(queueBack_ - 1) & mask].gain >= need) --queueBack_;
        queue_[queueBack_ & mask] = Need{frame_, need};
        ++queueBack_;
        while (frame_ - queue_[queueFront_ & mask].frame >= static_cast<uint32_t>(kWindow)) ++queueFront_;
        const float lowest = queue_[queueFront_ & mask].gain;
        ++frame_;

        // Down at once, back up slowly. The two averages below turn the step down into a
        // smooth curve that is complete when the loud frame leaves the delay.
        if (lowest < released_) {
            released_ = lowest;
        } else {
            released_ = std::min(lowest, released_ + std::max((lowest - released_) * kRelease, kSmallestStep));
        }

        sumA_ += static_cast<double>(released_) - static_cast<double>(stageA_[static_cast<size_t>(stageAAt_)]);
        stageA_[static_cast<size_t>(stageAAt_)] = released_;
        if (++stageAAt_ == kAttackA) stageAAt_ = 0;
        const float smoothA = static_cast<float>(sumA_ * (1.0 / kAttackA));

        sumB_ += static_cast<double>(smoothA) - static_cast<double>(stageB_[static_cast<size_t>(stageBAt_)]);
        stageB_[static_cast<size_t>(stageBAt_)] = smoothA;
        if (++stageBAt_ == kAttackB) stageBAt_ = 0;
        gain_ = std::min(1.0f, static_cast<float>(sumB_ * (1.0 / kAttackB)));

        // Play the frame from kLookahead ago at that gain, and keep this one for later.
        const size_t at = static_cast<size_t>(delayAt_) * 2;
        const float outLeft = delay_[at] * gain_;
        const float outRight = delay_[at + 1] * gain_;
        delay_[at] = left;
        delay_[at + 1] = right;
        if (++delayAt_ == kLookahead) delayAt_ = 0;

        // The averages keep every frame under the ceiling. Rounding can leave it a
        // hair above: that hair is taken off here.
        stereo[2 * i] = std::max(-kCeiling, std::min(kCeiling, outLeft));
        stereo[2 * i + 1] = std::max(-kCeiling, std::min(kCeiling, outRight));
    }
}

}  // namespace siu
