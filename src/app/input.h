// Input as the app sees it: Switch buttons, sticks and touches.
//
// Each platform fills a RawInput every frame (see platform/platform.h). The
// Input class turns that into presses, releases and touch gestures. New ways
// to play, such as Joy-Con motion, only need to fill RawInput or call
// App::hitPad, the rest of the app does not care where a hit came from.
#pragma once

#include <cstdint>
#include <vector>

namespace siu {

namespace Button {
enum : uint32_t {
    A = 1u << 0,
    B = 1u << 1,
    X = 1u << 2,
    Y = 1u << 3,
    L = 1u << 4,
    R = 1u << 5,
    ZL = 1u << 6,
    ZR = 1u << 7,
    Plus = 1u << 8,
    Minus = 1u << 9,
    Left = 1u << 10,
    Up = 1u << 11,
    Right = 1u << 12,
    Down = 1u << 13,
    StickL = 1u << 14,  // pressing the left stick in
    StickR = 1u << 15,
};
}  // namespace Button

constexpr int kMaxTouches = 10;

// What a platform reports for one frame.
struct RawInput {
    struct Point {
        int id = 0;
        float x = 0.0f, y = 0.0f;  // in 1280x720 screen space
    };

    uint32_t buttons = 0;              // Button bits that are held down
    float leftX = 0.0f, leftY = 0.0f;  // sticks: -1..1, right and down are positive
    float rightX = 0.0f, rightY = 0.0f;
    int touchCount = 0;
    Point touches[kMaxTouches];
    uint32_t padKeys = 0;  // bit n is held: play pad n+1 of the current bank (computer keyboard)
    bool quit = false;     // the platform asks the app to close
};

// One finger on the screen, from the frame it lands to the frame it lifts.
struct Touch {
    int id = 0;
    float x = 0.0f, y = 0.0f;
    float startX = 0.0f, startY = 0.0f;
    bool began = false;  // true on the first frame
    bool ended = false;  // true on the last frame, the position is where it lifted
    double age = 0.0;    // seconds since it began

    // Scratch space for whoever claims the touch when it begins.
    int zone = 0;  // which widget owns it, 0 for nobody
    int index = 0;
    int value = 0;
    float timer = 0.0f;
    bool dragged = false;
};

class Input {
public:
    void update(const RawInput& raw, double dt);

    bool held(uint32_t buttons) const { return (held_ & buttons) == buttons; }
    bool pressed(uint32_t button) const { return (pressed_ & button) != 0; }
    bool released(uint32_t button) const { return (released_ & button) != 0; }
    uint32_t padKeysPressed() const { return padKeysPressed_; }
    uint32_t padKeysHeld() const { return padKeysHeld_; }

    // -1, 0 or 1 from the d-pad or the left stick, repeating while held.
    int stepX() const { return stepX_; }
    int stepY() const { return stepY_; }

    // The right stick as it is: -1..1, right and down are positive.
    float rightX() const { return rightX_; }
    float rightY() const { return rightY_; }

    std::vector<Touch>& touches() { return touches_; }
    bool quitRequested() const { return quit_; }
    // Seconds since any button or touch was active.
    double idleTime() const { return idle_; }

private:
    struct Repeater {
        int direction = 0;
        double timer = 0.0;
        int update(int now, double dt);
    };

    uint32_t held_ = 0, pressed_ = 0, released_ = 0;
    uint32_t padKeysHeld_ = 0, padKeysPressed_ = 0;
    int stepX_ = 0, stepY_ = 0;
    float rightX_ = 0.0f, rightY_ = 0.0f;
    Repeater repeatX_, repeatY_;
    std::vector<Touch> touches_;
    bool quit_ = false;
    double idle_ = 0.0;
};

}  // namespace siu
