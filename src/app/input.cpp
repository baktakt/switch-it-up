#include "app/input.h"

#include <algorithm>
#include <cmath>

namespace siu {
namespace {

constexpr double kRepeatDelay = 0.32;
constexpr double kRepeatInterval = 0.085;
constexpr float kStickThreshold = 0.55f;

}  // namespace

int Input::Repeater::update(int now, double dt) {
    if (now == 0) {
        direction = 0;
        return 0;
    }
    if (now != direction) {
        direction = now;
        timer = kRepeatDelay;
        return now;
    }
    timer -= dt;
    if (timer <= 0.0) {
        timer += kRepeatInterval;
        return now;
    }
    return 0;
}

void Input::update(const RawInput& raw, double dt) {
    // A press that was answered already is nobody's to answer again.
    pressed_ = raw.buttons & ~held_ & ~raw.answeredButtons;
    released_ = held_ & ~raw.buttons;
    held_ = raw.buttons;

    padKeysPressed_ = raw.padKeys & ~padKeysHeld_;
    padKeysHeld_ = raw.padKeys;

    int x = 0, y = 0;
    if ((held_ & Button::Left) || raw.leftX < -kStickThreshold) x = -1;
    if ((held_ & Button::Right) || raw.leftX > kStickThreshold) x = 1;
    if ((held_ & Button::Up) || raw.leftY < -kStickThreshold) y = -1;
    if ((held_ & Button::Down) || raw.leftY > kStickThreshold) y = 1;
    stepX_ = repeatX_.update(x, dt);
    stepY_ = repeatY_.update(y, dt);
    leftX_ = raw.leftX;
    leftY_ = raw.leftY;
    rightX_ = raw.rightX;
    rightY_ = raw.rightY;
    for (int sensor = 0; sensor < kNumMotionSensors; ++sensor) motion_[sensor] = raw.motion[sensor];

    // Touches that ended last frame are gone now.
    touches_.erase(std::remove_if(touches_.begin(), touches_.end(), [](const Touch& t) { return t.ended; }),
                   touches_.end());

    for (Touch& touch : touches_) {
        touch.began = false;
        touch.age += dt;
        bool found = false;
        for (int i = 0; i < raw.touchCount; ++i) {
            if (raw.touches[i].id == touch.id) {
                touch.x = raw.touches[i].x;
                touch.y = raw.touches[i].y;
                found = true;
                break;
            }
        }
        if (!found) touch.ended = true;
    }

    for (int i = 0; i < raw.touchCount; ++i) {
        const RawInput::Point& point = raw.touches[i];
        const bool known = std::any_of(touches_.begin(), touches_.end(),
                                       [&point](const Touch& t) { return t.id == point.id && !t.ended; });
        if (known) continue;
        Touch touch;
        touch.id = point.id;
        touch.x = touch.startX = point.x;
        touch.y = touch.startY = point.y;
        touch.began = true;
        touch.quickPad = point.quickPad;
        touches_.push_back(touch);
    }

    quit_ = quit_ || raw.quit;
    const bool stickMoved = std::fabs(raw.rightX) > kStickThreshold || std::fabs(raw.rightY) > kStickThreshold;
    const bool active = held_ != 0 || padKeysHeld_ != 0 || !touches_.empty() || x != 0 || y != 0 || stickMoved;
    idle_ = active ? 0.0 : idle_ + dt;
}

}  // namespace siu
