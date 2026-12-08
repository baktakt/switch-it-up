// Desktop build, for development: the keyboard stands in for the Switch
// buttons, the mouse for a finger. A game controller works too.
//
//   pads         z x c v / a s d f / q w e r / 1 2 3 4   (bottom row first)
//   d-pad        arrow keys
//   a b x y      l k i j
//   l, r         u, o
//   zl, zr       left shift, right shift
//   plus         space or return
//   minus        tab or backspace
//   stick clicks t (left), y (right)
//   quit         escape
#include "platform/platform.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "core/pretend_renderer.h"

#include <cstdio>
#include <string>

#if defined(__linux__) || defined(__APPLE__)
#include <unistd.h>
#endif
#if defined(__linux__)
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#endif

namespace siu {
namespace platform {
namespace {

uint32_t keyButtons = 0;
uint32_t padKeys = 0;
bool mouseDown = false;
float mouseX = 0.0f, mouseY = 0.0f;
bool quitRequested = false;
SDL_GameController* controller = nullptr;

struct Finger {
    SDL_FingerID id;
    float x, y;
};
Finger fingers[kMaxTouches];
int fingerCount = 0;

uint32_t buttonForKey(SDL_Keycode key) {
    switch (key) {
        case SDLK_LEFT: return Button::Left;
        case SDLK_RIGHT: return Button::Right;
        case SDLK_UP: return Button::Up;
        case SDLK_DOWN: return Button::Down;
        case SDLK_l: return Button::A;
        case SDLK_k: return Button::B;
        case SDLK_i: return Button::X;
        case SDLK_j: return Button::Y;
        case SDLK_u: return Button::L;
        case SDLK_o: return Button::R;
        case SDLK_LSHIFT: return Button::ZL;
        case SDLK_RSHIFT: return Button::ZR;
        case SDLK_SPACE:
        case SDLK_RETURN: return Button::Plus;
        case SDLK_TAB:
        case SDLK_BACKSPACE: return Button::Minus;
        case SDLK_t: return Button::StickL;
        case SDLK_y: return Button::StickR;
        default: return 0;
    }
}

int padForKey(SDL_Keycode key) {
    static const SDL_Keycode kKeys[16] = {SDLK_z, SDLK_x, SDLK_c, SDLK_v, SDLK_a, SDLK_s, SDLK_d, SDLK_f,
                                          SDLK_q, SDLK_w, SDLK_e, SDLK_r, SDLK_1, SDLK_2, SDLK_3, SDLK_4};
    for (int i = 0; i < 16; ++i) {
        if (kKeys[i] == key) return i;
    }
    return -1;
}

void removeFinger(SDL_FingerID id) {
    for (int i = 0; i < fingerCount; ++i) {
        if (fingers[i].id == id) {
            fingers[i] = fingers[--fingerCount];
            return;
        }
    }
}

uint32_t controllerButtons() {
    if (!controller) return 0;
    // SDL names buttons by position on an Xbox pad: translate to the Switch layout.
    static const struct {
        SDL_GameControllerButton from;
        uint32_t to;
    } kMap[] = {
        {SDL_CONTROLLER_BUTTON_A, Button::B},
        {SDL_CONTROLLER_BUTTON_B, Button::A},
        {SDL_CONTROLLER_BUTTON_X, Button::Y},
        {SDL_CONTROLLER_BUTTON_Y, Button::X},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, Button::L},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, Button::R},
        {SDL_CONTROLLER_BUTTON_START, Button::Plus},
        {SDL_CONTROLLER_BUTTON_BACK, Button::Minus},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, Button::Left},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, Button::Right},
        {SDL_CONTROLLER_BUTTON_DPAD_UP, Button::Up},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, Button::Down},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK, Button::StickL},
        {SDL_CONTROLLER_BUTTON_RIGHTSTICK, Button::StickR},
    };
    uint32_t buttons = 0;
    for (const auto& entry : kMap) {
        if (SDL_GameControllerGetButton(controller, entry.from)) buttons |= entry.to;
    }
    if (SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16000) buttons |= Button::ZL;
    if (SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16000) buttons |= Button::ZR;
    return buttons;
}

float axis(SDL_GameControllerAxis which) {
    if (!controller) return 0.0f;
    const float value = static_cast<float>(SDL_GameControllerGetAxis(controller, which)) / 32767.0f;
    return (value > -0.15f && value < 0.15f) ? 0.0f : value;
}

bool accelerated = true;

#if defined(__linux__)
// Finds out whether the graphics card can be used for drawing, by letting a
// copy of this process try. Trying it here is not safe: where a graphics
// driver cannot start (some remote desktops and virtual machines, a driver
// that does not match the rest of the system), SDL gets no error back that
// the app could act on. The X library prints "X Error of failed request ...
// GLX" and ends the whole program. So the copy goes first, and how it ended
// says whether the app can follow.
bool tryAcceleratedDrawing() {
    // Without a display (the tour in the automated checks) there is nothing to find out.
    const char* video = std::getenv("SDL_VIDEODRIVER");
    if (video && std::strcmp(video, "dummy") == 0) return true;
    std::fflush(nullptr);  // or the copy would print what is still waiting here once more
    const pid_t copy = fork();
    if (copy < 0) return true;  // no copy to ask: go on as if it works
    if (copy == 0) {
        // The copy keeps its complaints off the terminal and gets five seconds.
        const int quiet = open("/dev/null", O_WRONLY);
        if (quiet >= 0) {
            dup2(quiet, STDOUT_FILENO);
            dup2(quiet, STDERR_FILENO);
        }
        alarm(5);
        bool works = false;
        if (SDL_Init(SDL_INIT_VIDEO) == 0) {
            SDL_Window* window = SDL_CreateWindow("", 0, 0, 64, 64, SDL_WINDOW_HIDDEN);
            works = window && SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED) != nullptr;
        }
        _exit(works ? 0 : 1);
    }
    int status = 0;
    while (waitpid(copy, &status, 0) < 0) {
        if (errno != EINTR) return true;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

}  // namespace

void init() {
#if defined(__linux__)
    // Before anything of SDL is started: the copy has to start it for itself.
    accelerated = tryAcceleratedDrawing();
#endif
    // A touch must not also arrive as a mouse click, and the other way around.
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
}

bool acceleratedDrawing() { return accelerated; }

void shutdown() {
    if (controller) SDL_GameControllerClose(controller);
    controller = nullptr;
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
}

void handleEvent(const SDL_Event& event) {
    switch (event.type) {
        case SDL_KEYDOWN:
        case SDL_KEYUP: {
            if (event.key.repeat) break;
            const bool down = event.type == SDL_KEYDOWN;
            const SDL_Keycode key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE && down) quitRequested = true;
            const uint32_t button = buttonForKey(key);
            if (button) keyButtons = down ? (keyButtons | button) : (keyButtons & ~button);
            const int pad = padForKey(key);
            if (pad >= 0) padKeys = down ? (padKeys | (1u << pad)) : (padKeys & ~(1u << pad));
            break;
        }
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (event.button.button == SDL_BUTTON_LEFT) {
                mouseDown = event.type == SDL_MOUSEBUTTONDOWN;
                mouseX = static_cast<float>(event.button.x);
                mouseY = static_cast<float>(event.button.y);
            }
            break;
        case SDL_MOUSEMOTION:
            mouseX = static_cast<float>(event.motion.x);
            mouseY = static_cast<float>(event.motion.y);
            break;
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION: {
            // Finger positions arrive as 0..1 across the drawing area.
            const float x = event.tfinger.x * 1280.0f;
            const float y = event.tfinger.y * 720.0f;
            bool known = false;
            for (int i = 0; i < fingerCount; ++i) {
                if (fingers[i].id == event.tfinger.fingerId) {
                    fingers[i].x = x;
                    fingers[i].y = y;
                    known = true;
                }
            }
            if (!known && fingerCount < kMaxTouches - 1) fingers[fingerCount++] = {event.tfinger.fingerId, x, y};
            break;
        }
        case SDL_FINGERUP: removeFinger(event.tfinger.fingerId); break;
        case SDL_CONTROLLERDEVICEADDED:
            if (!controller) controller = SDL_GameControllerOpen(event.cdevice.which);
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (controller &&
                SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller)) == event.cdevice.which) {
                SDL_GameControllerClose(controller);
                controller = nullptr;
            }
            break;
        default: break;
    }
}

void readInput(RawInput& input) {
    input.buttons = keyButtons | controllerButtons();
    input.padKeys = padKeys;
    input.leftX = axis(SDL_CONTROLLER_AXIS_LEFTX);
    input.leftY = axis(SDL_CONTROLLER_AXIS_LEFTY);
    input.rightX = axis(SDL_CONTROLLER_AXIS_RIGHTX);
    input.rightY = axis(SDL_CONTROLLER_AXIS_RIGHTY);
    input.quit = quitRequested;

    if (mouseDown) {
        RawInput::Point& point = input.touches[input.touchCount++];
        point.id = 1000;  // never collides with a finger
        point.x = mouseX;
        point.y = mouseY;
    }
    for (int i = 0; i < fingerCount && input.touchCount < kMaxTouches; ++i) {
        RawInput::Point& point = input.touches[input.touchCount++];
        point.id = static_cast<int>(fingers[i].id & 0xFF);
        point.x = fingers[i].x;
        point.y = fingers[i].y;
    }
}

std::string dataDirectory() {
    if (const char* custom = std::getenv("SIU_DATA_DIR")) {
        std::string path = custom;
        if (!path.empty() && path.back() != '/') path += '/';
        return path;
    }
    char* preferred = SDL_GetPrefPath("switch-it-up", "switch-it-up");
    if (!preferred) return "./";
    std::string path = preferred;
    SDL_free(preferred);
    for (char& c : path) {
        if (c == '\\') c = '/';
    }
    return path;
}

bool limitedMemory() { return false; }

void setPlaybackActive(bool) {}

int audioBufferFrames() { return 512; }

void audioThreadStarted() {}  // SDL has already asked the system for an audio thread

// ---------------------------------------------------------------------------
// Sound without SDL in between: a pretence
// ---------------------------------------------------------------------------
//
// A computer has no audio renderer like the console's, and SDL's way is all it
// needs. But the code that feeds such a renderer, and the app's way back to
// SDL when that does not hold up, can only be tried where there is one. So
// SIU_DIRECT_AUDIO puts a model of the console's renderer in its place (see
// core/pretend_renderer.h), ticking in real time. Nothing is heard: the model
// throws the sound away.
//
//   SIU_DIRECT_AUDIO=pretend            the console as the model has it
//   SIU_DIRECT_AUDIO=pretend:stale      its news is a tick older: a piece more on the way
//   SIU_DIRECT_AUDIO=pretend:staler     two ticks older: too old to feed it this way
//   SIU_DIRECT_AUDIO=pretend:deaf       it never plays a piece
//   SIU_DIRECT_AUDIO=pretend:stops      it plays for three seconds and then no more
//   SIU_DIRECT_AUDIO=pretend:swallows   it takes every piece at once and plays none
//   SIU_DIRECT_AUDIO=pretend:skips      it plays nothing on a tick now and then, whatever it has
//   SIU_DIRECT_AUDIO=pretend:wavers     its news is a tick older at some ticks and not at others
//   SIU_DIRECT_AUDIO=pretend:hiccups    the feeding thread is held up for two ticks, twice a second
//   SIU_DIRECT_AUDIO=pretend:stutters   the same for three ticks
//   SIU_DIRECT_AUDIO=pretend:refuses    it cannot be set up

namespace {

struct Pretence {
    using Clock = std::chrono::steady_clock;
    static constexpr int kPieces = 8;
    static constexpr int kTickMicroseconds = 5000;

    bool open = false;
    PretendRenderer renderer;
    int holdUpTicks = 0;  // how long the thread is held up now and then
    Clock::time_point start;
    long long ticksDone = 0;  // ticks the renderer has done
    long long waits = 0;
    uint32_t handed = 0;  // pieces the renderer has been told about
    int queued = 0;       // pieces queued since
    int16_t piece[kDirectAudioPieceFrames * 2];

    long long ticksGone() const {
        return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count() / kTickMicroseconds;
    }
    int room() const { return kPieces - static_cast<int>(handed - renderer.news()) - queued; }
};
Pretence pretence;

}  // namespace

bool directAudioOpen(std::string& problem) {
    problem.clear();
    directAudioClose();
    const char* wish = std::getenv("SIU_DIRECT_AUDIO");
    if (!wish || std::strncmp(wish, "pretend", 7) != 0) return false;  // a computer: SDL's way it is
    const std::string kind = wish[7] == ':' ? wish + 8 : "";
    if (kind == "refuses") {
        problem = "the pretend console said no";
        return false;
    }
    using Fault = PretendRenderer::Fault;
    pretence.renderer = PretendRenderer(kind == "stale"    ? 1
                                        : kind == "staler" ? 2
                                                           : 0,
                                        kind == "deaf"       ? Fault::Deaf
                                        : kind == "stops"    ? Fault::Stops
                                        : kind == "swallows" ? Fault::Swallows
                                        : kind == "skips"    ? Fault::Skips
                                        : kind == "wavers"   ? Fault::Wavers
                                                             : Fault::None);
    pretence.holdUpTicks = kind == "hiccups" ? 2 : kind == "stutters" ? 3 : 0;
    pretence.start = Pretence::Clock::now();
    pretence.open = true;
    return true;
}

void directAudioClose() { pretence = Pretence(); }

bool directAudioWait(int) {
    // A thread that comes back after the tick finds its wake-up waiting. One that is early sleeps until the tick.
    if (pretence.ticksGone() <= pretence.ticksDone) {
        std::this_thread::sleep_until(
            pretence.start + std::chrono::microseconds((pretence.ticksDone + 1) * Pretence::kTickMicroseconds));
    }
    if (pretence.holdUpTicks > 0 && ++pretence.waits % 100 == 0) {
        std::this_thread::sleep_for(std::chrono::microseconds(pretence.holdUpTicks * Pretence::kTickMicroseconds));
    }
    for (const long long gone = pretence.ticksGone(); pretence.ticksDone < gone; ++pretence.ticksDone) {
        pretence.renderer.tick();
    }
    return true;
}

bool directAudioUpdate(uint32_t& played, int& room) {
    pretence.renderer.handOver(pretence.queued);
    pretence.handed += static_cast<uint32_t>(pretence.queued);
    pretence.queued = 0;
    played = pretence.renderer.news();
    room = pretence.room();
    return true;
}

int16_t* directAudioPiece() { return pretence.room() > 0 ? pretence.piece : nullptr; }

bool directAudioQueue() {
    ++pretence.queued;
    return true;
}

// There is no system keyboard on a desktop. SIU_TEXT_INPUT answers every
// question (for the tour and for scripts); otherwise the question goes to the
// terminal the app was started from, when there is one.
bool textInput(const char* guide, const std::string& initial, int maxLength, std::string& out) {
    std::string line;
    if (const char* given = std::getenv("SIU_TEXT_INPUT")) {
        line = given;
    } else {
#if defined(__linux__) || defined(__APPLE__)
        if (!isatty(STDIN_FILENO)) return false;
        std::printf("%s%s%s: ", guide, initial.empty() ? "" : " was: ", initial.c_str());
        std::fflush(stdout);
        char buffer[1024];
        if (!std::fgets(buffer, sizeof buffer, stdin)) return false;
        line = buffer;
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
#else
        (void)guide;
        (void)initial;
        return false;
#endif
    }
    if (line.size() > static_cast<size_t>(maxLength)) line.resize(static_cast<size_t>(maxLength));
    out = line;
    return true;
}

const char* name() { return "desktop"; }

}  // namespace platform
}  // namespace siu
