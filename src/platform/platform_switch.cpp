// Nintendo Switch: buttons and touch come straight from libnx, which gives
// every button its real name and keeps input independent of SDL's joystick
// numbering.
#include "platform/platform.h"

#include <switch.h>

namespace siu {
namespace platform {
namespace {

PadState pad;

struct ButtonMap {
    u64 native;
    uint32_t button;
};

const ButtonMap kButtons[] = {
    {HidNpadButton_A, Button::A},           {HidNpadButton_B, Button::B},       {HidNpadButton_X, Button::X},
    {HidNpadButton_Y, Button::Y},           {HidNpadButton_L, Button::L},       {HidNpadButton_R, Button::R},
    {HidNpadButton_ZL, Button::ZL},         {HidNpadButton_ZR, Button::ZR},     {HidNpadButton_Plus, Button::Plus},
    {HidNpadButton_Minus, Button::Minus},   {HidNpadButton_Left, Button::Left}, {HidNpadButton_Up, Button::Up},
    {HidNpadButton_Right, Button::Right},   {HidNpadButton_Down, Button::Down}, {HidNpadButton_StickL, Button::StickL},
    {HidNpadButton_StickR, Button::StickR},
};

}  // namespace

void init() {
    // Sockets, for the sound library. Without a network the calls simply fail later.
    socketInitializeDefault();
#ifdef SIU_NXLINK
    // Development aid: printf output goes to a PC running `nxlink -s`.
    nxlinkStdio();
#endif
    // One player, on the attached Joy-Cons or on any standard controller.
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    hidInitializeTouchScreen();
}

void shutdown() {
    appletSetMediaPlaybackState(false);
    socketExit();
}

bool acceleratedDrawing() { return true; }

void handleEvent(const SDL_Event&) {}

void readInput(RawInput& input) {
    padUpdate(&pad);
    const u64 held = padGetButtons(&pad);
    for (const ButtonMap& map : kButtons) {
        if (held & map.native) input.buttons |= map.button;
    }

    // libnx reports up as positive, the app wants screen directions.
    const HidAnalogStickState left = padGetStickPos(&pad, 0);
    const HidAnalogStickState right = padGetStickPos(&pad, 1);
    input.leftX = static_cast<float>(left.x) / JOYSTICK_MAX;
    input.leftY = -static_cast<float>(left.y) / JOYSTICK_MAX;
    input.rightX = static_cast<float>(right.x) / JOYSTICK_MAX;
    input.rightY = -static_cast<float>(right.y) / JOYSTICK_MAX;

    // The touch screen reports 1280x720 coordinates, the same space the UI is drawn in.
    HidTouchScreenState touch = {};
    if (hidGetTouchScreenStates(&touch, 1) > 0) {
        for (s32 i = 0; i < touch.count && input.touchCount < kMaxTouches; ++i) {
            RawInput::Point& point = input.touches[input.touchCount++];
            point.id = static_cast<int>(touch.touches[i].finger_id);
            point.x = static_cast<float>(touch.touches[i].x);
            point.y = static_cast<float>(touch.touches[i].y);
        }
    }
}

std::string dataDirectory() { return "sdmc:/switch/switch-it-up/"; }

bool limitedMemory() {
    // Started from the album or another applet, homebrew only gets a small slice of memory.
    const AppletType type = appletGetAppletType();
    return type != AppletType_Application && type != AppletType_SystemApplication;
}

void setPlaybackActive(bool active) { appletSetMediaPlaybackState(active); }

// SDL's audio driver for the console gives the system's audio renderer one
// buffer at a time and then waits until it sees that buffer play. The
// renderer works in steps of 240 frames (5 ms), and the news about a buffer
// reaches the driver two steps late, so a buffer has to outlast three steps
// or it runs dry before the next one is in. 512 frames do not: the sound
// breaks up about forty times a second and plays slower than it should.
// 1024 frames do, with 10 ms to spare.
int audioBufferFrames() { return 1024; }

void audioThreadStarted() {
    // SDL asks for a "time critical" audio thread, and its Switch port turns
    // every wish except "high" into the lowest priority there is: below the
    // UI and level with the thread that downloads sounds. "High" is one step
    // above the main thread, where a thread that feeds the sound card belongs.
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
}

const char* name() { return "switch"; }

}  // namespace platform
}  // namespace siu
