// Nintendo Switch: buttons and touch come straight from libnx, which gives
// every button its real name and keeps input independent of SDL's joystick
// numbering.
//
// Motion comes from the sensors in the controllers. A pair of Joy-Cons that
// is held apart has one in each hand. Attached to the console, or with a
// controller in one piece, there is a single one. The readings are passed on
// as they are, see app/input.h for the directions.
#include "platform/platform.h"

#include <malloc.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <switch.h>

#include "core/config.h"
#include "core/log.h"

namespace siu {
namespace platform {
namespace {

PadState pad;
// The same controllers once more, for the thread that feeds the sound (see
// readQuickInput()). libnx keeps what it knows about them in here and nowhere
// else, so each thread that reads them has its own.
PadState quickPad;

// ---- Motion sensors ----

// One for each way the controllers can be held.
enum SensorPlace { kConsoleSensor = 0, kWholeSensor, kLeftSensor, kRightSensor, kSensorPlaces };
HidSixAxisSensorHandle sensors[kSensorPlaces];
bool sensorRuns[kSensorPlaces] = {};
u64 lastReading[kSensorPlaces] = {};
int staleFrames[kSensorPlaces] = {};  // frames in a row without a new reading
constexpr int kStaleFrames = 30;      // half a second: what a sensor said before that is not believed any more

// Starts the sensors that do not run yet. It is called again when the
// controllers change, in case one could not be started while its controller
// was not there.
void startSensors() {
    const bool console = R_SUCCEEDED(
        hidGetSixAxisSensorHandles(&sensors[kConsoleSensor], 1, HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld));
    const bool whole = R_SUCCEEDED(
        hidGetSixAxisSensorHandles(&sensors[kWholeSensor], 1, HidNpadIdType_No1, HidNpadStyleTag_NpadFullKey));
    // The pair gives two handles in one call: the left Joy-Con, then the right one.
    const bool pair = R_SUCCEEDED(
        hidGetSixAxisSensorHandles(&sensors[kLeftSensor], 2, HidNpadIdType_No1, HidNpadStyleTag_NpadJoyDual));
    const bool found[kSensorPlaces] = {console, whole, pair, pair};
    for (int place = 0; place < kSensorPlaces; ++place) {
        if (sensorRuns[place]) continue;
        sensorRuns[place] = found[place] && R_SUCCEEDED(hidStartSixAxisSensor(sensors[place]));
    }
}

void stopSensors() {
    for (int place = 0; place < kSensorPlaces; ++place) {
        if (sensorRuns[place]) hidStopSixAxisSensor(sensors[place]);
        sensorRuns[place] = false;
    }
}

// Copies the readings of one sensor that are new since the last frame, the oldest first.
void readSensor(int place, MotionInput& out) {
    if (!sensorRuns[place]) return;
    HidSixAxisSensorState states[kMaxMotionSamples] = {};
    const size_t total = hidGetSixAxisSensorStates(sensors[place], states, kMaxMotionSamples);
    if (total == 0) return;
    // The newest reading comes first, and every reading has a number.
    const HidSixAxisSensorState& newest = states[0];
    if (newest.sampling_number < lastReading[place]) lastReading[place] = 0;  // the count started over
    size_t fresh = 0;
    while (fresh < total && states[fresh].sampling_number > lastReading[place]) ++fresh;
    staleFrames[place] = fresh > 0 ? 0 : std::min(staleFrames[place] + 1, kStaleFrames + 1);
    // A sensor that is there says so. One that does not say so is still believed
    // while it feels a pull and keeps delivering new readings. The last readings
    // of a controller that went away do not do that for long.
    const bool connected = newest.attributes & HidSixAxisSensorAttribute_IsConnected;
    const bool pulled = newest.acceleration.x != 0.0f || newest.acceleration.y != 0.0f || newest.acceleration.z != 0.0f;
    if (!connected && (!pulled || staleFrames[place] > kStaleFrames)) {
        lastReading[place] = newest.sampling_number;
        return;
    }
    out.present = true;
    for (size_t i = fresh; i-- > 0;) {
        MotionSample& sample = out.samples[out.count++];
        sample.accel[0] = states[i].acceleration.x;
        sample.accel[1] = states[i].acceleration.y;
        sample.accel[2] = states[i].acceleration.z;
        sample.gyro[0] = states[i].angular_velocity.x;
        sample.gyro[1] = states[i].angular_velocity.y;
        sample.gyro[2] = states[i].angular_velocity.z;
    }
    lastReading[place] = newest.sampling_number;
}

// ---- The buzz in the hand ----

// The same three ways of holding: each has a left and a right motor.
enum BuzzPlace { kConsoleBuzz = 0, kWholeBuzz, kPairBuzz, kBuzzPlaces };
HidVibrationDeviceHandle motors[kBuzzPlaces][2];
bool motorsReady[kBuzzPlaces] = {};

struct Buzz {
    float strength = 0.0f;
    float hertz = 160.0f;
    float age = 0.0f;  // seconds
    bool active = false;
};
Buzz buzzes[2];
bool buzzing = false;  // a motor was told to move and has not been told to stop
u64 buzzTick = 0;

constexpr float kBuzzTime = 0.045f;  // seconds in which a buzz falls to about a third
constexpr float kBuzzLimit = 0.6f;   // of what the motors can do: more rattles
const HidVibrationValue kBuzzStop = {0.0f, 160.0f, 0.0f, 320.0f};

// Gets the motors ready that are not yet. Like the sensors, they get another try when the controllers change.
void startMotors() {
    const HidNpadIdType ids[kBuzzPlaces] = {HidNpadIdType_Handheld, HidNpadIdType_No1, HidNpadIdType_No1};
    const HidNpadStyleTag styles[kBuzzPlaces] = {HidNpadStyleTag_NpadHandheld, HidNpadStyleTag_NpadFullKey,
                                                 HidNpadStyleTag_NpadJoyDual};
    for (int place = 0; place < kBuzzPlaces; ++place) {
        if (motorsReady[place]) continue;
        motorsReady[place] = R_SUCCEEDED(hidInitializeVibrationDevices(motors[place], 2, ids[place], styles[place]));
    }
}

void stopMotors() {
    const HidVibrationValue still[2] = {kBuzzStop, kBuzzStop};
    for (int place = 0; place < kBuzzPlaces; ++place) {
        if (motorsReady[place]) hidSendVibrationValues(motors[place], still, 2);
    }
    buzzing = false;
}

// Which of the three the player holds right now, -1 for none.
int heldPlace(u32 style) {
    if (style & HidNpadStyleTag_NpadJoyDual) return kPairBuzz;
    if (style & HidNpadStyleTag_NpadFullKey) return kWholeBuzz;
    if (style & HidNpadStyleTag_NpadHandheld) return kConsoleBuzz;
    return -1;
}

// Lets the buzzes die away: called once a frame.
void updateBuzz(u32 style) {
    const u64 now = armGetSystemTick();
    const float seconds = std::min(0.1f, static_cast<float>(armTicksToNs(now - buzzTick)) * 1e-9f);
    buzzTick = now;

    HidVibrationValue values[2] = {kBuzzStop, kBuzzStop};
    bool any = false;
    for (int hand = 0; hand < 2; ++hand) {
        Buzz& buzz = buzzes[hand];
        if (!buzz.active) continue;
        const float level = buzz.strength * std::exp(-buzz.age / kBuzzTime);
        buzz.age += seconds;
        if (level < 0.012f) {
            buzz.active = false;
            continue;
        }
        // A motor has two voices. The pitch goes to the low one and its octave, softer, to the high one.
        values[hand].amp_low = level;
        values[hand].freq_low = buzz.hertz;
        values[hand].amp_high = level * 0.5f;
        values[hand].freq_high = buzz.hertz * 2.0f;
        any = true;
    }
    if (!any) {
        if (buzzing) stopMotors();
        return;
    }
    const int place = heldPlace(style);
    if (place < 0 || !motorsReady[place]) return;
    hidSendVibrationValues(motors[place], values, 2);
    buzzing = true;
}

// Says in the log which controllers the player holds, when that changes. Whoever
// reads the log of a console they cannot see needs to know what the motion
// was read from. A few lines at most: controllers come and go.
void noteControllers(u32 style, u32 attributes) {
    static int lastKind = -1;
    static int notes = 0;
    const bool left = attributes & HidNpadAttribute_IsLeftConnected;
    const bool right = attributes & HidNpadAttribute_IsRightConnected;
    int kind = 0;
    const char* name = "none";
    if (style & HidNpadStyleTag_NpadJoyDual) {
        kind = 3 + (left ? 1 : 0) + (right ? 2 : 0);
        name = left && right ? "a pair of joy-cons held apart"
                             : (left ? "the left joy-con alone"
                                     : (right ? "the right joy-con alone" : "joy-cons that do not say which"));
    } else if (style & HidNpadStyleTag_NpadFullKey) {
        kind = 2;
        name = "a controller in one piece";
    } else if (style & HidNpadStyleTag_NpadHandheld) {
        kind = 1;
        name = "the console's own";
    }
    if (kind == lastKind) return;
    const bool first = lastKind < 0;
    lastKind = kind;
    // Other controllers than before: a sensor or a motor that could not be started for lack of them may start now.
    startSensors();
    startMotors();
    if (first) {
        const auto word = [](bool ok) { return ok ? "yes" : "no"; };
        logLine("controllers: motion sensors started for the console %s, a controller in one piece %s, joy-cons %s",
                word(sensorRuns[kConsoleSensor]), word(sensorRuns[kWholeSensor]),
                word(sensorRuns[kLeftSensor] && sensorRuns[kRightSensor]));
        logLine("controllers: motors started for the console %s, a controller in one piece %s, joy-cons %s",
                word(motorsReady[kConsoleBuzz]), word(motorsReady[kWholeBuzz]), word(motorsReady[kPairBuzz]));
    }
    if (notes++ < 10) logLine("controllers: %s", name);
}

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

// The buttons and the touches: what readInput() and readQuickInput() have in
// common. Nothing in here waits for anything. libnx reads the controllers and
// the touch screen out of memory that the system shares with the app, without
// a call to the system and without a lock, so it may be done on any thread, as
// long as each has its own PadState. Returns the number the console gave its
// latest look at the touch screen, 0 when it has none.
u64 readButtonsAndTouches(PadState& state, uint32_t& buttons, int& touchCount, RawInput::Point* touches) {
    padUpdate(&state);
    const u64 held = padGetButtons(&state);
    for (const ButtonMap& map : kButtons) {
        if (held & map.native) buttons |= map.button;
    }

    // The touch screen reports 1280x720 coordinates, the same space the UI is drawn in.
    HidTouchScreenState touch = {};
    if (hidGetTouchScreenStates(&touch, 1) == 0) return 0;
    for (s32 i = 0; i < touch.count && touchCount < kMaxTouches; ++i) {
        RawInput::Point& point = touches[touchCount++];
        point.id = static_cast<int>(touch.touches[i].finger_id);
        point.x = static_cast<float>(touch.touches[i].x);
        point.y = static_cast<float>(touch.touches[i].y);
    }
    return touch.sampling_number;
}

// ---- How often the console looks ----
//
// The console itself looks at its buttons and at its touch screen only so
// many times a second, and a hit waits for that as well, whoever reads it
// afterwards. Every look has a number, one higher than the look before. Two
// seconds of counting, a little after the start, tell the log how often.
// (That is how often the console writes down what its controllers say. A
// controller may tell it something new less often.)

struct Cadence {
    bool done = false;
    int frames = 0;  // since the controllers were last seen to change
    u32 style = 0;
    u64 startTick = 0;
    u64 buttonsAtStart = 0;
    u64 touchAtStart = 0;
};
Cadence cadence;
constexpr int kCadenceSettles = 90;  // frames before the counting starts

// The number of the latest look at the buttons of the controllers in use.
u64 buttonLookNumber(u32 style) {
    HidNpadCommonState state = {};
    size_t got = 0;
    if (style & HidNpadStyleTag_NpadJoyDual) {
        got = hidGetNpadStatesJoyDual(HidNpadIdType_No1, &state, 1);
    } else if (style & HidNpadStyleTag_NpadFullKey) {
        got = hidGetNpadStatesFullKey(HidNpadIdType_No1, &state, 1);
    } else if (style & HidNpadStyleTag_NpadHandheld) {
        got = hidGetNpadStatesHandheld(HidNpadIdType_Handheld, &state, 1);
    }
    return got > 0 ? state.sampling_number : 0;
}

void noteCadence(u32 style, u64 touchLook) {
    if (cadence.done) return;
    if (style != cadence.style || style == 0) {
        // Other controllers than before, or none: start over.
        cadence.style = style;
        cadence.frames = 0;
        return;
    }
    if (++cadence.frames < kCadenceSettles) return;
    const u64 now = armGetSystemTick();
    const u64 buttonLook = buttonLookNumber(style);
    if (cadence.frames == kCadenceSettles) {
        cadence.startTick = now;
        cadence.buttonsAtStart = buttonLook;
        cadence.touchAtStart = touchLook;
        return;
    }
    const double seconds = static_cast<double>(armTicksToNs(now - cadence.startTick)) * 1e-9;
    if (seconds < 2.0) return;
    cadence.done = true;
    logLine("controllers: the console looks at its buttons %.0f times a second and at its touch screen %.0f times",
            static_cast<double>(buttonLook - cadence.buttonsAtStart) / seconds,
            static_cast<double>(touchLook - cadence.touchAtStart) / seconds);
}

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
    padInitializeDefault(&quickPad);
    hidInitializeTouchScreen();
    startSensors();
    startMotors();
    buzzTick = armGetSystemTick();
}

void shutdown() {
    stopMotors();
    stopSensors();
    appletSetMediaPlaybackState(false);
    socketExit();
}

bool acceleratedDrawing() { return true; }

void handleEvent(const SDL_Event&) {}

void readInput(RawInput& input) {
    const u64 touchLook = readButtonsAndTouches(pad, input.buttons, input.touchCount, input.touches);

    // libnx reports up as positive, the app wants screen directions.
    const HidAnalogStickState left = padGetStickPos(&pad, 0);
    const HidAnalogStickState right = padGetStickPos(&pad, 1);
    input.leftX = static_cast<float>(left.x) / JOYSTICK_MAX;
    input.leftY = -static_cast<float>(left.y) / JOYSTICK_MAX;
    input.rightX = static_cast<float>(right.x) / JOYSTICK_MAX;
    input.rightY = -static_cast<float>(right.y) / JOYSTICK_MAX;

    // Motion. A pair held apart has a sensor in each hand. Otherwise there is
    // one: in a controller in one piece if there is one, else in the console.
    const u32 style = padGetStyleSet(&pad);
    const u32 attributes = padGetAttributes(&pad);
    noteControllers(style, attributes);
    noteCadence(style, touchLook);
    if (style & HidNpadStyleTag_NpadJoyDual) {
        // A Joy-Con that is not connected is not asked. If neither says it is, both are: the sensors know best.
        const bool leftThere = attributes & HidNpadAttribute_IsLeftConnected;
        const bool rightThere = attributes & HidNpadAttribute_IsRightConnected;
        if (leftThere || !rightThere) readSensor(kLeftSensor, input.motion[0]);
        if (rightThere || !leftThere) readSensor(kRightSensor, input.motion[1]);
    } else if (style & HidNpadStyleTag_NpadFullKey) {
        readSensor(kWholeSensor, input.motion[1]);
    } else if (style & HidNpadStyleTag_NpadHandheld) {
        readSensor(kConsoleSensor, input.motion[1]);
    }
    updateBuzz(style);
}

bool quickInputAvailable() { return true; }

void readQuickInput(QuickSample& sample) {
    readButtonsAndTouches(quickPad, sample.buttons, sample.touchCount, sample.touches);
}

void buzz(int hand, float strength, float hertz) {
    if (hand < 0 || hand > 1 || !(strength > 0.0f) || !(hertz > 1.0f) || !std::isfinite(hertz)) return;
    // The little weights in a controller swing best between 110 and 220 Hz:
    // the pitch is moved there by octaves, so it is still the note.
    while (hertz >= 220.0f) hertz *= 0.5f;
    while (hertz < 110.0f) hertz *= 2.0f;
    Buzz& target = buzzes[hand];
    target.strength = std::min(1.0f, strength) * kBuzzLimit;
    target.hertz = hertz;
    target.age = 0.0f;
    target.active = true;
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

// ---------------------------------------------------------------------------
// Sound without SDL in between
// ---------------------------------------------------------------------------
//
// The audio renderer is set up exactly the way SDL's audio driver sets it up:
// the same wishes, the same calls in the same order, one voice that plays
// 16-bit stereo out of one block of memory. That way is known to work. What
// differs comes after: the pieces are a tick long instead of a buffer long,
// and nobody waits for one to be played before the next is handed over.

namespace {

// Twice what the renderer holds for a voice, so a free piece is always there.
constexpr int kPieces = 8;
constexpr size_t kPieceBytes = kDirectAudioPieceFrames * 2 * sizeof(int16_t);
constexpr size_t kSoundBytes = kPieces * kPieceBytes;
constexpr size_t kPoolBytes = (kSoundBytes + 0xFFF) & ~static_cast<size_t>(0xFFF);  // the renderer takes whole pages

struct DirectAudio {
    bool rendererOpen = false;
    bool driverOpen = false;
    AudioDriver driver = {};
    void* pool = nullptr;
    AudioDriverWaveBuf pieces[kPieces] = {};
    int next = 0;  // the piece that is queued next: they are used in a circle
};
DirectAudio direct;

bool pieceIsFree(const AudioDriverWaveBuf& piece) {
    return piece.state == AudioDriverWaveBufState_Free || piece.state == AudioDriverWaveBufState_Done;
}

int16_t* pieceMemory(int index) {
    return static_cast<int16_t*>(direct.pool) + static_cast<size_t>(index) * kDirectAudioPieceFrames * 2;
}

// Says what went wrong and puts everything away again. Always false, for `return`.
bool directAudioFailed(std::string& problem, const char* what, Result result = 0) {
    char text[96];
    if (R_FAILED(result)) {
        std::snprintf(text, sizeof text, "%s failed with 0x%x", what, static_cast<unsigned>(result));
    } else {
        std::snprintf(text, sizeof text, "%s failed", what);
    }
    problem = text;
    directAudioClose();
    return false;
}

}  // namespace

bool directAudioOpen(std::string& problem) {
    problem.clear();
    directAudioClose();

    AudioRendererConfig config = {};
    config.output_rate = AudioRendererOutputRate_48kHz;
    config.num_voices = 24;
    config.num_effects = 0;
    config.num_sinks = 1;
    config.num_mix_objs = 1;
    config.num_mix_buffers = 2;

    Result result = audrenInitialize(&config);
    if (R_FAILED(result)) return directAudioFailed(problem, "audrenInitialize", result);
    direct.rendererOpen = true;
    result = audrvCreate(&direct.driver, &config, 2);
    if (R_FAILED(result)) return directAudioFailed(problem, "audrvCreate", result);
    direct.driverOpen = true;

    // One block of memory for all pieces. Every piece is described as the whole block,
    // with the place of its frames in it.
    direct.pool = memalign(AUDREN_MEMPOOL_ALIGNMENT, kPoolBytes);
    if (!direct.pool) return directAudioFailed(problem, "memalign");
    std::memset(direct.pool, 0, kPoolBytes);
    for (int i = 0; i < kPieces; ++i) {
        AudioDriverWaveBuf& piece = direct.pieces[i];
        piece.data_raw = direct.pool;
        piece.size = kSoundBytes;
        piece.start_sample_offset = i * kDirectAudioPieceFrames;
        piece.end_sample_offset = piece.start_sample_offset + kDirectAudioPieceFrames;
    }
    const int pool = audrvMemPoolAdd(&direct.driver, direct.pool, kPoolBytes);
    if (pool < 0 || !audrvMemPoolAttach(&direct.driver, pool)) return directAudioFailed(problem, "audrvMemPoolAdd");

    static const u8 kSinkChannels[] = {0, 1};
    if (audrvDeviceSinkAdd(&direct.driver, AUDREN_DEFAULT_DEVICE_NAME, 2, kSinkChannels) < 0) {
        return directAudioFailed(problem, "audrvDeviceSinkAdd");
    }

    result = audrenStartAudioRenderer();
    if (R_FAILED(result)) return directAudioFailed(problem, "audrenStartAudioRenderer", result);

    if (!audrvVoiceInit(&direct.driver, 0, 2, PcmFormat_Int16, kSampleRate)) {
        return directAudioFailed(problem, "audrvVoiceInit");
    }
    audrvVoiceSetDestinationMix(&direct.driver, 0, AUDREN_FINAL_MIX_ID);
    audrvVoiceSetMixFactor(&direct.driver, 0, 1.0f, 0, 0);
    audrvVoiceSetMixFactor(&direct.driver, 0, 0.0f, 0, 1);
    audrvVoiceSetMixFactor(&direct.driver, 0, 0.0f, 1, 0);
    audrvVoiceSetMixFactor(&direct.driver, 0, 1.0f, 1, 1);
    audrvVoiceStart(&direct.driver, 0);

    // The first exchanges tell the renderer about all of this. It has to accept it, and it
    // has to say that it took the memory: a piece in memory it did not take is counted as
    // played and never heard. (The feed would notice within a second, because such pieces
    // are gone faster than sound plays. But it is better not to start that way at all.)
    const int kTries = 4;
    for (int attempt = 0; attempt < kTries; ++attempt) {
        result = audrvUpdate(&direct.driver);
        if (R_FAILED(result)) return directAudioFailed(problem, "audrvUpdate", result);
        if (direct.driver.in_mempools[pool].state == AudioRendererMemPoolState_Attached) return true;
        directAudioWait(100);
    }
    return directAudioFailed(problem, "handing the renderer the memory for the sound");
}

void directAudioClose() {
    if (direct.driverOpen) audrvClose(&direct.driver);
    if (direct.rendererOpen) audrenExit();
    std::free(direct.pool);  // the renderer is gone, nobody reads it any more
    direct = DirectAudio();
}

bool directAudioWait(int milliseconds) {
    return R_SUCCEEDED(eventWait(audrenGetFrameEvent(), static_cast<u64>(milliseconds) * 1000000ull));
}

bool directAudioUpdate(uint32_t& played, int& room) {
    if (R_FAILED(audrvUpdate(&direct.driver))) return false;
    // The driver's count of the pieces the renderer is done with: what SDL's driver goes by as well.
    played = audrvVoiceGetWaveBufSeq(&direct.driver, 0);
    room = 0;
    while (room < kPieces && pieceIsFree(direct.pieces[(direct.next + room) % kPieces])) ++room;
    return true;
}

int16_t* directAudioPiece() { return pieceIsFree(direct.pieces[direct.next]) ? pieceMemory(direct.next) : nullptr; }

bool directAudioQueue() {
    // The renderer reads the memory from another place than the app writes it: push it out of the cache first.
    armDCacheFlush(pieceMemory(direct.next), kPieceBytes);
    if (!audrvVoiceAddWaveBuf(&direct.driver, 0, &direct.pieces[direct.next])) return false;
    direct.next = (direct.next + 1) % kPieces;
    return true;
}

bool textInput(const char* guide, const std::string& initial, int maxLength, std::string& out) {
    SwkbdConfig keyboard;
    if (R_FAILED(swkbdCreate(&keyboard, 0))) return false;
    swkbdConfigMakePresetDefault(&keyboard);
    swkbdConfigSetGuideText(&keyboard, guide);
    swkbdConfigSetInitialText(&keyboard, initial.c_str());
    swkbdConfigSetStringLenMax(&keyboard, static_cast<u32>(maxLength));
    // UTF-8 takes up to four bytes a character.
    std::string text(static_cast<size_t>(maxLength) * 4 + 1, '\0');
    const Result result = swkbdShow(&keyboard, &text[0], text.size());
    swkbdClose(&keyboard);
    if (R_FAILED(result)) return false;  // also when the player backed out
    out = text.c_str();
    return true;
}

const char* name() { return "switch"; }

}  // namespace platform
}  // namespace siu
