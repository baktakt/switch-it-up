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

const char* name() { return "switch"; }

}  // namespace platform
}  // namespace siu
