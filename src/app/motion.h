// What a hand does with the motion sensor it holds: how far it leans to the
// side, how far it is raised, and whether it shakes.
//
// The sensor knows two things. The accelerometer feels which way is down:
// right when the hand is still, wrong while it is jolted about. The gyro
// feels how fast the hand turns: quick and smooth, but summed up it wanders
// off. So the turning is followed from reading to reading, and the pull of
// the earth corrects the result slowly. That gives a "down" that is both
// quick and right.
//
// Both angles are measured from a rest position: the way the hand held the
// sensor when center() was called last. It works in any grip.
//
// No SDL and no libnx in here, so it runs in the unit tests.
#pragma once

#include "app/input.h"

namespace siu {

class Motion {
public:
    struct Vector {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    // Takes the readings of one frame. `dt` is the time since the last frame.
    void update(const MotionInput& input, double dt);

    // The way the sensor is held now becomes the rest position.
    void center();

    // The controller is about to buzz: for this many seconds a jolt is no
    // shake. The sensor sits right next to the motor.
    void hush(float seconds);

    // True once a sensor is there and has found out which way is down.
    bool present() const { return settled_; }
    // Radians from the rest position. Lean is positive when the right side
    // goes down (a roll of the wrist), raise when the far end goes up.
    float lean() const { return lean_; }
    float raise() const { return raise_; }
    // 0..1: how hard the hand is being shaken.
    float shake() const { return shake_; }

    // Whether the gyro tells the same story as the accelerometer: about 1
    // when it does, about -1 when it counts the other way round, about 0 when
    // the two have nothing to do with each other. 0 until the hand has moved.
    float agreement() const { return agreement_; }
    // What follows from that: 1 uses the gyro as it is, -1 turned around, 0
    // not at all (the accelerometer alone still works, a little slower).
    int gyroUse() const { return gyroUse_; }
    bool agreementKnown() const { return known_; }
    // Which way is down at the rest position, in the directions of the sensor (see app/input.h).
    // For the log: it tells how a controller reports that nobody here has held yet.
    Vector restDown() const { return rest_; }

private:
    void forget();

    Vector down_;       // which way is down, seen from the sensor: both sensors together
    Vector slow_;       // the same from the accelerometer alone, smoothed
    Vector predicted_;  // how the gyro says `slow_` should move, smoothed the same way
    Vector rest_;       // `down_` at the rest position
    Vector side_;       // lean moves `down_` this way
    Vector away_;       // raise moves it this way
    float agree_ = 0.0f, weight_ = 0.0f;
    float agreement_ = 0.0f;
    int gyroUse_ = 1;
    bool known_ = false;
    float lean_ = 0.0f, raise_ = 0.0f, shake_ = 0.0f;
    float age_ = 0.0f;     // seconds since the first reading
    float hushed_ = 0.0f;  // seconds for which jolts do not count
    float absent_ = 0.0f;  // seconds without a sensor
    bool started_ = false;
    bool settled_ = false;
};

}  // namespace siu
