#include "app/sway_player.h"

#include <algorithm>
#include <cmath>

#include "app/input.h"
#include "core/config.h"

namespace siu {
namespace {

using namespace sway;

constexpr float kStickDead = 0.18f;  // a stick at rest is never exactly in the middle
constexpr float kHandDead = 0.045f;  // radians (2.6 degrees): nor is a hand that holds still
constexpr float kHandTime = 0.02f;   // seconds: the hand over the reeds follows the lean this fast
constexpr float kWindowHold = 0.6f;  // how far past the middle of the four reeds the hand goes before they move on
constexpr float kStrumHold = 0.12f;  // and how far past the middle between two reeds before the next one is plucked
constexpr float kMiddle = 0.5f * (kNumStrings - 1);

// The d-pad holds the chords, in the order of the slots.
constexpr uint32_t kChordButtons[kChordsPerLayer] = {Button::Down, Button::Left, Button::Up, Button::Right};
// The face buttons pluck the four reeds under the hand, from the lowest up.
constexpr uint32_t kReedButtons[kHandSize] = {Button::B, Button::Y, Button::X, Button::A};

float clampTo(float value, float low, float high) { return value > low ? (value < high ? value : high) : low; }

// A stick with the play around its middle taken out.
float stick(float value) {
    if (!std::isfinite(value)) return 0.0f;
    const float size = std::fabs(value);
    if (size <= kStickDead) return 0.0f;
    return std::copysign(std::min(1.0f, (size - kStickDead) / (1.0f - kStickDead)), value);
}

// An angle with the play around the rest position taken out, so that a hand
// that only breathes plays the same notes in the same colour.
float deliberate(float angle) {
    if (!std::isfinite(angle)) return 0.0f;
    return std::copysign(std::max(0.0f, std::fabs(angle) - kHandDead), angle);
}

}  // namespace

HandMotion handMotion(const Motion& motion, MotionMode mode, float reach) {
    HandMotion hand;
    if (mode == MotionMode::Off || !motion.present()) return hand;
    const bool flipLean = mode == MotionMode::FlipLean || mode == MotionMode::FlipBoth;
    const bool flipRaise = mode == MotionMode::FlipRaise || mode == MotionMode::FlipBoth;
    hand.present = true;
    hand.lean = deliberate(motion.lean()) * (flipLean ? -reach : reach);
    hand.raise = deliberate(motion.raise()) * (flipRaise ? -reach : reach);
    hand.shake = motion.shake();
    return hand;
}

void SwayPlayer::pressChord(Sway& sway, int slot, int source) {
    if (slot < 0 || slot >= kNumChords) return;
    chordPressed_ = true;
    if (hold_) {
        // With hold on a press is a switch: the same chord again turns it off.
        if (sway.chordHeld() && sway.chordSlot() == slot) {
            sway.releaseChord();
        } else {
            sway.holdChord(slot);
        }
        return;
    }
    // The holder that pressed last is heard. One holder holds one chord.
    releaseChord(sway, source);
    if (holderCount_ == kMaxHolders) {
        for (int i = 1; i < kMaxHolders; ++i) holders_[i - 1] = holders_[i];
        --holderCount_;
    }
    holders_[holderCount_++] = {source, slot};
    sway.holdChord(slot);
}

void SwayPlayer::releaseChord(Sway& sway, int source) {
    int kept = 0;
    bool found = false;
    for (int i = 0; i < holderCount_; ++i) {
        if (holders_[i].source == source) {
            found = true;
        } else {
            holders_[kept++] = holders_[i];
        }
    }
    holderCount_ = kept;
    if (!found || hold_) return;
    // Back to a chord that is still held down, or to silence.
    if (holderCount_ > 0) {
        sway.holdChord(holders_[holderCount_ - 1].slot);
    } else {
        sway.releaseChord();
    }
}

void SwayPlayer::pluck(Sway& sway, int string, float velocity, int delayFrames) {
    sway.pluck(string, velocity, delayFrames);
    if (!plucked_.any || velocity > plucked_.velocity) plucked_ = {true, string, velocity};
}

void SwayPlayer::setHold(Sway& sway, bool hold) {
    if (hold == hold_) return;
    hold_ = hold;
    // Hold goes off: a chord that nothing holds down any more ends.
    if (!hold_ && holderCount_ == 0) sway.releaseChord();
    if (!hold_ && holderCount_ > 0) sway.holdChord(holders_[holderCount_ - 1].slot);
}

void SwayPlayer::rest(Sway& sway) {
    const bool held = holderCount_ > 0;
    holderCount_ = 0;
    if (held && !hold_) sway.releaseChord();
    strumming_ = false;
    layer_ = false;
    sway.setDamped(false);
    // A shake is over when nobody follows the hands any more. How far they were raised stays as it sounded.
    shimmer_ = 0.0f;
    sway.setShimmer(0.0f);
}

int SwayPlayer::pressedSlot() const { return holderCount_ > 0 ? holders_[holderCount_ - 1].slot : -1; }

SwayPlayer::Plucked SwayPlayer::takePlucked() {
    const Plucked result = plucked_;
    plucked_ = Plucked{};
    return result;
}

bool SwayPlayer::takeChordPressed() {
    const bool result = chordPressed_;
    chordPressed_ = false;
    return result;
}

void SwayPlayer::update(Sway& sway, const Frame& frame) {
    const float dt = static_cast<float>(std::max(0.0, frame.dt));

    // ---- Where the hands are ----
    // The right hand leans along the reeds. A stick does the same as a hand, and adds to it.
    const float along = (frame.right.present ? frame.right.lean / kLeanRange : 0.0f) + stick(frame.rightX);
    const float target = kMiddle * (1.0f + clampTo(along, -1.0f, 1.0f));
    handBefore_ = hand_;
    hand_ += (target - hand_) * (1.0f - std::exp(-dt / kHandTime));
    // The four reeds under the hand move on only when it is clearly past them, so they do not flutter.
    const float wanted = hand_ - 0.5f * (kHandSize - 1);
    if (std::fabs(wanted - static_cast<float>(handStart_)) > kWindowHold) {
        handStart_ = std::max(0, std::min(kNumStrings - kHandSize, static_cast<int>(std::lround(wanted))));
    }
    sway.setHandStart(handStart_);

    // Raised hands open the sound up: the right one the notes, the left one the chord.
    // With a single sensor both follow it.
    const HandMotion& chordHand = frame.left.present ? frame.left : frame.right;
    noteBloom_ =
        clampTo((frame.right.present ? frame.right.raise / kRaiseRange : 0.0f) - stick(frame.rightY), -1.0f, 1.0f);
    chordBloom_ = clampTo((chordHand.present ? chordHand.raise / kRaiseRange : 0.0f) - stick(frame.leftY), -1.0f, 1.0f);
    // The left hand leans the chord up and down through its inversions.
    lift_ = clampTo((frame.left.present ? frame.left.lean / kLeanRange : 0.0f) + stick(frame.leftX), -1.0f, 1.0f);
    shimmer_ = std::max(frame.left.present ? frame.left.shake : 0.0f, frame.right.present ? frame.right.shake : 0.0f);
    sway.setBloom(noteBloom_, chordBloom_);
    sway.setLift(lift_);
    sway.setShimmer(shimmer_);

    // ---- Chords ----
    layer_ = (frame.held & Button::L) != 0;
    for (int i = 0; i < kChordsPerLayer; ++i) {
        if ((frame.released & kChordButtons[i]) != 0) releaseChord(sway, i);
        if ((frame.pressed & kChordButtons[i]) != 0) pressChord(sway, i + (layer_ ? kChordsPerLayer : 0), i);
    }

    // ---- Notes ----
    sway.setDamped((frame.held & Button::ZR) != 0);
    // A raised hand plucks harder as well as brighter.
    const float velocity = clampTo(0.75f + 0.2f * noteBloom_, 0.45f, 0.95f);
    for (int i = 0; i < kHandSize; ++i) {
        if ((frame.pressed & kReedButtons[i]) != 0) pluck(sway, handStart_ + i, velocity);
    }

    // R is a finger on the reeds: it plucks the one it lands on, and while it
    // stays down every reed the hand passes.
    const bool finger = (frame.held & Button::R) != 0;
    if ((frame.pressed & Button::R) != 0) {
        strumming_ = true;
        strumReed_ = std::max(0, std::min(kNumStrings - 1, static_cast<int>(std::lround(hand_))));
        pluck(sway, strumReed_, velocity);
    } else if (strumming_ && finger) {
        // Count the reeds the hand crossed in this frame.
        int crossed = 0;
        int reed = strumReed_;
        while (reed < kNumStrings - 1 && hand_ > static_cast<float>(reed) + 0.5f + kStrumHold) ++reed, ++crossed;
        while (reed > 0 && hand_ < static_cast<float>(reed) - 0.5f - kStrumHold) --reed, ++crossed;
        if (crossed > 0) {
            // A fast hand plucks hard. The notes of one frame are spread over the frame, in the order they were passed.
            const float speed = dt > 0.0f ? std::fabs(hand_ - handBefore_) / dt : 0.0f;  // reeds per second
            const float strumVelocity = clampTo(0.4f + speed / 60.0f + 0.15f * noteBloom_, 0.3f, 1.0f);
            const int direction = reed > strumReed_ ? 1 : -1;
            const float gap = dt * kSampleRate / static_cast<float>(crossed);
            for (int n = 1; n <= crossed; ++n) {
                pluck(sway, strumReed_ + n * direction, strumVelocity,
                      static_cast<int>(gap * static_cast<float>(n - 1)));
            }
            strumReed_ = reed;
        }
    }
    if (!finger) strumming_ = false;
}

}  // namespace siu
