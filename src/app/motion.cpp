#include "app/motion.h"

#include <algorithm>
#include <cmath>

namespace siu {
namespace {

using Vector = Motion::Vector;

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kSlowTime = 0.12f;     // seconds: how fast the accelerometer alone is believed
constexpr float kCorrectTime = 0.35f;  // how fast it corrects what the gyro says
constexpr float kSettleTime = 0.25f;   // after the first reading, before the rest position is taken
constexpr float kLostTime = 0.5f;      // without a sensor, before everything starts over
constexpr float kEvidenceTime = 8.0f;  // how long a turn counts when the two sensors are compared
constexpr float kEnoughEvidence = 0.002f;
constexpr float kShakeFrom = 0.5f;  // g on top of the pull of the earth where a shake starts to count
constexpr float kShakeFull = 1.7f;
constexpr float kShakeRise = 0.06f;  // seconds
constexpr float kShakeFall = 0.4f;

Vector operator+(Vector a, Vector b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vector operator-(Vector a, Vector b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vector operator*(Vector a, float amount) { return {a.x * amount, a.y * amount, a.z * amount}; }
float dot(Vector a, Vector b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vector cross(Vector a, Vector b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float length(Vector a) { return std::sqrt(dot(a, a)); }
bool finite(Vector a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }

Vector unit(Vector a) {
    const float size = length(a);
    return size > 1e-6f ? a * (1.0f / size) : Vector{0.0f, 0.0f, -1.0f};
}

float angleOf(float sine) { return std::asin(std::max(-1.0f, std::min(1.0f, sine))); }

}  // namespace

void Motion::forget() {
    started_ = false;
    settled_ = false;
    age_ = 0.0f;
    lean_ = raise_ = shake_ = 0.0f;
}

void Motion::center() {
    rest_ = down_;
    // Lean is the right side going down: the part of "right" that is level.
    Vector side = Vector{1.0f, 0.0f, 0.0f} - rest_ * rest_.x;
    if (length(side) < 0.3f) {
        // The right side points at the floor or at the sky. Then leaning is felt along the far end.
        side = Vector{0.0f, 1.0f, 0.0f} - rest_ * rest_.y;
    }
    side_ = unit(side);
    away_ = cross(rest_, side_);
    lean_ = raise_ = 0.0f;
}

void Motion::hush(float seconds) {
    if (std::isfinite(seconds)) hushed_ = std::max(hushed_, std::min(seconds, 2.0f));
}

void Motion::update(const MotionInput& input, double dt) {
    const float seconds = static_cast<float>(dt);
    const bool hushed = hushed_ > 0.0f;
    hushed_ = std::max(0.0f, hushed_ - seconds);
    const int count = input.present ? std::min(input.count, kMaxMotionSamples) : 0;
    if (!input.present) {
        absent_ += seconds;
        if (absent_ > kLostTime) forget();
    } else {
        absent_ = 0.0f;
    }
    if (count <= 0) {
        shake_ *= std::exp(-seconds / kShakeFall);
        return;
    }

    const float step = std::max(0.001f, std::min(0.05f, seconds / static_cast<float>(count)));
    for (int i = 0; i < count; ++i) {
        const MotionSample& sample = input.samples[i];
        const Vector pull = {sample.accel[0], sample.accel[1], sample.accel[2]};
        const Vector turn = Vector{sample.gyro[0], sample.gyro[1], sample.gyro[2]} * kTwoPi;  // radians per second
        if (!finite(pull) || !finite(turn)) continue;
        const float strength = length(pull);
        // Close to 1 g, the accelerometer feels little but the pull of the earth.
        const bool calm = strength > 0.7f && strength < 1.3f;
        if (!started_) {
            if (!calm) continue;
            down_ = slow_ = pull * (1.0f / strength);
            predicted_ = Vector{};
            started_ = true;
            age_ = 0.0f;
            continue;
        }

        // The accelerometer alone, smoothed.
        const Vector before = slow_;
        if (calm) slow_ = unit(slow_ + (pull * (1.0f / strength) - slow_) * std::min(1.0f, step / kSlowTime));

        // Do the two sensors agree? "Down" stands still in the room, so seen
        // from a sensor that turns it moves the other way: by down x turn.
        // That is compared with how the accelerometer's "down" really moved.
        const Vector byGyro = cross(before, turn) * step;
        predicted_ = predicted_ + (byGyro - predicted_) * std::min(1.0f, step / kSlowTime);
        if (calm && length(turn) > 0.4f) {
            const float keep = std::exp(-step / kEvidenceTime);
            agree_ = agree_ * keep + dot(predicted_, slow_ - before);
            weight_ = weight_ * keep + dot(predicted_, predicted_);
            if (weight_ > kEnoughEvidence) {
                agreement_ = agree_ / weight_;
                known_ = true;
                if (agreement_ > 0.5f) {
                    gyroUse_ = 1;
                } else if (agreement_ < -0.5f) {
                    gyroUse_ = -1;
                } else if (std::fabs(agreement_) < 0.25f) {
                    gyroUse_ = 0;
                }
            }
        }

        if (gyroUse_ != 0) {
            // Follow the turning, and let the pull of the earth correct it slowly.
            down_ = unit(down_ + cross(down_, turn) * (step * static_cast<float>(gyroUse_)));
            if (strength > 0.85f && strength < 1.15f) {
                down_ = unit(down_ + (pull * (1.0f / strength) - down_) * std::min(1.0f, step / kCorrectTime));
            }
        } else {
            down_ = slow_;
        }

        // A shake is a pull that is much more, or much less, than the earth's.
        const float jolt =
            hushed
                ? 0.0f
                : std::max(0.0f, std::min(1.0f, (std::fabs(strength - 1.0f) - kShakeFrom) / (kShakeFull - kShakeFrom)));
        shake_ += (jolt - shake_) * std::min(1.0f, step / (jolt > shake_ ? kShakeRise : kShakeFall));
    }
    if (!started_) return;

    age_ += seconds;
    if (!settled_ && age_ > kSettleTime) {
        settled_ = true;
        center();
    }
    if (settled_) {
        // Raise is how far "down" has moved towards the near end. Lean is the
        // turn around the far end that explains the rest, so that rolling the
        // wrist reads the same whether the arm is up or down.
        raise_ = angleOf(dot(down_, away_));
        const float across = dot(down_, side_);
        const float under = dot(down_, rest_);
        if (under > 0.15f) {
            lean_ = std::atan2(across, under);
        } else if (std::fabs(across) > 0.15f) {
            lean_ = std::copysign(0.5f * kPi, across);  // on its side, or further
        }
        // Otherwise the far end points straight up or down, and a lean cannot be told: it stays what it was.
    }
}

}  // namespace siu
