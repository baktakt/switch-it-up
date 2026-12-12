#include "app/app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "app/mascot.h"
#include "app/songs_panel.h"
#include "app/widgets.h"
#include "core/dsp.h"
#include "core/files.h"
#include "core/log.h"
#include "core/midi.h"
#include "core/project.h"
#include "core/wav.h"
#include "platform/platform.h"

#ifndef SIU_VERSION
#define SIU_VERSION "dev"
#endif

namespace siu {
namespace {

constexpr double kMaxFrameTime = 0.05;
constexpr double kSlowFrameTime = 0.025;  // a frame at 60 per second takes 0.0167
constexpr double kExitHoldSeconds = 0.8;
constexpr double kTakeGraceSeconds = 0.3;  // how long after a take its last hit may still reach the pattern
constexpr size_t kSampleMemoryFull = 128u * 1024 * 1024;
constexpr size_t kSampleMemoryLimited = 24u * 1024 * 1024;
// Sounds tried or chosen in the browser stay in memory until the app closes.
constexpr size_t kBrowserMemoryFull = 96u * 1024 * 1024;
constexpr size_t kBrowserMemoryLimited = 16u * 1024 * 1024;
// A console or a controller in two hands is not tilted as far as a Joy-Con in
// a fist: with a single motion sensor a small movement counts for more.
constexpr float kSingleSensorReach = 1.5f;

// A corner of the real sound library, for the tour: it runs without a network.
const char kTourLibrary[] =
    "switch-it-up sounds 1\n"
    "sound\tsounds/kicks/808.wav\t53782\t560\tEKVelika\tCC0-1.0\n"
    "sound\tsounds/kicks/acoustic-hard.wav\t66784\t695\tmenegass\tCC0-1.0\n"
    "sound\tsounds/kicks/acoustic-soft.wav\t54040\t562\tmenegass\tCC0-1.0\n"
    "sound\tsounds/kicks/ada.wav\t9816\t102\tadammusic18\tCC0-1.0\n"
    "sound\tsounds/kicks/boom.wav\t329188\t1714\tSnapper4298\tCC0-1.0\n"
    "sound\tsounds/kicks/chip.wav\t20100\t104\tIanStarGem\tCC0-1.0\n"
    "sound\tsounds/kicks/elec-hollow.wav\t29932\t156\tlooppool\tCC0-1.0\n"
    "sound\tsounds/kicks/elec-soft.wav\t26240\t136\tlooppool\tCC0-1.0\n"
    "sound\tsounds/kicks/fat.wav\t22336\t232\tcubix\tCC0-1.0\n"
    "sound\tsounds/kicks/gas.wav\t42970\t447\tmenegass\tCC0-1.0\n"
    "sound\tsounds/kicks/haus.wav\t42272\t220\tRodrigo The Mad\tCC0-1.0\n"
    "sound\tsounds/kicks/heavy.wav\t25978\t270\tZajo\tCC0-1.0\n"
    "sound\tsounds/kicks/jazz.wav\t140040\t729\ttripjazz\tCC0-1.0\n"
    "sound\tsounds/kicks/klub.wav\t70864\t369\tzgump\tCC0-1.0\n"
    "sound\tsounds/kicks/mehackit.wav\t163152\t850\thullum\tCC0-1.0\n"
    "sound\tsounds/kicks/pure.wav\t41636\t433\tEKVelika\tCC0-1.0\n"
    "sound\tsounds/kicks/sone.wav\t78556\t409\tsoneproject\tCC0-1.0\n"
    "sound\tsounds/kicks/tek.wav\t46172\t240\tDWSD\tCC0-1.0\n"
    "sound\tsounds/kicks/zome.wav\t88312\t460\tDolfeus\tCC0-1.0\n"
    "sound\tsounds/kicks/zum.wav\t25312\t132\tn1ghthawk\tCC0-1.0\n"
    "sound\tsounds/snares/acoustic-hard.wav\t42758\t445\tmenegass\tCC0-1.0\n"
    "sound\tsounds/snares/acoustic-soft.wav\t30264\t315\tmenegass\tCC0-1.0\n"
    "sound\tsounds/claps/snap-2.wav\t33484\t174\tPeram\tCC0-1.0\n"
    "sound\tsounds/claps/snap.wav\t59176\t308\tSoundCollectah\tCC0-1.0\n"
    "sound\tsounds/hats/acoustic-closed.wav\t19912\t207\tmenegass\tCC0-1.0\n"
    "sound\tsounds/hats/acoustic-open.wav\t173266\t1804\tmenegass\tCC0-1.0\n"
    "sound\tsounds/cymbals/crash-hard.wav\t157372\t1639\tmenegass\tCC0-1.0\n"
    "sound\tsounds/cymbals/crash-soft.wav\t91218\t950\tmenegass\tCC0-1.0\n"
    "sound\tsounds/toms/elec-fuzz.wav\t71428\t372\tlooppool\tCC0-1.0\n"
    "sound\tsounds/toms/hi-hard.wav\t70860\t738\tmenegass\tCC0-1.0\n"
    "sound\tsounds/percussion/bell-2.wav\t1047320\t5455\thullum\tCC0-1.0\n"
    "sound\tsounds/percussion/bell.wav\t1290132\t6719\tAlaskaRobotics\tCC0-1.0\n"
    "sound\tsounds/bass/dnb-f.wav\t167192\t871\tExsomniel\tCC0-1.0\n"
    "sound\tsounds/bass/drop-c.wav\t452956\t2359\tani_music\tCC0-1.0\n"
    "sound\tsounds/tones/beep.wav\t10200\t106\tlooppool\tCC0-1.0\n"
    "sound\tsounds/tones/bell.wav\t26758\t278\tlooppool\tCC0-1.0\n"
    "sound\tsounds/voices/burp.wav\t76200\t793\tanas76\tCC0-1.0\n"
    "sound\tsounds/voices/glitch-robot-1.wav\t196480\t1023\thullum\tCC0-1.0\n"
    "sound\tsounds/fx/backspin.wav\t203804\t1061\til112\tCC0-1.0\n"
    "sound\tsounds/fx/crow.wav\t46186\t481\tdavidworksonline\tCC0-1.0\n"
    "sound\tsounds/ambient/choir.wav\t301784\t1572\tExsomniel\tCC0-1.0\n"
    "sound\tsounds/ambient/drone.wav\t846464\t4408\tAutistic Lucario\tCC0-1.0\n"
    "sound\tsounds/loops/3d-printer.wav\t1528208\t7959\thullum\tCC0-1.0\n"
    "sound\tsounds/loops/arovane-a.wav\t2835364\t14767\tUwe Zahn (Arovane)\tCC0-1.0\n";

float approach(float value, float target, float rate, double dt) {
    const float amount = 1.0f - std::exp(-rate * static_cast<float>(dt));
    return value + (target - value) * amount;
}

}  // namespace

App::App()
    : topBar_(new TopBar),
      padsScreen_(new PadsScreen),
      sequencerScreen_(new SequencerScreen),
      driftScreen_(new DriftScreen),
      swayScreen_(new SwayScreen),
      mixerScreen_(new MixerScreen),
      helpOverlay_(new HelpOverlay),
      petPicker_(new PetPicker) {}

App::~App() {
    delete topBar_;
    delete padsScreen_;
    delete sequencerScreen_;
    delete driftScreen_;
    delete swayScreen_;
    delete mixerScreen_;
    delete helpOverlay_;
    delete petPicker_;
}

const char* App::version() const { return SIU_VERSION; }

bool App::init(const AppOptions& options) {
    options_ = options;
    platform::init();

    dataDir_ = options_.dataDir.empty() ? platform::dataDirectory() : options_.dataDir;
    if (!dataDir_.empty() && dataDir_.back() != '/') dataDir_ += '/';
    projectPath_ = dataDir_ + "project.siu";
    settingsPath_ = dataDir_ + "settings.txt";
    songsDir_ = dataDir_ + "songs/";
    const std::string samplesDir = dataDir_ + "samples";
    const bool haveFolders = makeDirectories(samplesDir);

    // On a console the log file is the only way to see what went wrong.
    if (!options_.headless) logToFile(dataDir_ + "log.txt");
    logLine("switch it up %s on %s%s", version(), platform::name(), platform::limitedMemory() ? ", applet mode" : "");
    if (!haveFolders) logLine("cannot create %s", samplesDir.c_str());

    Uint32 systems = SDL_INIT_VIDEO | SDL_INIT_TIMER;
    if (!options_.headless) systems |= SDL_INIT_AUDIO;
    if (SDL_Init(systems) != 0) {
        logLine("SDL_Init failed: %s", SDL_GetError());
        return false;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");  // smooth edges when textures are scaled
    const bool accelerated = platform::acceleratedDrawing();
    if (!accelerated) {
        logLine("the graphics card cannot be used for drawing on this computer, drawing in software");
        // SDL must not go near the graphics driver at all. Left to itself it would still
        // try the driver to put the finished picture into the window.
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
        SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    }

#ifdef __SWITCH__
    window_ = SDL_CreateWindow("switch it up", 0, 0, static_cast<int>(theme::kScreenWidth),
                               static_cast<int>(theme::kScreenHeight), 0);
#else
    window_ = SDL_CreateWindow("switch it up", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               static_cast<int>(theme::kScreenWidth), static_cast<int>(theme::kScreenHeight),
                               SDL_WINDOW_RESIZABLE);
#endif
    if (!window_) {
        logLine("SDL_CreateWindow failed: %s", SDL_GetError());
        return false;
    }
    if (accelerated) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!renderer_) logLine("no accelerated renderer (%s), drawing in software", SDL_GetError());
    }
    if (!renderer_) {
        // In a window the frames keep the pace of the screen. The tour draws as fast as it can.
        const Uint32 pace = options_.headless ? 0 : SDL_RENDERER_PRESENTVSYNC;
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE | pace);
    }
    if (!renderer_) {
        logLine("SDL_CreateRenderer failed: %s", SDL_GetError());
        return false;
    }
    SDL_RendererInfo rendererInfo;
    int outputWidth = 0, outputHeight = 0;
    if (SDL_GetRendererInfo(renderer_, &rendererInfo) == 0 &&
        SDL_GetRendererOutputSize(renderer_, &outputWidth, &outputHeight) == 0) {
        logLine("video: %s, renderer %s, %dx%d", SDL_GetCurrentVideoDriver(), rendererInfo.name, outputWidth,
                outputHeight);
    }
    // The UI is laid out for the Switch screen. Anything else gets it scaled.
    SDL_RenderSetLogicalSize(renderer_, static_cast<int>(theme::kScreenWidth), static_cast<int>(theme::kScreenHeight));

    if (TTF_Init() != 0) {
        logLine("TTF_Init failed: %s", TTF_GetError());
        return false;
    }
    ttfReady_ = true;
    if (!canvas_.init(renderer_)) {
        logLine("canvas setup failed: %s", SDL_GetError());
        return false;
    }

    const Uint64 beforeKits = SDL_GetPerformanceCounter();
    sounds_.buildKits(engine_);
    logLine("kits built in %.0f ms", static_cast<double>(SDL_GetPerformanceCounter() - beforeKits) * 1000.0 /
                                         static_cast<double>(SDL_GetPerformanceFrequency()));

    // The beat from last time. It is written like a song, so it remembers which song it was.
    std::string projectError;
    const auto loadLastBeat = [this, &projectError]() {
        std::string text;
        recoverTextFile(projectPath_);
        if (!readTextFile(projectPath_, text)) {
            projectError = "cannot read project file";
            return false;
        }
        PadSources ignored;  // pad sounds have a file of their own
        return parseSong(engine_, text, ignored, currentSong_, &projectError);
    };
    if (loadLastBeat()) {
        logLine("project loaded from %s", projectPath_.c_str());
    } else if (fileExists(projectPath_)) {
        // Move the file aside, so the autosave does not write over something that could be repaired.
        const std::string kept = projectPath_ + ".broken";
        std::remove(kept.c_str());
        std::rename(projectPath_.c_str(), kept.c_str());
        logLine("project could not be read (%s), kept as %s", projectError.c_str(), kept.c_str());
        toast("could not read your beat. it is kept as project.siu.broken", 6.0f);
        loadDemoProject(engine_);
    } else {
        logLine("no project yet, starting with the demo beat");
        loadDemoProject(engine_);
    }
    savedFingerprint_ = lastFingerprint_ = projectFingerprint();

    // The mascot. Someone who has not picked one yet is asked right away.
    Settings settings;
    if (options_.headless) {
        settings.pet = Pet::Dog;  // nobody is there to answer
    } else if (loadSettings(settings, settingsPath_)) {
        logLine("settings loaded, mascot: %s", settings.pet == Pet::Unset ? "not picked yet" : petName(settings.pet));
    }
    ui.pet = settings.pet;
    ui.motionMode = settings.motion;
    ui.rumble = settings.rumble;
    if (ui.pet == Pet::Unset) openPetPicker();

    if (options_.headless) {
        // No sound card in this mode: frame() runs the engine by hand.
    } else {
        audioBufferKept_ = settings.audioBuffer;
        audioBuffered_ = settings.audioBuffered;
        quickPadsOn_ = settings.quickPads;
        if (!quickPadsOn_ && platform::quickInputAvailable()) {
            logLine("pads: settings.txt says quick-pads off, so the buttons are read once per picture");
        }
        audio_.setQuickPads(&quickPads_);
        if (!openAudio()) {
            logLine("no audio device: %s", SDL_GetError());
            toast("no audio device found", 4.0f);
        }
    }

    // The sounds the player chose in the browser, and the library they come from.
    // Without a window there is no network either, so the tour always looks the same.
    padSoundsPath_ = dataDir_ + "pad-sounds.txt";
    soundBrowser_.reset(new SoundBrowser);
    sounds_.setExtraBudget(platform::limitedMemory() ? kBrowserMemoryLimited : kBrowserMemoryFull);
    library_.start(dataDir_, !options_.headless);
    restorePadSounds();

    // Songs, and the keys that turn on the song starter. The tour never reads keys.txt.
    songsPanel_.reset(new SongsPanel);
    if (!options_.headless && loadKeys(keys_, dataDir_ + "keys.txt")) {
        logLine("keys.txt: song starter %s (%s), splice %s", keys_.songStarter() ? "on" : "off",
                keys_.claudeModel.c_str(), keys_.splice() ? "on" : "off");
    }

    sounds_.loadUserSamples(samplesDir, platform::limitedMemory() ? kSampleMemoryLimited : kSampleMemoryFull);

    if (platform::limitedMemory() && ui.toastTime <= 0.0f) {
        toast("applet mode: little memory. start from a game with r held for more", 6.0f);
    }
    running_ = true;
    ready_ = true;
    logLine("ready");
    return true;
}

void App::shutdown() {
    songsPanel_.reset();  // stops a song starter request that is still on its way
    // Keep the beat: write anything that changed since the last save.
    if (ready_ && !options_.headless && projectFingerprint() != savedFingerprint_) saveProject(false);
    if (ready_ && settingsChanged_) saveSettingsFile();
    if (frames_ > 0) {
        logLine("%ld frames, %ld took longer than %.0f ms, the longest %.0f ms", frames_, slowFrames_,
                kSlowFrameTime * 1000.0, worstFrame_ * 1000.0);
    }
    if (audio_.direct()) logDirectAudio(audio_.directState());
    // How the pads that do not wait for the picture did, where there could be any: see app/quick_pads.h.
    const QuickPads::Stats& quick = quickPads_.stats();
    if (quick.terms > 0) {
        logLine("pads: %u hits were started by the thread that feeds the sound and %ld by the screen", quick.hits,
                screenHits_);
        if (quick.sooner > 0) {
            logLine(
                "pads: %u of those hits came after the picture before had looked, and sounded %.1f ms sooner than "
                "the next picture could have found them, on average (%.1f ms at the most)",
                quick.sooner, static_cast<double>(quick.soonerSum) / 1000.0 / quick.sooner,
                static_cast<double>(quick.soonest) / 1000.0);
        }
        if (quick.terms > 1 || quick.takenBack > 0) {
            logLine(
                "pads: that thread took the buttons over %u times, and %u times it stood still and the screen "
                "took them back",
                quick.terms, quick.takenBack);
        }
    } else if (platform::quickInputAvailable()) {
        logLine("pads: %ld hits, all of them started by the screen", screenHits_);
    }
    if (audioHealth_.windows() > 0) {
        logLine(
            "audio: %d frames per buffer, the sound card took %.1f%% of real time at its worst, %d of %d checks "
            "were short",
            audio_.bufferFrames(), audioHealth_.lowestShare() * 100.0, audioHealth_.shortWindows(),
            audioHealth_.windows());
    }
    // How the motion sensors did, for whoever looks into a controller that plays the wrong way round.
    for (int sensor = 0; sensor < kNumMotionSensors; ++sensor) {
        const Motion& motion = motion_[sensor];
        if (!motion.agreementKnown()) continue;
        logLine("motion: sensor %d (%s), setting %s, the gyro agrees with the pull of the earth by %.2f and is %s",
                sensor, sensor == 0 ? "left joy-con" : "right joy-con, controller or console",
                motionModeName(ui.motionMode), static_cast<double>(motion.agreement()),
                motion.gyroUse() > 0 ? "used as it is" : (motion.gyroUse() < 0 ? "used turned around" : "left out"));
    }
    logLine(ready_ ? "leaving" : "leaving: the app could not start");
    ready_ = false;
    running_ = false;
    audio_.close();
    canvas_.shutdown();
    if (ttfReady_) TTF_Quit();
    ttfReady_ = false;
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    renderer_ = nullptr;
    window_ = nullptr;
    SDL_Quit();
    platform::shutdown();
}

void App::run() {
    if (!options_.screenshotDir.empty()) {
        runTour();
        return;
    }

    Uint64 last = SDL_GetPerformanceCounter();
    const double frequency = static_cast<double>(SDL_GetPerformanceFrequency());
    while (running_) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running_ = false;
            platform::handleEvent(event);
        }

        const Uint64 now = SDL_GetPerformanceCounter();
        double dt = static_cast<double>(now - last) / frequency;
        last = now;
        if (dt < 0.002) {
            SDL_Delay(2);  // no vsync on this display: do not spin
        }
        // The first frames include start-up work and say nothing about how the app runs.
        if (++frames_ > 30) {
            if (dt > kSlowFrameTime) ++slowFrames_;
            worstFrame_ = std::max(worstFrame_, dt);
        }
        dt = std::min(dt, kMaxFrameTime);

        // Where the thread that feeds the sound reads the buttons, this frame goes by what that thread
        // saw, and the hits it has started already are marked: see app/quick_pads.h.
        quickPads_.beforeRead(AudioOutput::clockNanoseconds(),
                              quickPadsOn_ && audio_.direct() && platform::quickInputAvailable());
        RawInput raw;
        platform::readInput(raw);
        quickPads_.afterRead(raw);
        input_.update(raw, dt);
        frame(dt);
    }
}

void App::frame(double dt) {
    if (options_.headless) {
        // No sound card in this mode: run the engine by hand so the sequencer moves.
        static float scratch[2 * 1024];
        int frames = static_cast<int>(dt * kSampleRate);
        while (frames > 0) {
            const int count = std::min(frames, 1024);
            engine_.render(scratch, count);
            frames -= count;
        }
    }
    update(dt);
    draw();
    SDL_RenderPresent(renderer_);
}

// ---------------------------------------------------------------------------
// The sound card
// ---------------------------------------------------------------------------

// The quickest way this device has: directly where that exists, unless
// settings.txt asks for SDL's buffers. A device that once needed a larger
// buffer than usual gets it again.
bool App::openAudio() {
    if (!audioBuffered_ && openDirectAudio()) return true;
    return openBufferedAudio(std::max(platform::audioBufferFrames(), audioBufferKept_));
}

bool App::openBufferedAudio(int bufferFrames) {
    audioHealth_.reset();
    if (!audio_.open(engine_, bufferFrames)) return false;
    const SDL_AudioSpec& spec = audio_.spec();
    const char* driver = SDL_GetCurrentAudioDriver();
    logLine("audio: %s, %d Hz, %d channels, %d frames per buffer", driver ? driver : "?", spec.freq,
            static_cast<int>(spec.channels), static_cast<int>(spec.samples));
    // SDL's pretend sound cards ("dummy" plays nothing, "disk" writes a file) time
    // themselves with a sleep and say nothing about a real one.
    audioWatched_ = driver && std::strcmp(driver, "dummy") != 0 && std::strcmp(driver, "disk") != 0;
    return true;
}

bool App::openDirectAudio() {
    audioHealth_.reset();
    std::string problem;
    if (!audio_.openDirect(engine_, problem)) {
        // Most devices have no such way, and that is not worth a word. A device that has
        // one and could not set it up says so: without a note, the direct way is playing.
        if (!problem.empty()) {
            logLine("audio: the direct way could not be set up (%s)", problem.c_str());
            toast("the quick way to play sound could not be set up: using the steady one", 5.0f);
        }
        return false;
    }
    logLine("audio: direct, %d Hz, 2 channels, pieces of %d frames", kSampleRate, audio_.bufferFrames());
    audioWatched_ = true;
    directAnnounced_ = false;
    directRaised_ = 0;
    return true;
}

// Everything the direct way counted, in one line.
void App::logDirectAudio(const AudioOutput::DirectState& state) {
    if (state.ahead == 0) {
        // It never got as far as playing anything.
        if (state.measured) {
            logLine("audio: direct, the system tells %d ticks later what it has played (%d at best)", state.newsDelay,
                    state.shortestNewsDelay);
        } else {
            logLine("audio: direct, nothing measured yet");
        }
        return;
    }
    logLine(
        "audio: direct, %d pieces on their way, %u holes (%u ticks without sound), %u late wake-ups (the worst by "
        "%d ticks), %u pauses, %u slow turns (the longest %.1f ms)",
        state.ahead, state.holes, state.emptyTicks, state.lateWakes, state.latestWake, state.pauses, state.slowTurns,
        state.longestTurn * 1000.0);
    // Whether the system works the way the feed assumes: 0 and 0 if it does.
    logLine("audio: direct, the system's count of played pieces was %u behind what the feed expected and %u ahead",
            state.behind, state.early);
}

// Follows the direct way: what it found out goes to the log, and when it does
// not hold up, sound goes through SDL's buffers for the rest of this run. The
// next start tries again: a busy moment should not cost the quick way for good.
void App::updateDirectAudio() {
    const AudioOutput::DirectState state = audio_.directState();
    if (state.ahead > 0 && !directAnnounced_) {
        directAnnounced_ = true;
        logLine("audio: the system tells %d ticks later what it has played (%d at best), so %d pieces go on their way",
                state.newsDelay, state.shortestNewsDelay, state.ahead - static_cast<int>(state.raised));
    }
    if (state.raised > directRaised_) {
        directRaised_ = state.raised;
        logLine("audio: %u holes in the sound, %d pieces go on their way from now on", state.holes, state.ahead);
    }

    if (state.gaveUp != AudioFeed::GaveUp::No) {
        logLine("audio: the direct way did not hold up: %s", describe(state.gaveUp));
    } else {
        // The check that watches SDL's way watches this one too. It knows nothing about
        // pieces and ticks, only whether the sound that was asked for fills the time.
        uint64_t framesBefore = 0;
        double askedAt = 0.0;
        if (!audio_.latestRequest(framesBefore, askedAt)) return;
        const double now =
            static_cast<double>(SDL_GetPerformanceCounter()) / static_cast<double>(SDL_GetPerformanceFrequency());
        if (!audioHealth_.update(framesBefore, askedAt, now)) return;
        logLine("audio: the direct way did not hold up: the system took %.0f%% of real time",
                audioHealth_.latestShare() * 100.0);
    }
    logDirectAudio(state);
    audio_.close();
    if (!openBufferedAudio(std::max(platform::audioBufferFrames(), audioBufferKept_))) {
        logLine("no audio device: %s", SDL_GetError());
        toast("no audio device found", 4.0f);
        return;
    }
    toast("the quick way to play sound did not hold up: using the steady one", 5.0f);
}

// Checks that the sound card gets its audio in time. When it does not, the
// sound breaks up, and the card gets a buffer twice as large: a hit answers
// a little later, but it sounds whole. settings.txt remembers the size, so
// the next start does not have to find out again.
void App::updateAudioHealth() {
    if (!audio_.isOpen() || !audioWatched_) return;
    if (audio_.direct()) {
        updateDirectAudio();
        return;
    }
    uint64_t framesBefore = 0;
    double askedAt = 0.0;
    if (!audio_.latestRequest(framesBefore, askedAt)) return;
    const double now =
        static_cast<double>(SDL_GetPerformanceCounter()) / static_cast<double>(SDL_GetPerformanceFrequency());
    if (!audioHealth_.update(framesBefore, askedAt, now)) return;

    const int frames = audio_.bufferFrames();
    const double share = audioHealth_.latestShare() * 100.0;
    if (frames >= kMaxAudioBuffer) {
        // Nothing left to try. Say it once: the log is short and this would fill it.
        if (!audioAtLargest_) {
            logLine("audio: breaking up with %d frames per buffer (%.0f%% of real time), and that is the largest",
                    frames, share);
        }
        audioAtLargest_ = true;
        return;
    }
    logLine("audio: breaking up with %d frames per buffer (%.0f%% of real time), trying %d", frames, share, frames * 2);
    if (!openBufferedAudio(frames * 2) && !openBufferedAudio(frames)) {
        logLine("no audio device: %s", SDL_GetError());
        toast("no audio device found", 4.0f);
        return;
    }
    if (audio_.bufferFrames() == frames) return;  // the card refused the larger buffer
    audioBufferKept_ = audio_.bufferFrames();
    saveSettingsFile();
    toast("the sound was breaking up: it now gets a larger buffer", 4.0f);
}

void App::saveSettingsFile() {
    if (options_.headless) return;
    Settings settings;
    settings.pet = ui.pet;
    settings.motion = ui.motionMode;
    settings.rumble = ui.rumble;
    settings.audioBuffer = audioBufferKept_;
    settings.audioBuffered = audioBuffered_;
    settings.quickPads = quickPadsOn_;
    settingsChanged_ = false;
    const bool ok = makeDirectories(dataDir_.substr(0, dataDir_.size() - 1)) && saveSettings(settings, settingsPath_);
    if (!ok) logLine("could not save %s", settingsPath_.c_str());
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------

void App::update(double dt) {
    ui.time += dt;
    if (input_.quitRequested()) running_ = false;
    updateAudioHealth();

    const bool samplesLoading = sounds_.loading();  // asked first, so the last file is in by the time it says no
    const int arrived = sounds_.poll(engine_);
    (void)arrived;
    if (!samplesLoading && !samplesAnnounced_) {
        samplesAnnounced_ = true;
        restoreCardSounds();
        logLine("%d of your samples loaded%s", sounds_.userSampleCount(),
                sounds_.outOfMemory() ? ", then the memory for samples was full" : "");
        if (sounds_.outOfMemory()) {
            toast("memory full: some samples were skipped", 4.0f);
        } else if (sounds_.userSampleCount() > 0) {
            toast(std::to_string(sounds_.userSampleCount()) + " of your samples are on banks c and d", 3.5f);
        }
    }

    ui.shift = input_.held(Button::ZL);
    ui.erasing = input_.held(Button::ZL | Button::ZR);
    // Zr arms record, except on sway: there it is the hand that hushes the reeds.
    ui.recordArmed = ui.recordLatch || (input_.held(Button::ZR) && !ui.shift && ui.module != Module::Sway);
    if (soundBrowserOpen()) ui.recordArmed = false;  // trying sounds must not write hits into the beat
    for (PadVisual& pad : ui.pads) pad.pressed = false;
    pollLibrary();
    updateMotion(dt);

    // Hits that sound already: the thread that feeds the sound found them before this frame did.
    for (int i = 0; i < quickPads_.answerCount(); ++i) noteQuickAnswer(quickPads_.answer(i));
    if (quickPads_.reading() && !quickAnnounced_) {
        quickAnnounced_ = true;
        logLine("pads: the thread that feeds the sound reads the buttons and the touch screen from now on");
    }
    if (quickPads_.stats().takenBack > quickTakenBack_) {
        // A few lines at most: if it happens at all, it may happen all day.
        if (quickTakenBack_ < 5) {
            logLine(
                "pads: the thread that feeds the sound stood still, the screen reads the buttons itself for a while");
        }
        quickTakenBack_ = quickPads_.stats().takenBack;
    }

    swayHasButtons_ = false;
    handleButtons(dt);
    handleTouches(dt);
    // A panel or another screen has the buttons now: sway lets go of what they held.
    if (swayHadButtons_ && !swayHasButtons_) swayPlayer_.rest(engine_.sway());
    swayHadButtons_ = swayHasButtons_;
    feelSway();

    const bool recording = ui.recordArmed && engine_.playing();
    updateTakeUndo(recording, dt);
    wasRecording_ = recording;
    engine_.setRecording(ui.recordArmed);

    const bool playing = engine_.playing();
    if (playing != playbackFlag_) {
        playbackFlag_ = playing;
        platform::setPlaybackActive(playing);
    }

    updateAnimations(dt);
    updateAutosave(dt);

    // Everything this frame's input asks for is done. What a hit means from here on, for the thread that
    // answers hits before the next frame sees them: it waits for this word after every press that could
    // change it. So this stays the last thing that update() does.
    quickPads_.caughtUp(running_ && padsTakeHits(), ui.bank, ui.recordLatch);
}

// True while a pad button or a finger on a pad means a hit on that pad and nothing else: the pads are
// showing, and no panel lies over them.
bool App::padsTakeHits() const {
    return ui.module == Module::Pads && !ui.petPickerOpen && !ui.helpOpen && !soundBrowserOpen() && !songsPanelOpen();
}

// A hit that was answered before this frame saw it (see app/quick_pads.h): its sound plays already, or
// its track is to be cleared. What is left to do is what the screen does about a hit.
void App::noteQuickAnswer(const QuickPads::Answer& answer) {
    if (answer.pad < 0 || answer.pad >= kNumPads) return;
    // The pad was found on the bank that showed when it was hit. If another one shows by now, or another
    // screen, the selection stays where the player has put it since.
    if (ui.module == Module::Pads && answer.pad / kPadsPerBank == ui.bank) selectPad(answer.pad);
    if (answer.erase) clearPadTrack(answer.pad);
}

void App::handleButtons(double dt) {
    // Holding plus and minus together leaves the app.
    if (input_.held(Button::Plus | Button::Minus)) {
        exitHold_ += dt;
        if (exitHold_ >= kExitHoldSeconds) running_ = false;
    } else {
        exitHold_ = 0.0;
    }

    if (ui.petPickerOpen) return;  // the picker reads the buttons itself

    if (ui.helpOpen) {
        if (input_.pressed(Button::A | Button::B | Button::Plus | Button::Minus)) ui.helpOpen = false;
        return;
    }
    if (soundBrowserOpen() || songsPanelOpen()) {
        // The beat may start and stop under the panel, to hear a sound in it. The other buttons are the panel's.
        if (input_.pressed(Button::Plus) && !ui.shift) togglePlay();
        return;
    }

    if (input_.pressed(Button::Plus)) {
        if (ui.shift) {
            saveProject(false);
            openSongsPanel();
        } else {
            togglePlay();
        }
    }
    if (input_.pressed(Button::Minus)) {
        if (ui.shift) {
            undo();
        } else {
            // Round the five screens: pads, sequencer, drift, sway, mixer.
            switch (ui.module) {
                case Module::Pads: setModule(Module::Sequencer); break;
                case Module::Sequencer: setModule(Module::Drift); break;
                case Module::Drift: setModule(Module::Sway); break;
                case Module::Sway: setModule(Module::Mixer); break;
                case Module::Mixer: setModule(Module::Pads); break;
            }
        }
    }
    // On sway l and r play: l reaches the second row of chords and r strums. Its reeds know no banks.
    const bool playsSway = ui.module == Module::Sway;
    if (input_.pressed(Button::L)) {
        if (ui.shift) {
            changePattern(-1);
        } else if (!playsSway) {
            setBank(ui.bank - 1);
        }
    }
    if (input_.pressed(Button::R)) {
        if (ui.shift) {
            changePattern(1);
        } else if (!playsSway) {
            setBank(ui.bank + 1);
        }
    }
    if (input_.pressed(Button::StickL)) {
        if (ui.shift) {
            toggleMetronome();
        } else {
            tapTempo();
        }
    }
    // ZR and a click of the right stick: pick another mascot. ZL and the click is swing.
    if (input_.pressed(Button::StickR) && input_.held(Button::ZR) && !ui.shift) openPetPicker();
    if (input_.pressed(Button::StickR) && ui.shift) {
        // Step through the useful swing amounts, then back to straight.
        const int percent = static_cast<int>(std::lround(engine_.swing() * 100.0f));
        const int next = percent >= 70 ? 50 : ((percent - 50) / 4 + 1) * 4 + 50;
        engine_.setSwing(static_cast<float>(next) / 100.0f);
        toast("swing " + std::to_string(next) + "%");
    }
    // The plain click opens the sound browser for the selected pad. Not where no pad is selected: on drift, on
    // sway (where the click tells the motion sensors where the middle is), and in the mixer while a group fader
    // is picked. Not with ZR held either: that is the record button, and the browser stays shut while it is down.
    const bool padSelected =
        ui.module != Module::Drift && ui.module != Module::Sway && !(ui.module == Module::Mixer && ui.mixerBus >= 0);
    if (input_.pressed(Button::StickR) && !ui.shift && !input_.held(Button::ZR) && padSelected) {
        openSoundBrowser(ui.selectedPad);
    }
}

void App::handleTouches(double dt) {
    for (Touch& touch : input_.touches()) {
        if (!touch.began) continue;
        touch.zone = Zone::None;
        if (touch.quickPad >= 0) {
            // This finger's landing was a hit on a pad, and it has been answered (see app/quick_pads.h).
            // It is that pad's finger now, or nobody's if the pads do not show any more: nothing else
            // may take it for a tap of its own.
            touch.zone = padsTakeHits() ? Zone::Pad : Zone::Blocked;
            touch.index = touch.quickPad;
            continue;
        }
        if (ui.petPickerOpen) {
            petPicker_->claim(*this, touch);
        } else if (ui.helpOpen) {
            helpOverlay_->claim(*this, touch);
        } else if (soundBrowserOpen()) {
            soundBrowser_->claim(*this, touch);
        } else if (songsPanelOpen()) {
            songsPanel_->claim(*this, touch);
        } else if (!topBar_->claim(*this, touch)) {
            if (ui.module == Module::Pads) {
                padsScreen_->claim(*this, touch);
            } else if (ui.module == Module::Sequencer) {
                sequencerScreen_->claim(*this, touch);
            } else if (ui.module == Module::Drift) {
                driftScreen_->claim(*this, touch);
            } else if (ui.module == Module::Sway) {
                swayScreen_->claim(*this, touch);
            } else {
                mixerScreen_->claim(*this, touch);
            }
        }
    }

    topBar_->update(*this, dt);
    if (ui.petPickerOpen) {
        petPicker_->update(*this, dt);
    } else if (ui.helpOpen) {
        helpOverlay_->update(*this, dt);
    } else if (soundBrowserOpen()) {
        soundBrowser_->update(*this, dt);
    } else if (songsPanelOpen()) {
        songsPanel_->update(*this, dt);
    } else if (ui.module == Module::Pads) {
        padsScreen_->update(*this, dt);
    } else if (ui.module == Module::Sequencer) {
        sequencerScreen_->update(*this, dt);
    } else if (ui.module == Module::Drift) {
        driftScreen_->update(*this, dt);
    } else if (ui.module == Module::Sway) {
        swayScreen_->update(*this, dt);
    } else {
        mixerScreen_->update(*this, dt);
    }
}

// ---------------------------------------------------------------------------
// Motion
// ---------------------------------------------------------------------------

// Follows the hands on every screen, so that sway knows where they are the
// moment it opens.
void App::updateMotion(double dt) {
    for (int sensor = 0; sensor < kNumMotionSensors; ++sensor) {
        motion_[sensor].update(input_.motion(sensor), dt);
        const bool present = motion_[sensor].present();
        // A few lines for the log, and no more: a controller with a weak battery comes and goes all day.
        if (present != sensorSeen_[sensor] && sensorNotes_ < 12) {
            ++sensorNotes_;
            const char* where = sensor == 0 ? "left joy-con" : "right joy-con, the controller or the console";
            if (present) {
                const Motion::Vector down = motion_[sensor].restDown();
                logLine("motion: the sensor in the %s is there, at rest down is (%.2f, %.2f, %.2f)", where,
                        static_cast<double>(down.x), static_cast<double>(down.y), static_cast<double>(down.z));
            } else {
                logLine("motion: the sensor in the %s is gone", where);
            }
        }
        sensorSeen_[sensor] = present;
    }
}

void App::readHands(HandMotion& left, HandMotion& right) const {
    left = HandMotion();
    right = HandMotion();
    if (motion_[0].present() && motion_[1].present()) {
        left = handMotion(motion_[0], ui.motionMode);
        right = handMotion(motion_[1], ui.motionMode);
    } else if (motion_[0].present() || motion_[1].present()) {
        // One sensor, whichever it is: it plays what the right hand plays.
        right = handMotion(motion_[motion_[1].present() ? 1 : 0], ui.motionMode, kSingleSensorReach);
    }
}

bool App::motionFound() const { return motion_[0].present() || motion_[1].present(); }

bool App::swayTakesButtons() {
    swayHasButtons_ = true;
    return !swayHadButtons_;
}

void App::centerMotion(bool announce) {
    for (Motion& motion : motion_) motion.center();
    if (!announce) return;
    if (ui.motionMode == MotionMode::Off) {
        toast("motion is off", 1.4f);
    } else {
        toast(motionFound() ? "motion: this is the middle now" : "no motion sensor found", 1.6f);
    }
}

void App::changeMotionMode(int direction) {
    const int next =
        ((static_cast<int>(ui.motionMode) + direction) % kNumMotionModes + kNumMotionModes) % kNumMotionModes;
    ui.motionMode = static_cast<MotionMode>(next);
    settingsChanged_ = true;  // written once the hands are still, see updateAutosave()
}

// A note plucked by hand is felt in the hand that plucked it, at its own
// pitch, and a chord as a soft knock in the other hand.
void App::feelSway() {
    const SwayPlayer::Plucked plucked = swayPlayer_.takePlucked();
    const bool chordPressed = swayPlayer_.takeChordPressed();
    if (!ui.rumble || options_.headless) return;
    const Sway& sway = engine_.sway();
    const sway::Chord chord = sway.chordNow();
    if (plucked.any) {
        const int note = sway::stringNote(chord, engine_.drift().key(), sway.octave(), plucked.string);
        platform::buzz(1, 0.25f + 0.5f * plucked.velocity, dsp::noteToHz(static_cast<float>(note)));
    }
    if (chordPressed && chord.count > 0) {
        platform::buzz(0, 0.4f, dsp::noteToHz(48.0f + static_cast<float>(chord.tones[0])));
    }
    // The motors sit next to the sensors: their buzz must not read as a shake of the hand.
    if (plucked.any || chordPressed) {
        for (Motion& motion : motion_) motion.hush(0.22f);
    }
}

void App::updateAnimations(double dt) {
    MascotState& mascot = ui.mascot;

    for (int pad = 0; pad < kNumPads; ++pad) {
        PadVisual& visual = ui.pads[static_cast<size_t>(pad)];
        const uint32_t triggers = engine_.padTriggerCount(pad);
        if (triggers != visual.seenTriggers) {
            visual.seenTriggers = triggers;
            visual.flash = 0.45f + 0.55f * engine_.padTriggerVelocity(pad);

            // The mascot feels the beat: every hit makes it nod, perk up its ears and wag.
            // Hats make it blink, snares make it shout.
            const SoundTag tag = sounds_.pad(pad).tag;
            mascot.squash = 1.0f;
            mascot.perk = 1.0f;
            mascot.wag = 0.5f;
            if (tag == SoundTag::Hat) mascot.blink = 0.09f;
            if (tag == SoundTag::Snare || tag == SoundTag::Voice) mascot.mouth = 1.0f;
            const int column = (pad % kPadsPerBank) % 4;
            mascot.lookX = (static_cast<float>(column) - 1.5f) / 1.5f;
            mascot.lookY = 0.7f;
        }
        visual.flash = approach(visual.flash, 0.0f, 9.0f, dt);
        visual.press = approach(visual.press, visual.pressed ? 1.0f : 0.0f, 40.0f, dt);
    }

    // It listens to the reeds as well: ears up, and a look at the one that rang.
    const Sway& sway = engine_.sway();
    for (int reed = 0; reed < sway::kNumStrings; ++reed) {
        const uint32_t triggers = sway.stringTriggerCount(reed);
        if (triggers == seenReeds_[reed]) continue;
        seenReeds_[reed] = triggers;
        mascot.perk = 1.0f;
        mascot.wag = 0.5f;
        mascot.squash = std::max(mascot.squash, 0.3f + 0.5f * sway.stringTriggerVelocity(reed));
        mascot.lookX = (static_cast<float>(reed) - 4.5f) / 4.5f;
        mascot.lookY = 0.7f;
    }

    mascot.squash = approach(mascot.squash, 0.0f, 10.0f, dt);
    mascot.perk = approach(mascot.perk, 0.0f, 7.0f, dt);
    mascot.wag = std::max(0.0f, mascot.wag - static_cast<float>(dt));
    mascot.mouth = approach(mascot.mouth, 0.0f, 8.0f, dt);
    mascot.lookX = approach(mascot.lookX, 0.0f, 1.2f, dt);
    mascot.lookY = approach(mascot.lookY, 0.0f, 1.2f, dt);
    mascot.blink = std::max(0.0f, mascot.blink - static_cast<float>(dt));
    mascot.nextBlink -= static_cast<float>(dt);
    if (mascot.nextBlink <= 0.0f) {
        mascot.blink = 0.12f;
        // An uneven rhythm looks more alive than a metronome.
        mascot.nextBlink = 2.5f + 2.0f * static_cast<float>(0.5 + 0.5 * std::sin(ui.time * 12.9898));
    }

    ui.toastTime = std::max(0.0f, ui.toastTime - static_cast<float>(dt));
}

// A cheap hash of everything that gets saved. Tells us when there is something new to write.
uint32_t App::projectFingerprint() const {
    uint32_t hash = 2166136261u;
    const auto add = [&hash](uint32_t value) {
        hash ^= value;
        hash *= 16777619u;
    };
    for (int pattern = 0; pattern < kNumPatterns; ++pattern) {
        for (int pad = 0; pad < kNumPads; ++pad) {
            for (int index = 0; index < kNumSteps; ++index) {
                const Step step = engine_.step(pattern, pad, index);
                add(static_cast<uint32_t>(step.velocity) |
                    (static_cast<uint32_t>(static_cast<uint8_t>(step.pitch)) << 8));
            }
        }
    }
    add(static_cast<uint32_t>(std::lround(engine_.tempo() * 10.0f)));
    add(static_cast<uint32_t>(std::lround(engine_.swing() * 100.0f)));
    add(static_cast<uint32_t>(shownPattern()));
    add(static_cast<uint32_t>(engine_.drift().droneSound() * 16 + engine_.drift().bellSound()));
    const Drift& drift = engine_.drift();
    const int driftSettings[] = {drift.on() ? 1 : 0, drift.key(),     drift.scale(),  drift.octave(),
                                 drift.level(),      drift.tone(),    drift.motion(), drift.fireflies(),
                                 drift.wander(),     drift.sparkle(), drift.haze()};
    for (int value : driftSettings) add(static_cast<uint32_t>(value + 16));
    const Sway& sway = engine_.sway();
    const int swaySettings[] = {sway.octave(), sway.shape(), sway.chordSound(), sway.chordLevel(), sway.noteSound(),
                                sway.tone(),   sway.echo(),  sway.arp(),        sway.pace()};
    for (int value : swaySettings) add(static_cast<uint32_t>(value + 16));
    for (int pad = 0; pad < kNumPads; ++pad) add(static_cast<uint32_t>(engine_.padLevel(pad)));
    for (int bus = 0; bus < kNumBuses; ++bus) add(static_cast<uint32_t>(engine_.busLevel(static_cast<Bus>(bus))));
    return hash;
}

// Saves quietly a few seconds after the last change, so a beat survives even
// when the app is closed from the home menu.
void App::updateAutosave(double dt) {
    sinceAutosaveCheck_ += dt;
    sinceEdit_ += dt;
    if (sinceAutosaveCheck_ < 1.0) return;
    sinceAutosaveCheck_ = 0.0;
    if (settingsChanged_ && input_.idleTime() > 1.0) saveSettingsFile();

    const uint32_t fingerprint = projectFingerprint();
    if (fingerprint != lastFingerprint_) {
        lastFingerprint_ = fingerprint;
        sinceEdit_ = 0.0;
        return;
    }
    if (fingerprint == savedFingerprint_ || options_.headless) return;
    const bool calm = input_.idleTime() > 2.0;
    if (calm && ((!engine_.playing() && sinceEdit_ > 3.0) || sinceEdit_ > 20.0)) saveProject(false);
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------

int App::shownPattern() const {
    const int queued = engine_.queuedPattern();
    return queued >= 0 ? queued : engine_.currentPattern();
}

void App::hitPad(int pad, float velocity) {
    if (pad < 0 || pad >= kNumPads) return;
    selectPad(pad);
    if (ui.erasing) {
        clearPadTrack(pad);
        return;
    }
    ++screenHits_;
    engine_.triggerPad(pad, velocity);
}

// Empties the track of a pad in the pattern that plays: what a hit does while ZL and ZR are held.
void App::clearPadTrack(int pad) {
    const int pattern = engine_.currentPattern();
    if (!engine_.trackHasSteps(pattern, pad)) return;
    rememberForUndo();
    engine_.clearTrack(pattern, pad);
    toast("cleared " + sounds_.pad(pad).name);
}

void App::selectPad(int pad) {
    if (pad < 0 || pad >= kNumPads) return;
    ui.selectedPad = pad;
    ui.bank = pad / kPadsPerBank;
}

void App::setBank(int bank) {
    bank = ((bank % kNumBanks) + kNumBanks) % kNumBanks;
    ui.bank = bank;
    ui.selectedPad = bank * kPadsPerBank + ui.selectedPad % kPadsPerBank;
    toast(std::string("bank ") + static_cast<char>('a' + bank) + ": " + sounds_.bankName(bank), 1.4f);
}

void App::setModule(Module module) {
    // Sway starts from the way the controllers are held when it opens.
    if (module == Module::Sway && ui.module != Module::Sway) centerMotion(false);
    ui.module = module;
}

void App::changeTempo(int delta) {
    const int bpm = static_cast<int>(std::lround(engine_.tempo())) + delta;
    engine_.setTempo(static_cast<float>(bpm));
}

void App::changeSwing(int deltaPercent) {
    const int percent = static_cast<int>(std::lround(engine_.swing() * 100.0f)) + deltaPercent;
    engine_.setSwing(static_cast<float>(percent) / 100.0f);
}

void App::changePattern(int delta) {
    const int pattern = ((shownPattern() + delta) % kNumPatterns + kNumPatterns) % kNumPatterns;
    engine_.requestPattern(pattern);
}

void App::togglePlay() { engine_.togglePlay(); }

void App::toggleRecordLatch() {
    ui.recordLatch = !ui.recordLatch;
    if (ui.recordLatch && !engine_.playing()) toast("record is armed: press play and hit the pads", 2.6f);
}

void App::toggleMetronome() {
    engine_.setMetronome(!engine_.metronome());
    toast(engine_.metronome() ? "metronome on" : "metronome off", 1.4f);
}

void App::toggleDrone() {
    Drift& drift = engine_.drift();
    drift.setOn(!drift.on());
    if (ui.module != Module::Drift) {
        toast(drift.on()
                  ? std::string("drone on: ") + drift::keyName(drift.key()) + " " + drift::scale(drift.scale()).name
                  : "drone off",
              1.6f);
    }
}

void App::openPetPicker() {
    if (soundBrowserOpen()) return;  // one panel at a time: a sound is being chosen
    ui.petPickerOpen = true;
    ui.petPickerAge = 0.0f;
    ui.helpOpen = false;
    ui.petCursor = ui.pet == Pet::Cat ? 1 : (ui.pet == Pet::Boombox ? 2 : 0);
}

void App::choosePet(Pet pet) {
    ui.petPickerOpen = false;
    if (pet == Pet::Unset) return;
    ui.pet = pet;
    ui.mascot.squash = 1.0f;  // a little hello
    ui.mascot.mouth = 1.0f;
    ui.mascot.perk = 1.0f;
    ui.mascot.wag = 1.2f;
    toast(pet == Pet::Dog ? "woof!" : (pet == Pet::Cat ? "meow!" : "bzzt!"), 1.6f);
    saveSettingsFile();
}

void App::tapTempo() {
    const double now = ui.time;
    if (!taps_.empty() && now - taps_.back() > 2.0) taps_.clear();  // a pause starts a new count
    taps_.push_back(now);
    if (taps_.size() > 5) taps_.erase(taps_.begin());
    if (taps_.size() < 2) {
        toast("tap again to set the tempo", 1.4f);
        return;
    }
    const double average = (taps_.back() - taps_.front()) / static_cast<double>(taps_.size() - 1);
    if (average > 0.0) {
        engine_.setTempo(static_cast<float>(std::lround(60.0 / average)));
        toast(std::to_string(static_cast<int>(std::lround(engine_.tempo()))) + " bpm", 1.2f);
    }
}

void App::saveProject(bool announce) {
    // Written like a song without pad sounds (those are in pad-sounds.txt), so the name of the song is kept.
    const bool ok = makeDirectories(dataDir_.substr(0, dataDir_.size() - 1)) &&
                    writeTextFile(projectPath_, serializeSong(engine_, PadSources{}, currentSong_));
    if (ok) savedFingerprint_ = lastFingerprint_ = projectFingerprint();
    if (!ok) logLine("could not save %s", projectPath_.c_str());
    if (announce) toast(ok ? "saved" : "could not save to the sd card", ok ? 1.4f : 3.5f);
}

void App::capturePattern(Snapshot& snapshot) const {
    snapshot.valid = true;
    snapshot.pattern = engine_.currentPattern();
    for (int pad = 0; pad < kNumPads; ++pad) {
        for (int index = 0; index < kNumSteps; ++index) {
            snapshot.steps[static_cast<size_t>(pad * kNumSteps + index)] = engine_.step(snapshot.pattern, pad, index);
        }
    }
}

bool App::patternChangedSince(const Snapshot& snapshot) const {
    for (int pad = 0; pad < kNumPads; ++pad) {
        for (int index = 0; index < kNumSteps; ++index) {
            const Step& kept = snapshot.steps[static_cast<size_t>(pad * kNumSteps + index)];
            const Step now = engine_.step(snapshot.pattern, pad, index);
            if (now.velocity != kept.velocity || now.pitch != kept.pitch) return true;
        }
    }
    return false;
}

void App::rememberForUndo() { capturePattern(undo_); }

// A recording take can be taken back with undo. The picture of the pattern is
// made when the take starts, but it only becomes the undo step once the take
// has changed the pattern. Arming record without playing a note, as ZR does
// on the way to the mascot picker, leaves alone what undo held before.
void App::updateTakeUndo(bool recording, double dt) {
    if (recording && !wasRecording_) capturePattern(takeStart_);
    if (!takeStart_.valid) return;

    if (patternChangedSince(takeStart_)) {
        undo_ = takeStart_;
        takeStart_.valid = false;
        return;
    }
    // A hit reaches the pattern a moment after it was played, on the audio
    // thread: keep looking for a little while after the take has stopped.
    sinceTake_ = recording ? 0.0 : sinceTake_ + dt;
    if (sinceTake_ > kTakeGraceSeconds) takeStart_.valid = false;
}

void App::undo() {
    if (!undo_.valid) {
        toast("nothing to undo", 1.4f);
        return;
    }
    // Swap, so a second undo brings the change back.
    for (int pad = 0; pad < kNumPads; ++pad) {
        for (int index = 0; index < kNumSteps; ++index) {
            Step& kept = undo_.steps[static_cast<size_t>(pad * kNumSteps + index)];
            const Step current = engine_.step(undo_.pattern, pad, index);
            engine_.setStep(undo_.pattern, pad, index, kept);
            kept = current;
        }
    }
    toast("undo: pattern " + std::to_string(undo_.pattern + 1), 1.4f);
}

void App::toast(const std::string& message, float seconds) {
    ui.toastText = message;
    ui.toastTime = seconds;
}

// ---------------------------------------------------------------------------
// Sounds chosen in the browser
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Songs
// ---------------------------------------------------------------------------

void App::openSongsPanel() {
    if (!songsPanel_ || songsPanelOpen() || soundBrowserOpen() || ui.petPickerOpen) return;
    ui.helpOpen = false;
    songsPanel_->open(*this);
}

bool App::songsPanelOpen() const { return songsPanel_ && songsPanel_->isOpen(); }

std::vector<std::string> App::songNames() const { return listSongs(songsDir_); }

bool App::saveSong(const std::string& rawName) {
    const std::string name = tidySongName(rawName);
    if (name.empty()) {
        toast("a song needs a name with letters or numbers");
        return false;
    }
    SongInfo info = currentSong_;
    info.name = name;
    const bool ok = makeDirectories(songsDir_.substr(0, songsDir_.size() - 1)) &&
                    writeTextFile(songPath(songsDir_, name), serializeSong(engine_, sounds_.sources(), info));
    if (!ok) {
        logLine("could not save %s", songPath(songsDir_, name).c_str());
        toast("could not save to the sd card", 3.5f);
        return false;
    }
    currentSong_ = info;
    saveProject(false);
    writeSampleBrief();
    toast("saved as " + name);
    return true;
}

bool App::loadSong(const std::string& name) {
    std::string text;
    const std::string path = songPath(songsDir_, name);
    recoverTextFile(path);
    if (!readTextFile(path, text) || text.rfind("switch-it-up project", 0) != 0) {
        toast("could not read that song", 3.5f);
        return false;
    }
    rememberForPutBack();
    PadSources sources;
    SongInfo info;
    std::string error;
    if (!parseSong(engine_, text, sources, info, &error)) {
        logLine("could not read %s: %s", path.c_str(), error.c_str());
        toast("could not read that song", 3.5f);
        return false;
    }
    if (info.name.empty()) info.name = name;
    currentSong_ = info;
    applyPadSources(sources);
    undo_.valid = false;  // undo belongs to the beat that was open before
    saveProject(false);
    toast("opened " + name);
    return true;
}

bool App::exportMidi() {
    MidiPads pads;
    for (int pad = 0; pad < kNumPads; ++pad) {
        const PadInfo& info = sounds_.pad(pad);
        pads[static_cast<size_t>(pad)] = midiPadFor(info.name, info.tag);
    }
    const std::string name = currentSong_.name.empty() ? std::string("beat") : currentSong_.name;
    const std::string path = songsDir_ + name + ".mid";
    const bool ok =
        makeDirectories(songsDir_.substr(0, songsDir_.size() - 1)) && siu::exportMidi(engine_, pads, name, path);
    if (!ok) logLine("could not write %s", path.c_str());
    toast(ok ? "midi saved as songs/" + name + ".mid" : "could not save to the sd card", ok ? 3.0f : 3.5f);
    return ok;
}

void App::startFromPlan(const StarterPlan& plan, const std::string& prompt) {
    rememberForPutBack();
    engine_.resetMix();  // a pad pulled down in the mixer would hide a part
    applyStarterPlan(engine_, plan);

    // The starter's pads play their built-in sound, or the library sound the plan chose.
    PadSources sources = sounds_.sources();
    for (const int pad : starterPads()) sources[static_cast<size_t>(pad)] = PadSource{};
    for (const StarterSound& sound : plan.sounds) {
        const bool known = std::any_of(library_.sounds().begin(), library_.sounds().end(),
                                       [&sound](const LibrarySound& entry) { return entry.path == sound.path; });
        if (!known) continue;  // only sounds the library really has
        PadSource& source = sources[static_cast<size_t>(sound.pad)];
        source.kind = PadSourceKind::Library;
        source.path = sound.path;
    }
    applyPadSources(sources);

    currentSong_ = SongInfo{};
    currentSong_.name = tidySongName(plan.name);
    currentSong_.prompt = prompt;
    usePartSamples(false);  // your own samples named after parts win over the library
    undo_.valid = false;
    saveProject(false);
    writeSampleBrief();
    logLine("song starter: %s, %d hits, %d library sounds, %d splice ideas", currentSong_.name.c_str(),
            static_cast<int>(plan.hits.size()), static_cast<int>(plan.sounds.size()),
            static_cast<int>(plan.splice.size()));
}

int App::usePartSamples(bool announce) {
    // The song's own folder first, then the samples folder itself for samples every song may use.
    std::vector<std::string> files;
    if (!currentSong_.name.empty()) {
        for (const std::string& path : listWavFiles(songSamplesDir())) {
            const std::string name = currentSong_.name + "/" + path.substr(path.find_last_of('/') + 1);
            if (isSafeCardName(name)) files.push_back(name);
        }
    }
    for (const std::string& path : listWavFiles(library_.samplesDir())) {
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (isSafeCardName(name)) files.push_back(name);
    }
    PadSources sources = sounds_.sources();
    int placed = 0;
    for (const PartSample& match : matchPartSamples(files)) {
        PadSource source;
        source.kind = PadSourceKind::Card;
        source.path = match.file;
        PadSource& current = sources[static_cast<size_t>(match.pad)];
        if (current == source) continue;  // already there, and its notes already moved
        current = source;
        ++placed;
        if (match.transpose == 0) continue;
        // The steps were written for the kit's note on this pad: move them to a sample rooted on C.
        for (int pattern = 0; pattern < kNumPatterns; ++pattern) {
            for (int index = 0; index < kNumSteps; ++index) {
                Step step = engine_.step(pattern, match.pad, index);
                if (!step.on()) continue;
                int pitch = step.pitch + match.transpose;
                while (pitch > kMaxStepPitch) pitch -= 12;
                while (pitch < -kMaxStepPitch) pitch += 12;
                step.pitch = static_cast<int8_t>(pitch);
                engine_.setStep(pattern, match.pad, index, step);
            }
        }
    }
    if (placed > 0) {
        applyPadSources(sources);
        logLine("%d samples named after parts went on their pads", placed);
    }
    if (announce) {
        if (placed > 0) {
            toast(placed == 1 ? "1 of your samples is on its pad"
                              : std::to_string(placed) + " of your samples are on their pads");
        } else if (files.empty() || matchPartSamples(files).empty()) {
            toast("no kick.wav, bass.wav and so on in samples/" + songFolderName() + " yet", 3.5f);
        } else {
            toast("your samples are already on their pads");
        }
    }
    return placed;
}

std::string App::sampleBriefPath() const { return songsDir_ + songFolderName() + ".brief.md"; }

std::string App::songFolderName() const { return currentSong_.name.empty() ? std::string("beat") : currentSong_.name; }

std::string App::songSamplesDir() const { return library_.samplesDir() + songFolderName() + "/"; }

std::string App::samplePromptText() const { return samplePrompt(engine_, currentSong_.name, currentSong_.prompt); }

bool App::writeSampleBrief() {
    if (options_.headless && currentSong_.name.empty()) return true;
    // The song's samples folder is made right away, so it is there to copy into.
    std::string shown = songSamplesDir();
    if (shown.rfind("sdmc:", 0) == 0) shown.erase(0, 5);  // as the player sees the card on a computer
    makeDirectories(songSamplesDir().substr(0, songSamplesDir().size() - 1));
    const bool ok =
        makeDirectories(songsDir_.substr(0, songsDir_.size() - 1)) &&
        writeTextFile(sampleBriefPath(), sampleBrief(engine_, currentSong_.name, currentSong_.prompt, shown));
    if (!ok) logLine("could not write %s", sampleBriefPath().c_str());
    return ok;
}

void App::rememberForPutBack() { putBack_ = serializeSong(engine_, sounds_.sources(), currentSong_); }

void App::putBack() {
    if (putBack_.empty()) return;
    PadSources sources;
    SongInfo info;
    if (parseSong(engine_, putBack_, sources, info)) {
        currentSong_ = info;
        applyPadSources(sources);
        undo_.valid = false;
        saveProject(false);
        toast("put back the beat from before");
    }
    putBack_.clear();
}

// Puts the sounds of a song on the pads. Pads without a choice get their
// built-in kit sound back; on banks c and d they keep what they play.
void App::applyPadSources(const PadSources& wanted) {
    sounds_.sources() = wanted;
    for (int pad = 0; pad < kNumPads; ++pad) {
        PadSource source = wanted[static_cast<size_t>(pad)];
        if (source.kind == PadSourceKind::Default) {
            if (pad / kPadsPerBank >= SoundBank::kFirstUserBank) continue;
            source.kind = PadSourceKind::Kit;
            source.kit = pad / kPadsPerBank;
            source.sound = pad % kPadsPerBank;
        }
        if (!sounds_.applySource(engine_, pad, source)) {
            restoreTickets_.push_back(library_.request(pad, source, false));  // arrives in pollLibrary()
        }
    }
    savePadSounds();
}

bool App::soundBrowserOpen() const { return soundBrowser_ && soundBrowser_->isOpen(); }

void App::openSoundBrowser(int pad) {
    if (!soundBrowser_ || soundBrowser_->isOpen() || songsPanelOpen() || ui.helpOpen || ui.petPickerOpen || ui.erasing)
        return;
    if (pad < 0 || pad >= kNumPads) return;
    selectPad(pad);
    soundBrowser_->open(*this, pad);
}

bool App::savePadSounds() {
    if (options_.headless) return true;  // the tour leaves nothing behind
    const bool ok = makeDirectories(dataDir_.substr(0, dataDir_.size() - 1)) &&
                    writeTextFile(padSoundsPath_, serializePadSources(sounds_.sources()));
    if (!ok) logLine("could not save %s", padSoundsPath_.c_str());
    return ok;
}

// Reads pad-sounds.txt and puts the chosen sounds back on their pads. Kit
// sounds go on at once, library sounds as soon as the worker has read (or
// downloaded) them, sounds from the samples folder once that has been read.
void App::restorePadSounds() {
    recoverTextFile(padSoundsPath_);
    std::string text;
    if (!readTextFile(padSoundsPath_, text)) return;  // nothing was ever chosen
    PadSources sources;
    if (!parsePadSources(text, sources)) {
        // Keep the file, so the next choice does not write over something that could be repaired.
        const std::string kept = padSoundsPath_ + ".broken";
        std::remove(kept.c_str());
        std::rename(padSoundsPath_.c_str(), kept.c_str());
        logLine("pad-sounds.txt could not be read, kept as %s", kept.c_str());
        return;
    }
    sounds_.sources() = sources;
    int count = 0;
    for (int pad = 0; pad < kNumPads; ++pad) {
        const PadSource& source = sources[static_cast<size_t>(pad)];
        if (source.kind == PadSourceKind::Default) continue;
        ++count;
        if (source.kind == PadSourceKind::Kit) {
            sounds_.applySource(engine_, pad, source);
        } else if (source.kind == PadSourceKind::Library) {
            restoreTickets_.push_back(library_.request(pad, source, false));
        }
    }
    if (count > 0) logLine("%d pads play a sound chosen in the browser", count);
}

void App::restoreCardSounds() {
    for (int pad = 0; pad < kNumPads; ++pad) {
        const PadSource& source = sounds_.sources()[static_cast<size_t>(pad)];
        if (source.kind != PadSourceKind::Card) continue;
        // Most of these files are in memory already, for banks c and d.
        if (!sounds_.applySource(engine_, pad, source)) {
            restoreTickets_.push_back(library_.request(pad, source, false));
        }
    }
}

// Takes what the library worker finished: sounds the browser asked for, and
// saved pad sounds that arrive after the start.
void App::pollLibrary() {
    for (SoundLibrary::Result& result : library_.poll()) {
        std::string error = result.error;
        bool ok = false;
        if (result.sample) {
            const std::string key = SoundBank::sourceKey(result.source);
            if (sounds_.sampleFor(key)) {
                ok = true;  // loaded twice: the first copy stays
            } else if (!sounds_.roomFor(result.sample->data.size() * sizeof(float))) {
                error = "the memory for sounds is full. restart the app to try more";
            } else {
                sounds_.keepSample(key, std::move(result.sample));
                ok = true;
            }
        }

        const auto restoring = std::find(restoreTickets_.begin(), restoreTickets_.end(), result.ticket);
        if (restoring == restoreTickets_.end()) {
            soundBrowser_->loaded(*this, result.ticket, ok, error);
            continue;
        }
        restoreTickets_.erase(restoring);
        const bool stillWanted = sounds_.sources()[static_cast<size_t>(result.pad)] == result.source;
        if (!ok) {
            ++restoreFailures_;
        } else if (!stillWanted) {
            // The player chose something else for this pad in the meantime.
        } else if (soundBrowser_->isOpen() && soundBrowser_->pad() == result.pad) {
            soundBrowser_->padRestored(*this, result.source);
        } else {
            sounds_.applySource(engine_, result.pad, result.source);
        }
        if (restoreTickets_.empty() && restoreFailures_ > 0) {
            toast(restoreFailures_ == 1 ? "1 pad sound could not be loaded"
                                        : std::to_string(restoreFailures_) + " pad sounds could not be loaded",
                  4.0f);
            restoreFailures_ = 0;
        }
    }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void App::draw() {
    // The frame takes the colour of the module, the body sits inside it.
    canvas_.clear(accent());
    canvas_.roundRect({theme::kFrame, theme::kFrame, theme::kScreenWidth - 2.0f * theme::kFrame,
                       theme::kScreenHeight - 2.0f * theme::kFrame},
                      theme::kFrameRadius, theme::kPaper);

    topBar_->draw(*this);
    if (ui.module == Module::Pads) {
        padsScreen_->draw(*this);
    } else if (ui.module == Module::Sequencer) {
        sequencerScreen_->draw(*this);
    } else if (ui.module == Module::Drift) {
        driftScreen_->draw(*this);
    } else if (ui.module == Module::Sway) {
        swayScreen_->draw(*this);
    } else {
        mixerScreen_->draw(*this);
    }
    if (!songsPanelOpen()) drawToast();
    if (soundBrowserOpen()) soundBrowser_->draw(*this);
    if (songsPanelOpen()) {
        songsPanel_->draw(*this);
        drawToast();  // the panel says what it did in a toast
    }
    if (ui.helpOpen) helpOverlay_->draw(*this);
    if (ui.petPickerOpen) petPicker_->draw(*this);
}

void App::drawToast() {
    if (ui.toastTime <= 0.0f || ui.toastText.empty()) return;
    const float alpha = std::min(1.0f, ui.toastTime / 0.25f);
    // Over the songs panel the toast is smaller and sits in the gap of its bottom row of buttons.
    const bool panel = songsPanelOpen();
    const int size = panel ? theme::kTextSmall : theme::kTextBody;
    const std::string text = panel ? canvas_.fitText(Font::Label, size, ui.toastText, 440.0f) : ui.toastText;
    const float width = canvas_.textWidth(Font::Label, size, text) + 56.0f;
    const float centerX = panel ? 750.0f : theme::kScreenWidth * 0.5f;
    const Rect pill = {centerX - width * 0.5f, panel ? 619.0f : 624.0f, width, 52.0f};
    canvas_.roundRect(pill, 26.0f, theme::kInk.withAlpha(static_cast<uint8_t>(alpha * 235.0f)));
    canvas_.text(Font::Label, size, text, pill.centerX(), pill.centerY(),
                 theme::kPaper.withAlpha(static_cast<uint8_t>(alpha * 255.0f)), AlignX::Center, AlignY::Middle);
}

// ---------------------------------------------------------------------------
// Scripted tour: drives the app with made-up input and saves a picture of
// every screen. Used to check the UI without a console and for the README.
// ---------------------------------------------------------------------------

void App::runTour() {
    const double dt = 1.0 / 60.0;
    const auto advance = [this, dt](int frames, const RawInput& raw) {
        for (int i = 0; i < frames; ++i) {
            input_.update(raw, dt);
            frame(dt);
        }
    };
    const auto shot = [this](const char* name) {
        const std::string path = options_.screenshotDir + "/" + name + ".bmp";
        if (!canvas_.saveScreenshot(path)) logLine("could not save %s", path.c_str());
    };
    const auto press = [&advance](uint32_t buttons, uint32_t alsoHeld = 0) {
        RawInput raw;
        raw.buttons = alsoHeld;
        advance(1, raw);
        raw.buttons = buttons | alsoHeld;
        advance(2, raw);
        raw.buttons = alsoHeld;
        advance(1, raw);
    };
    const auto touchAt = [](float x, float y) {
        RawInput raw;
        raw.touchCount = 1;
        raw.touches[0].id = 1;
        raw.touches[0].x = x;
        raw.touches[0].y = y;
        return raw;
    };

    // Made-up hands: what a motion sensor reports while its controller is leaned and raised, in radians.
    const auto tilt = [](RawInput& raw, int sensor, float lean, float raise) {
        MotionInput& motion = raw.motion[sensor];
        motion.present = true;
        motion.count = 3;
        for (int i = 0; i < motion.count; ++i) {
            motion.samples[i].accel[0] = std::sin(lean) * std::cos(raise);
            motion.samples[i].accel[1] = -std::sin(raise);
            motion.samples[i].accel[2] = -std::cos(lean) * std::cos(raise);
        }
    };

    makeDirectories(options_.screenshotDir);
    const RawInput idle;

    advance(20, idle);
    shot("01-pads");

    press(Button::Plus);  // play
    advance(41, idle);
    const Rect snare = PadsScreen::padRect(4);
    advance(4, touchAt(snare.centerX(), snare.centerY()));
    shot("02-pads-playing");
    advance(30, idle);

    RawInput shift;
    shift.buttons = Button::ZL;
    advance(6, shift);
    shot("03-pads-shift");
    advance(2, idle);

    press(Button::Minus);  // to the sequencer
    advance(47, idle);
    shot("04-sequencer-playing");

    press(Button::Plus);  // stop
    press(Button::Right);
    press(Button::Right);
    press(Button::Down);
    advance(30, idle);
    shot("05-sequencer");

    press(Button::R, Button::ZL);  // next pattern
    advance(30, idle);
    shot("06-sequencer-pattern-2");
    press(Button::L, Button::ZL);

    press(Button::R);  // bank b
    advance(120, idle);
    shot("07-sequencer-bank-b");

    setModule(Module::Pads);  // back to the pads, however many screens there are
    advance(10, idle);
    press(Button::StickL, Button::ZL);  // metronome on: shows a toast
    advance(20, idle);
    shot("08-pads-bank-b");
    press(Button::StickL, Button::ZL);

    press(Button::R);  // bank c: nothing loaded
    advance(150, idle);
    shot("09-pads-empty-bank");
    press(Button::L);
    press(Button::L);

    ui.helpOpen = true;
    advance(160, idle);
    shot("10-help");
    ui.helpOpen = false;

    ui.recordLatch = true;
    press(Button::Plus);
    advance(100, idle);
    const Rect kick = PadsScreen::padRect(0);
    advance(3, touchAt(kick.centerX() + 60.0f, kick.centerY()));
    shot("11-pads-recording");
    press(Button::Plus);  // stop
    ui.recordLatch = false;

    // The sound browser, opened by a finger that rests on a pad. A corner of the
    // library stands in for the one online, with three of its kicks already on the card.
    const auto onCard = [this](const char* path, size_t bytes, const Sample& from) {
        const std::string target = library_.libraryPath(path);
        makeDirectories(target.substr(0, target.find_last_of('/')));
        std::vector<float> audio = from.data;
        audio.resize((bytes - 44) / 2, 0.0f);  // exactly the size the list promises
        saveWav16(target, audio.data(), static_cast<int>(audio.size()) / from.channels, from.channels, from.rate);
    };
    onCard("sounds/kicks/808.wav", 53782, sounds_.kit(0).sounds[0].sample);
    onCard("sounds/kicks/ada.wav", 9816, sounds_.kit(1).sounds[0].sample);
    onCard("sounds/kicks/boom.wav", 329188, sounds_.kit(0).sounds[3].sample);
    library_.useIndex(kTourLibrary, IndexState::Fresh);
    advance(60, idle);

    const Rect kickPad = PadsScreen::padRect(0);
    advance(30, touchAt(kickPad.centerX(), kickPad.centerY()));  // a finger rests on the kick
    shot("11a-pads-hold");
    advance(10, touchAt(kickPad.centerX(), kickPad.centerY()));  // long enough: the browser opens
    advance(4, idle);
    const Rect firstRow = SoundBrowser::rowRect(0);
    advance(2, touchAt(firstRow.centerX(), firstRow.centerY()));  // try the 808
    advance(1, idle);
    while (library_.busy()) SDL_Delay(1);  // the worker reads the file in its own time
    advance(2, idle);
    press(Button::Down);
    press(Button::Down);
    shot("11b-sound-browser");

    press(Button::X);  // keep it
    advance(20, idle);
    shot("11c-pads-new-sound");

    // The ambient machine: a drone in a minor, fireflies, and a finger on the pond.
    setModule(Module::Drift);
    engine_.drift().setKey(9);
    engine_.drift().setScale(1);
    engine_.drift().setFireflies(5);
    press(Button::A);  // drone on
    advance(600, idle);
    shot("12-drift");

    const Rect pond = DriftScreen::pondRect();
    advance(1, touchAt(pond.x + 300.0f, pond.y + 200.0f));
    for (int i = 0; i < 16; ++i) advance(1, touchAt(pond.x + 300.0f + 4.0f * i, pond.y + 200.0f + 12.0f * i));
    press(Button::Down);
    press(Button::Down);
    press(Button::Down);
    press(Button::X);  // the next drone sound
    advance(4, touchAt(pond.x + 364.0f, pond.y + 392.0f));
    shot("13-drift-playing");

    ui.helpOpen = true;
    advance(30, idle);
    shot("14-drift-help");
    ui.helpOpen = false;

    // The instrument, in the key of the drone. First the way it opens.
    press(Button::Minus);  // drift -> sway
    advance(40, idle);
    shot("14a-sway");

    // A Joy-Con in each hand. The left thumb holds a chord and that hand is raised
    // a little, the right hand leans along the reeds with r held: a strum.
    RawInput hands;
    tilt(hands, 0, 0.0f, 0.0f);
    tilt(hands, 1, 0.0f, 0.0f);
    advance(30, hands);  // long enough for the sensors to find their rest position
    hands.buttons = Button::Left;
    tilt(hands, 0, 0.15f, 0.25f);
    tilt(hands, 1, -0.5f, 0.1f);
    advance(50, hands);
    hands.buttons = Button::Left | Button::R;
    for (int i = 0; i <= 24; ++i) {
        tilt(hands, 1, -0.5f + 0.04f * static_cast<float>(i), 0.1f + 0.012f * static_cast<float>(i));
        advance(2, hands);
    }
    shot("14b-sway-playing");
    hands.buttons = 0;
    advance(10, hands);

    // The chord holds itself, and the arp plucks it in time with the beat while a control is picked with zl.
    press(Button::A, Button::ZL);  // hold on
    press(Button::Up);             // this chord stays
    // Down to the arp, and on with it.
    for (int i = 0; i < 5; ++i) press(Button::Down, Button::ZL);
    press(Button::X, Button::ZL);
    press(Button::Plus);  // play
    tilt(hands, 0, -0.2f, 0.1f);
    tilt(hands, 1, 0.3f, 0.3f);
    advance(96, hands);
    shot("14c-sway-arp");

    ui.helpOpen = true;
    advance(30, idle);
    shot("14d-sway-help");
    ui.helpOpen = false;
    press(Button::Plus);  // stop: the chord and its arp play on

    // The mixer: the beat plays under the drone and the chord, a finger pulls the hats down.
    press(Button::Minus);  // sway -> mixer
    engine_.setPadLevel(4, 9);
    engine_.setPadLevel(12, 6);
    engine_.setBusLevel(Bus::Drift, 5);
    press(Button::Plus);  // play
    advance(100, idle);
    const Rect hats = MixerScreen::faderRect(1);
    advance(1, touchAt(hats.centerX(), hats.y + hats.h * 0.2f));
    for (int i = 0; i < 12; ++i) advance(1, touchAt(hats.centerX(), hats.y + hats.h * (0.2f + 0.02f * i)));
    advance(20, idle);
    shot("15-mixer");

    ui.helpOpen = true;
    advance(30, idle);
    shot("16-mixer-help");

    // The mascots: the question of the first start, then the cat and the boombox at work.
    // This part starts from a quiet pads screen, whatever the tour did before.
    ui.helpOpen = false;
    if (engine_.playing()) press(Button::Plus);
    engine_.drift().setOn(false);
    swayPlayer_.setHold(engine_.sway(), false);
    engine_.sway().releaseChord();
    engine_.sway().setArp(0);
    ui.recordLatch = false;
    setModule(Module::Pads);
    ui.pet = Pet::Unset;
    openPetPicker();
    advance(50, idle);
    shot("17-mascot-picker");
    press(Button::Right);
    press(Button::A);  // cat person
    press(Button::Plus);
    advance(64, idle);
    advance(4, touchAt(snare.centerX(), snare.centerY()));
    shot("18-mascot-cat");
    press(Button::Plus);

    press(Button::StickR, Button::ZR);  // the way back to the question
    press(Button::Right);
    press(Button::A);  // neither: the boombox
    ui.recordLatch = true;
    press(Button::Plus);
    advance(76, idle);
    advance(3, touchAt(kick.centerX(), kick.centerY()));
    shot("19-mascot-boombox-recording");
    press(Button::Plus);
    ui.recordLatch = false;

    // Songs: the panel as everyone sees it, then with a Claude key and an answer of the song starter.
    saveSong("sunday loop");
    saveSong("boombox demo");
    press(Button::Plus, Button::ZL);
    press(Button::X);  // export midi
    advance(20, idle);
    shot("20-songs");
    press(Button::B);
    keys_.claudeKey = "tour";  // shows the song starter. The tour never sends anything
    const auto hit = [](int velocity, int pitch = 0) {
        Step step;
        step.velocity = static_cast<uint8_t>(velocity);
        step.pitch = static_cast<int8_t>(pitch);
        return step;
    };
    StarterPlan plan;
    plan.name = "night bus home";
    plan.summary = "a rolling two-step beat with a warm reese bass and soft minor sevenths on top.";
    plan.tempo = 172.0f;
    plan.swing = 0.54f;
    plan.key = 5;
    plan.scale = 2;
    const int kickSteps[] = {0, 10}, snareSteps[] = {4, 12}, bassSteps[] = {0, 3, 10, 14};
    for (const int step : kickSteps) plan.hits.push_back({0, 0, step, hit(120)});
    for (const int step : snareSteps) plan.hits.push_back({0, 4, step, hit(115)});
    for (int step = 0; step < kNumSteps; step += 2) plan.hits.push_back({0, 1, step, hit(step % 4 ? 60 : 90)});
    for (const int step : bassSteps) plan.hits.push_back({0, 12, step, hit(100, 5)});
    plan.splice.push_back({"bass", "reese bass f", ""});
    plan.splice.push_back({"drums", "liquid break 172", ""});
    openSongsPanel();
    songsPanel_->showWriting("a jazzy drum and bass track for the night bus home", ui.time - 7.0);
    advance(30, idle);
    shot("20b-song-starter-writing");
    ui.pet = Pet::Cat;
    advance(43, idle);
    shot("20c-song-starter-writing-cat");
    ui.pet = Pet::Boombox;
    press(Button::B);
    startFromPlan(plan, "a jazzy drum and bass track for the night bus home");
    openSongsPanel();
    songsPanel_->showPlan(*this, plan, "a jazzy drum and bass track for the night bus home");
    advance(20, idle);
    shot("21-song-starter");
    press(Button::L);  // the sample prompt
    advance(10, idle);
    shot("21b-sample-prompt");
    press(Button::B);
    press(Button::R);  // use my samples: kick.wav and the like, when the tour's samples folder has them
    advance(10, idle);
    press(Button::B);
    running_ = false;
}

}  // namespace siu
