// The app: owns the engine, the window and the UI state, runs the main loop
// and offers the actions that buttons, touches and other inputs trigger.
#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include <SDL.h>

#include "app/audio_output.h"
#include "app/canvas.h"
#include "app/input.h"
#include "app/motion.h"
#include "app/quick_pads.h"
#include "app/sound_bank.h"
#include "app/sound_library.h"
#include "app/sway_player.h"
#include "app/theme.h"
#include "core/audio_health.h"
#include "core/engine.h"
#include "core/keys.h"
#include "core/settings.h"
#include "core/song_starter.h"
#include "core/songs.h"

namespace siu {

// Who owns a touch. Chosen on the frame the finger lands.
namespace Zone {
enum : int {
    None = 0,
    Blocked,  // swallowed, for example by the dimmed area around the help panel
    TabPads,
    TabSequencer,
    Play,
    Record,
    Tempo,
    Swing,
    Pattern,
    Bank,
    Help,
    Mascot,
    PetCard,  // index: the card in the mascot picker
    Pad,
    StepCell,
    TrackLabel,
    PageSwitch,
    HelpClose,
    HelpExit,
    TabDrift,
    DriftPond,
    DriftPower,
    DriftControl,
    TabMixer,
    MixerFader,  // index: the strip, see MixerScreen
    MixerName,   // the name at the top of a pad strip: plays the pad
    TabSway,
    SwayReeds,    // index: the reed the finger plucked last
    SwayChord,    // index: the chord card
    SwayHold,     // the chip that makes a chord hold itself
    SwayControl,  // index: the control
};
}  // namespace Zone

// The sound browser lies over the screens and has zones of its own.
namespace Zone {
enum : int {
    BrowserList = 100,
    BrowserCategory,
    BrowserKeep,
    BrowserCancel,
};
}  // namespace Zone

// So does the songs panel.
namespace Zone {
enum : int {
    SongsRow = 120,  // index: the row, 0 is "save"
    SongsPrompt,
    SongsMake,
    SongsMidi,
    SongsPutBack,
    SongsClose,
    SongsMySamples,
    SongsSamplePrompt,
    SongsPromptBack,
    HelpSongs,  // the songs button on the help panel
};
}  // namespace Zone

struct AppOptions {
    bool headless = false;      // fixed time step and no audio device, for tests and screenshots
    std::string screenshotDir;  // run the scripted tour and save a picture of every screen here
    std::string dataDir;        // overrides the platform's data folder
};

// Animation state of one pad.
struct PadVisual {
    float flash = 0.0f;    // 1 right after a hit, fades to 0
    bool pressed = false;  // a finger or button is holding it down
    float press = 0.0f;    // follows `pressed` smoothly
    uint32_t seenTriggers = 0;
};

// The little character in the corner. All values are 0 at rest.
struct MascotState {
    float squash = 0.0f;
    float blink = 0.0f;  // seconds left with closed eyes
    float mouth = 0.0f;
    float lookX = 0.0f, lookY = 0.0f;
    float nextBlink = 3.0f;
    float perk = 0.0f;  // 1 right after a hit: ears up
    float wag = 0.0f;   // seconds of wagging left after a hit while the beat is stopped
};

struct UiState {
    Module module = Module::Pads;
    int bank = 0;
    int selectedPad = 0;  // 0..kNumPads-1: the track the cursor is on, the pad the step strip shows
    int cursorStep = 0;
    int driftCursor = 0;       // the selected control on the drift screen
    int swayCursor = 0;        // the selected control on the sway screen
    int mixerBus = -1;         // the selected group fader on the mixer, -1 when a pad strip is selected
    bool shift = false;        // ZL is held
    bool erasing = false;      // ZL and ZR are held: hits clear a pad instead of playing it
    bool recordLatch = false;  // record armed from the touch screen
    bool recordArmed = false;  // latch or ZR
    bool helpOpen = false;
    double time = 0.0;  // seconds since the app started
    std::array<PadVisual, kNumPads> pads;
    MascotState mascot;
    Pet pet = Pet::Unset;        // which mascot sits in the corner
    bool petPickerOpen = false;  // the panel that asks: dog person or cat person?
    int petCursor = 0;           // the card the cursor is on
    float petPickerAge = 0.0f;   // seconds since the panel opened
    std::string toastText;
    float toastTime = 0.0f;

    // From settings.txt: how tilting a controller plays, and whether a plucked note is felt in the hand.
    MotionMode motionMode = MotionMode::On;
    bool rumble = true;
};

class SoundBrowser;  // app/sound_browser.h
class SongsPanel;    // app/songs_panel.h
class TopBar;
class PadsScreen;
class SequencerScreen;
class DriftScreen;
class SwayScreen;
class MixerScreen;
class HelpOverlay;
class PetPicker;

class App {
public:
    App();
    ~App();

    bool init(const AppOptions& options);
    void run();
    void shutdown();

    // ---- Actions ------------------------------------------------------------
    // Every way of playing a pad ends up here: touch, buttons, keyboard and,
    // later, motion. Velocity is 0..1.
    void hitPad(int pad, float velocity);
    void selectPad(int pad);
    void setBank(int bank);
    void setModule(Module module);
    void changeTempo(int delta);
    void changeSwing(int deltaPercent);
    void changePattern(int delta);
    void togglePlay();
    void toggleRecordLatch();
    void toggleMetronome();
    void toggleDrone();
    // The way the controllers are held right now becomes the rest position of the motion.
    void centerMotion(bool announce);
    void changeMotionMode(int direction);
    void openPetPicker();
    void choosePet(Pet pet);  // closes the picker and remembers the answer
    void tapTempo();
    void saveProject(bool announce);
    void rememberForUndo();  // call before an edit that is hard to take back by hand
    void undo();
    void toast(const std::string& message, float seconds = 2.2f);
    void quit() { running_ = false; }

    // Opens the panel that puts another sound on a pad.
    void openSoundBrowser(int pad);
    bool soundBrowserOpen() const;
    // Writes which sound the player chose for each pad to pad-sounds.txt.
    bool savePadSounds();

    // ---- Songs ----------------------------------------------------------------
    // The panel that saves, opens and exports songs and starts new ones.
    void openSongsPanel();
    bool songsPanelOpen() const;
    // What keys.txt turned on. Without a Claude key the song starter is not shown.
    const Keys& keys() const { return keys_; }
    // The song the beat was last saved as, opened from or started as. Empty name: none yet.
    const SongInfo& currentSong() const { return currentSong_; }
    std::vector<std::string> songNames() const;
    bool saveSong(const std::string& name);
    bool loadSong(const std::string& name);
    bool exportMidi();
    // Replaces the beat with the song starter's plan, and the starter's pads with its sounds.
    void startFromPlan(const StarterPlan& plan, const std::string& prompt);
    // Puts WAV files named after parts ("kick.wav", "bass.wav", "chord.wav") from
    // the samples folder on their pads. Returns how many went on.
    int usePartSamples(bool announce);
    // Writes songs/<name>.brief.md: what to ask Claude with Splice for this song.
    bool writeSampleBrief();
    std::string sampleBriefPath() const;
    // Where this song's own samples go: samples/<song name>/, or samples/beat/ before it has a name.
    std::string songFolderName() const;
    std::string songSamplesDir() const;
    // The request for samples to paste into an AI assistant, as the panel shows it.
    std::string samplePromptText() const;
    // Opening a song or starting one can be taken back once.
    bool canPutBack() const { return !putBack_.empty(); }
    void putBack();

    // ---- Shared state ---------------------------------------------------------
    Engine& engine() { return engine_; }
    SoundBank& sounds() { return sounds_; }
    SoundLibrary& library() { return library_; }
    Canvas& canvas() { return canvas_; }
    Input& input() { return input_; }
    SwayPlayer& swayPlayer() { return swayPlayer_; }
    UiState ui;

    // What the hands do with the motion sensors, the way sway wants it: with
    // one sensor only, it is the right hand.
    void readHands(HandMotion& left, HandMotion& right) const;
    bool motionFound() const;  // there is a motion sensor
    // The sway screen calls this in every frame in which the buttons are its
    // own. True when they were not in the frame before.
    bool swayTakesButtons();

    // The pattern shown on screen: a queued pattern counts once it is requested.
    int shownPattern() const;
    Color accent() const { return theme::moduleColor(ui.module); }
    const char* version() const;

private:
    void frame(double dt);
    void update(double dt);
    void handleButtons(double dt);
    void handleTouches(double dt);
    void updateAnimations(double dt);
    void updateAutosave(double dt);
    void updateTakeUndo(bool recording, double dt);
    void draw();
    void drawToast();
    void runTour();
    uint32_t projectFingerprint() const;
    void restorePadSounds();
    void restoreCardSounds();
    void pollLibrary();
    void updateMotion(double dt);
    void feelSway();
    bool openAudio();
    bool openBufferedAudio(int bufferFrames);
    bool openDirectAudio();
    void updateAudioHealth();
    void updateDirectAudio();
    void logDirectAudio(const AudioOutput::DirectState& state);
    bool padsTakeHits() const;
    void noteQuickAnswer(const QuickPads::Answer& answer);
    void clearPadTrack(int pad);
    void saveSettingsFile();
    void applyPadSources(const PadSources& wanted);
    void rememberForPutBack();

    AppOptions options_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    Engine engine_;
    SoundBank sounds_;
    // The pads that do not wait for the picture, see app/quick_pads.h. Declared before the sound output,
    // like the engine: the thread of that output uses both for as long as it runs.
    QuickPads quickPads_;
    AudioOutput audio_;
    Canvas canvas_;
    Input input_;

    TopBar* topBar_ = nullptr;
    PadsScreen* padsScreen_ = nullptr;
    SequencerScreen* sequencerScreen_ = nullptr;
    DriftScreen* driftScreen_ = nullptr;
    SwayScreen* swayScreen_ = nullptr;
    MixerScreen* mixerScreen_ = nullptr;
    HelpOverlay* helpOverlay_ = nullptr;
    PetPicker* petPicker_ = nullptr;

    // Sounds from the library and the card, and the panel that picks them.
    SoundLibrary library_;
    std::unique_ptr<SoundBrowser> soundBrowser_;
    std::unique_ptr<SongsPanel> songsPanel_;
    Keys keys_;
    SongInfo currentSong_;
    std::string songsDir_;
    std::string putBack_;  // the song as it was before the last open or start, empty when there is nothing
    std::string padSoundsPath_;
    std::vector<int> restoreTickets_;  // saved pad sounds that are still loading after the start
    int restoreFailures_ = 0;

    bool running_ = false;
    bool ready_ = false;  // init() finished: there is a project worth saving on the way out
    bool ttfReady_ = false;
    std::string dataDir_;
    std::string projectPath_;
    std::string settingsPath_;

    // Undo: one step back for the pattern that was changed last.
    struct Snapshot {
        bool valid = false;
        int pattern = 0;
        std::array<Step, kNumPads * kNumSteps> steps;
    };
    void capturePattern(Snapshot& snapshot) const;
    bool patternChangedSince(const Snapshot& snapshot) const;
    Snapshot undo_;
    // The pattern as it was when the running take began. It becomes the undo
    // step once the take has changed the pattern, see updateTakeUndo().
    Snapshot takeStart_;
    double sinceTake_ = 0.0;  // seconds since that take stopped

    std::vector<double> taps_;  // times of recent tap tempo presses
    double exitHold_ = 0.0;     // how long plus and minus have been held together
    uint32_t savedFingerprint_ = 0;
    double sinceEdit_ = 0.0;
    double sinceAutosaveCheck_ = 0.0;
    uint32_t lastFingerprint_ = 0;
    bool playbackFlag_ = false;
    bool wasRecording_ = false;
    bool samplesAnnounced_ = false;

    // Sway: what the motion sensors say about each hand, and who plays what.
    Motion motion_[kNumMotionSensors];
    SwayPlayer swayPlayer_;
    bool swayHasButtons_ = false;   // the sway screen has the buttons in this frame
    bool swayHadButtons_ = false;   // and it had them in the one before
    bool settingsChanged_ = false;  // settings.txt is behind: it is written when the hands are still
    uint32_t seenReeds_[sway::kNumStrings] = {};
    bool sensorSeen_[kNumMotionSensors] = {};
    int sensorNotes_ = 0;  // lines the log has spent on sensors that come and go

    // Frame times for the log, to see how a console keeps up.
    long frames_ = 0;
    long slowFrames_ = 0;
    double worstFrame_ = 0.0;

    // The sound card: does it get its audio in time, and what did it need so far?
    AudioHealth audioHealth_;
    bool audioWatched_ = false;     // false for SDL's pretend sound cards, which keep no steady time
    bool audioAtLargest_ = false;   // the largest buffer breaks up too, and the log has said so
    int audioBufferKept_ = 0;       // the buffer size settings.txt holds for this device, 0 for the usual one
    bool audioBuffered_ = false;    // settings.txt asks for SDL's buffers, also where sound can be fed directly
    bool directAnnounced_ = false;  // the direct way: the log has said what it measured...
    uint32_t directRaised_ = 0;     // ...and how many times it put a piece more on the way

    // The pads that do not wait for the picture (quickPads_ above).
    bool quickPadsOn_ = true;      // false for "quick-pads off" in settings.txt
    bool quickAnnounced_ = false;  // the log has said that the feeding thread reads the buttons...
    uint32_t quickTakenBack_ = 0;  // ...and how many times the UI took them back
    long screenHits_ = 0;          // hits the UI thread started itself
};

}  // namespace siu
