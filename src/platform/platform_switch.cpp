// Nintendo Switch: buttons and touch come straight from libnx, which gives
// every button its real name and keeps input independent of SDL's joystick
// numbering.
#include "platform/platform.h"

#include <malloc.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <switch.h>

#include "core/config.h"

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
