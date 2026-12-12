// Input as the app sees it: Switch buttons, sticks and touches.
//
// Each platform fills a RawInput every frame (see platform/platform.h). The
// Input class turns that into presses, releases and touch gestures. New ways
// to play only need to fill RawInput or call App::hitPad, the rest of the app
// does not care where a hit came from. Joy-Con motion comes in the same way:
// the readings of the sensors are passed on as they are, and app/motion.h
// works out what the hands do.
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
constexpr int kMaxMotionSamples = 8;  // readings a sensor may deliver in one frame: it measures 200 times a second
constexpr int kNumMotionSensors = 2;

// One reading of a motion sensor, in the directions of a console that lies
// flat in front of the player: x points to the right, y away from the player
// and z up, out of the screen.
struct MotionSample {
    // The pull on the sensor in g. At rest that is the pull of the earth: (0, 0, -1) when it lies flat.
    float accel[3] = {0.0f, 0.0f, 0.0f};
    // How fast it turns around each of the three directions, in turns per second. Seen from the tip of
    // a direction, a positive turn goes against the clock.
    float gyro[3] = {0.0f, 0.0f, 0.0f};
};

// What one motion sensor reports for one frame.
struct MotionInput {
    bool present = false;
    int count = 0;  // readings that are new this frame, the oldest first
    MotionSample samples[kMaxMotionSamples];
};

// What a platform reports for one frame.
struct RawInput {
    struct Point {
        int id = 0;
        float x = 0.0f, y = 0.0f;  // in 1280x720 screen space
        // The pad this finger has played already, before the frame saw it land (see app/quick_pads.h), -1 for none.
        int quickPad = -1;
    };

    uint32_t buttons = 0;  // Button bits that are held down
    // Of those, the ones whose press was answered before the frame saw it (see app/quick_pads.h): held, but
    // not pressed any more for anybody else.
    uint32_t answeredButtons = 0;
    float leftX = 0.0f, leftY = 0.0f;  // sticks: -1..1, right and down are positive
    float rightX = 0.0f, rightY = 0.0f;
    int touchCount = 0;
    Point touches[kMaxTouches];
    uint32_t padKeys = 0;  // bit n is held: play pad n+1 of the current bank (computer keyboard)
    bool quit = false;     // the platform asks the app to close
    // The motion sensors. 0 is the left Joy-Con. 1 is the right Joy-Con, or the only
    // sensor there is: the console held in both hands, or a controller in one piece.
    MotionInput motion[kNumMotionSensors];
};

// One finger on the screen, from the frame it lands to the frame it lifts.
struct Touch {
    int id = 0;
    float x = 0.0f, y = 0.0f;
    float startX = 0.0f, startY = 0.0f;
    bool began = false;  // true on the first frame
    bool ended = false;  // true on the last frame, the position is where it lifted
    double age = 0.0;    // seconds since it began
    int quickPad = -1;   // the pad it has played already when it began, see RawInput::Point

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
    // All buttons at once, as Button bits.
    uint32_t heldButtons() const { return held_; }
    uint32_t pressedButtons() const { return pressed_; }
    uint32_t releasedButtons() const { return released_; }
    uint32_t padKeysPressed() const { return padKeysPressed_; }
    uint32_t padKeysHeld() const { return padKeysHeld_; }

    // -1, 0 or 1 from the d-pad or the left stick, repeating while held.
    int stepX() const { return stepX_; }
    int stepY() const { return stepY_; }

    // The sticks as they are: -1..1, right and down are positive.
    float leftX() const { return leftX_; }
    float leftY() const { return leftY_; }
    float rightX() const { return rightX_; }
    float rightY() const { return rightY_; }

    // What a motion sensor reported this frame. See RawInput for which is which.
    const MotionInput& motion(int sensor) const { return motion_[sensor == 0 ? 0 : 1]; }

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
    float leftX_ = 0.0f, leftY_ = 0.0f;
    float rightX_ = 0.0f, rightY_ = 0.0f;
    MotionInput motion_[kNumMotionSensors];
    Repeater repeatX_, repeatY_;
    std::vector<Touch> touches_;
    bool quit_ = false;
    double idle_ = 0.0;
};

}  // namespace siu
