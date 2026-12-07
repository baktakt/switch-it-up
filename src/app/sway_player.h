// How two hands play sway: which button holds which chord, where the hand
// is over the reeds, what a strum plucks, and what leaning, raising and
// shaking a hand does to the sound.
//
// The screen and the app feed it buttons, sticks and what app/motion.h made
// of the sensors, and it tells core/sway.h what to play. No SDL and no libnx
// in here, so it runs in the unit tests.
#pragma once

#include <cstdint>

#include "app/motion.h"
#include "core/settings.h"
#include "core/sway.h"

namespace siu {

// What one hand does, as app/motion.h measured it.
struct HandMotion {
    bool present = false;  // there is a sensor in this hand
    float lean = 0.0f;     // radians, positive to the right
    float raise = 0.0f;    // radians, positive upwards
    float shake = 0.0f;    // 0..1
};

// What a hand does, from what its sensor measured and the way the player
// set motion up: off, or with a direction turned around. A hand that holds
// still reads as exactly still: the first few degrees do not count. `reach`
// makes small movements count for more: a whole console is not tilted as far
// as a Joy-Con in a fist.
HandMotion handMotion(const Motion& motion, MotionMode mode, float reach = 1.0f);

class SwayPlayer {
public:
    // How far a hand leans, in radians, to get from the middle of the reeds
    // to an end (38 degrees), and how far it is raised or lowered for all of
    // the brightness (32 degrees).
    static constexpr float kLeanRange = 0.66f;
    static constexpr float kRaiseRange = 0.56f;

    // Everything the hands do in one frame.
    struct Frame {
        HandMotion left, right;            // with one sensor only, it is the right hand
        float leftX = 0.0f, leftY = 0.0f;  // the sticks: -1..1, right and down are positive
        float rightX = 0.0f, rightY = 0.0f;
        uint32_t held = 0, pressed = 0, released = 0;  // Button bits
        double dt = 0.0;
    };

    // A note the player plucked by hand this frame, for whoever wants to answer it.
    struct Plucked {
        bool any = false;
        int string = 0;
        float velocity = 0.0f;
    };

    void update(Sway& sway, const Frame& frame);

    // Chords from somewhere else than the d-pad: a finger on a chord card.
    // `source` tells the holders apart, the d-pad uses 0..3.
    void pressChord(Sway& sway, int slot, int source);
    void releaseChord(Sway& sway, int source);
    // Notes from somewhere else than the buttons: a finger on a reed.
    void pluck(Sway& sway, int string, float velocity, int delayFrames = 0);

    // With hold on, a chord sounds until it is pressed again or another one is.
    void setHold(Sway& sway, bool hold);
    bool hold() const { return hold_; }

    // Lets go of everything a button or a finger holds: another screen has
    // the buttons now. A chord that hold keeps stays, and so does the colour
    // the raised hands gave it. A shake ends.
    void rest(Sway& sway);

    // ---- For the screen ---------------------------------------------------------
    float hand() const { return hand_; }          // where the hand is over the reeds: 0..kNumStrings-1
    int handStart() const { return handStart_; }  // the first of the four reeds under it
    bool strumming() const { return strumming_; }
    bool secondLayer() const { return layer_; }  // L is held: the d-pad plays the shades
    float noteBloom() const { return noteBloom_; }
    float chordBloom() const { return chordBloom_; }
    float lift() const { return lift_; }
    float shimmer() const { return shimmer_; }
    int pressedSlot() const;  // the chord a button or a finger holds down right now, -1 for none
    Plucked takePlucked();    // the loudest note plucked by hand since the last call
    bool takeChordPressed();  // true once after a chord was pressed

private:
    struct Holder {
        int source = 0;
        int slot = 0;
    };
    static constexpr int kMaxHolders = 8;

    Holder holders_[kMaxHolders];
    int holderCount_ = 0;
    bool hold_ = false;
    bool layer_ = false;
    bool strumming_ = false;
    int strumReed_ = 0;  // the reed the strum plucked last
    float hand_ = 0.5f * (sway::kNumStrings - 1);
    float handBefore_ = 0.5f * (sway::kNumStrings - 1);
    int handStart_ = 3;
    float noteBloom_ = 0.0f, chordBloom_ = 0.0f, lift_ = 0.0f, shimmer_ = 0.0f;
    Plucked plucked_;
    bool chordPressed_ = false;
};

}  // namespace siu
