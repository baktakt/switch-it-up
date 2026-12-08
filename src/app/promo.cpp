// The promo film: a tour of the whole app to one beat, by a script. Writes
// film.frames and film.wav like the sway film (see film.cpp); the header line of
// every picture also says what the promo shows: "stage" pictures carry the three
// mascots, large, on paper, for the title and the end.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "core/wav.h"
#include "app/mascot.h"
#include "app/songs_panel.h"
#include "app/theme.h"
#include "app/widgets.h"

namespace siu {
namespace {

constexpr int kFilmRate = 60;     // pictures a second
constexpr int kFilmHeader = 512;  // bytes of text in front of every picture
constexpr int kFilmReadings = 3;  // of a motion sensor for every picture, about what a console delivers
constexpr float kTwoPi = 6.28318530717958647692f;

// The film keeps time with a beat of 100 to the minute: a 16th note is nine pictures long.
constexpr float kFilmTempo = 100.0f;
constexpr int kStep = 9;
constexpr int kBeat = 4 * kStep;
constexpr int kBar = 4 * kBeat;
constexpr int kOpening = 90;  // pictures for the title, before the first bar
constexpr int kPress = 8;     // pictures a button stays down where it should be seen going down

// A hand with a controller in it. It reports what the sensor of the
// controller would: which way is down, and how fast the hand turns.
struct FilmHand {
    float lean = 0.0f, raise = 0.0f;  // radians: where the hand is now
    float shake = 0.0f;               // 0..1: how hard it is shaken right now

    // Moves to a new position within `pictures`. An even move keeps one speed, the usual one starts and stops gently.
    void moveTo(float toLean, float toRaise, int pictures, bool even = false) {
        fromLean_ = lean;
        fromRaise_ = raise;
        toLean_ = toLean;
        toRaise_ = toRaise;
        moveLength_ = std::max(1, pictures * kFilmReadings);
        moveDone_ = 0;
        even_ = even;
    }

    void shakeFor(int pictures) { shakeLeft_ = pictures * kFilmReadings; }

    // The readings of one picture.
    void read(MotionInput& out, float seconds) {
        const float step = seconds / static_cast<float>(kFilmReadings);
        out.present = true;
        out.count = kFilmReadings;
        for (int i = 0; i < kFilmReadings; ++i) {
            if (moveDone_ < moveLength_) {
                ++moveDone_;
                float along = static_cast<float>(moveDone_) / static_cast<float>(moveLength_);
                if (!even_) along = along * along * (3.0f - 2.0f * along);
                lean = fromLean_ + (toLean_ - fromLean_) * along;
                raise = fromRaise_ + (toRaise_ - fromRaise_) * along;
            }
            const float now[3] = {std::sin(lean) * std::cos(raise), -std::sin(raise),
                                  -std::cos(lean) * std::cos(raise)};
            // Seen from the sensor "down" moves by down x turn, so the turn is its change x down.
            const float change[3] = {(now[0] - before_[0]) / step, (now[1] - before_[1]) / step,
                                     (now[2] - before_[2]) / step};
            const float turn[3] = {change[1] * now[2] - change[2] * now[1], change[2] * now[0] - change[0] * now[2],
                                   change[0] * now[1] - change[1] * now[0]};
            time_ += step;
            // A shaken hand is pulled about much harder than the earth pulls.
            if (shakeLeft_ > 0) {
                --shakeLeft_;
                shake += (1.0f - shake) * 0.25f;
            } else {
                shake *= std::exp(-step / 0.12f);
            }
            const float pull = 1.0f + 2.4f * shake * std::sin(static_cast<float>(std::fmod(time_ * 9.0, 1.0)) * kTwoPi);
            MotionSample& sample = out.samples[i];
            for (int axis = 0; axis < 3; ++axis) {
                sample.accel[axis] = now[axis] * pull;
                sample.gyro[axis] = turn[axis] / kTwoPi;
                before_[axis] = now[axis];
            }
        }
    }

private:
    float fromLean_ = 0.0f, fromRaise_ = 0.0f, toLean_ = 0.0f, toRaise_ = 0.0f;
    int moveLength_ = 0, moveDone_ = 0;
    bool even_ = false;
    int shakeLeft_ = 0;
    float before_[3] = {0.0f, 0.0f, -1.0f};
    double time_ = 0.0;
};

}  // namespace

void App::runPromo() {
    const double dt = 1.0 / kFilmRate;
    const std::string framesPath = options_.promoDir + "/film.frames";
    const std::string soundPath = options_.promoDir + "/film.wav";

    int width = 0, height = 0;
    if (SDL_GetRendererOutputSize(renderer_, &width, &height) != 0 || width <= 0 || height <= 0) return;
    std::FILE* out = std::fopen(framesPath.c_str(), "wb");
    if (!out) return;
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);
    std::vector<float> tape;
    bool ok = true;
    const auto writeLine = [&out, &ok](const std::string& text) {
        std::string line = text.substr(0, kFilmHeader - 1);
        line.resize(kFilmHeader - 1, ' ');
        line += '\n';
        ok = ok && std::fwrite(line.data(), 1, line.size(), out) == line.size();
    };

    FilmHand left, right;
    uint32_t buttons = 0;
    struct Tap {
        uint32_t buttons;
        int until;
    };
    std::vector<Tap> taps;
    bool touching = false;
    float touchX = 0.0f, touchY = 0.0f;
    int touchUntil = -1;
    int touchId = 1;
    bool stage = false;
    std::string scene = "intro";
    int now = 0;
    bool rolling = false;

    // The stage: the three mascots, large, dancing to the same beat.
    afterDraw_ = [&]() {
        if (!stage) return;
        canvas_.clear(theme::kPaper);
        MascotPose pose;
        pose.playing = engine_.playing();
        pose.beat = pose.playing ? std::fmod(engine_.barPosition(), 4.0f) / 4.0f : 0.0f;
        pose.time = ui.time;
        const Pet pets[3] = {Pet::Dog, Pet::Cat, Pet::Boombox};
        for (int i = 0; i < 3; ++i) {
            drawMascot(canvas_, pets[i], ui.mascot, pose, theme::kTomato, 213.0f + 427.0f * static_cast<float>(i),
                       360.0f, 15.0f);
        }
    };

    const auto picture = [&]() {
        RawInput raw;
        raw.buttons = buttons;
        if (touching) {
            raw.touchCount = 1;
            raw.touches[0].id = touchId;
            raw.touches[0].x = touchX;
            raw.touches[0].y = touchY;
        }
        left.read(raw.motion[0], static_cast<float>(dt));
        right.read(raw.motion[1], static_cast<float>(dt));
        input_.update(raw, dt);
        frame(dt);
        if (rolling) {
            char text[kFilmHeader];
            std::snprintf(text, sizeof text,
                          "picture %d buttons %u left %.4f %.4f %.3f right %.4f %.4f %.3f touch %d %.1f %.1f stage %d "
                          "bar %.4f playing %d scene %s",
                          now, static_cast<unsigned>(buttons), static_cast<double>(left.lean),
                          static_cast<double>(left.raise), static_cast<double>(left.shake),
                          static_cast<double>(right.lean), static_cast<double>(right.raise),
                          static_cast<double>(right.shake), touching ? 1 : 0, static_cast<double>(touchX),
                          static_cast<double>(touchY), stage ? 1 : 0, static_cast<double>(engine_.barPosition()),
                          engine_.playing() ? 1 : 0, scene.c_str());
            writeLine(text);
            ok = ok && SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_RGB24, pixels.data(), width * 3) == 0;
            ok = ok && std::fwrite(pixels.data(), 1, pixels.size(), out) == pixels.size();
            ++now;
        }
        for (size_t i = 0; i < taps.size();) {
            if (taps[i].until <= now) {
                buttons &= ~taps[i].buttons;
                taps.erase(taps.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
        if (touching && touchUntil >= 0 && now >= touchUntil) {
            touching = false;
            ++touchId;
        }
    };
    const auto until = [&](int target) {
        while (now < target && ok) picture();
    };
    const auto down = [&](uint32_t which) { buttons |= which; };
    const auto up = [&](uint32_t which) { buttons &= ~which; };
    const auto tap = [&](uint32_t which, int pictures = 4) {
        buttons |= which;
        taps.push_back({which, now + pictures});
    };
    const auto chord = [&](uint32_t direction) {
        up(Button::Down | Button::Left | Button::Up | Button::Right);
        down(direction);
    };
    // A finger on the screen for a few pictures.
    const auto poke = [&](float x, float y, int pictures = 6) {
        touching = true;
        touchX = x;
        touchY = y;
        touchUntil = now + pictures;
    };
    const auto wait = [&](int pictures) {
        for (int i = 0; i < pictures; ++i) picture();
    };

    // ---- Before the film rolls ----
    // The demo beat at 100 to the minute, drift and sway in a minor.
    engine_.setTempo(kFilmTempo);
    engine_.drift().setKey(9);
    engine_.drift().setScale(1);
    engine_.drift().setFireflies(5);
    engine_.sway().setOctave(-1);
    // The demo beat is in c minor: its bass and tones come down to a minor, where no chord has a sharp.
    constexpr int kTuned[5] = {12, 28, 29, 30, 31};
    for (int pattern = 0; pattern < kNumPatterns; ++pattern) {
        for (const int tuned : kTuned) {
            for (int index = 0; index < kNumSteps; ++index) {
                Step step = engine_.step(pattern, tuned, index);
                if (!step.on()) continue;
                step.pitch = static_cast<int8_t>(step.pitch - 3);
                engine_.setStep(pattern, tuned, index, step);
            }
        }
    }
    engine_.setBusLevel(Bus::Sway, kMaxMixLevel);
    ui.pet = Pet::Dog;
    saveSong("sunday loop");
    saveSong("walk with morris");
    keys_.claudeKey = "promo";  // shows the song starter. The promo never sends anything
    setModule(Module::Sway);
    wait(4);
    down(Button::ZL);
    for (int i = 0; i < 5; ++i) {  // the cursor walks down to the arp
        wait(3);
        down(Button::Down);
        wait(3);
        up(Button::Down);
    }
    wait(3);
    up(Button::ZL);
    wait(40);
    centerMotion(false);
    right.moveTo(-0.74f, 0.0f, 20);
    wait(24);
    tape_ = &tape;
    rolling = true;
    stage = true;
    {
        char text[kFilmHeader];
        std::snprintf(text, sizeof text, "switch-it-up film 1 width %d height %d rate %d sound %d", width, height,
                      kFilmRate, kSampleRate);
        writeLine(text);
    }

    // Bar n begins with picture n * kBar. A press lands on a step when made one picture earlier.
    const auto at = [&](int bar, int pictures) { until(bar * kBar + pictures); };
    const auto on = [&](int bar, int step) { until(bar * kBar + step * kStep - 1); };

    // ---- Bar 0: the title, and a strum over the reeds ----
    at(0, 6);
    chord(Button::Down);
    at(0, 14);
    down(Button::R);
    right.moveTo(0.74f, 0.1f, 64, true);
    at(0, 82);
    up(Button::R);
    right.moveTo(0.1f, 0.2f, 30);
    on(0, 11);
    tap(Button::X, kPress);
    on(0, 13);
    tap(Button::A, kPress);
    on(1, 0);
    up(Button::Down | Button::Left | Button::Up | Button::Right);
    tap(Button::Plus, kPress);  // the beat comes in

    // ---- Bar 1: the mascots dance ----
    scene = "mascots";

    // ---- Bars 2-3: pads, played by hand ----
    at(2, -3);
    stage = false;
    scene = "pads";
    setModule(Module::Pads);
    const auto pad = [&](int index, float dx = 0.0f, float dy = 0.0f) {
        const Rect r = PadsScreen::padRect(index);
        poke(r.centerX() + dx, r.centerY() + dy, 7);
    };
    const int hatSteps[4] = {2, 6, 10, 14};
    for (int i = 0; i < 4; ++i) {
        on(2, hatSteps[i]);
        pad(6, 10.0f * i, 8.0f);  // open hat on the offbeats
    }
    on(3, 2);
    pad(5);
    on(3, 6);
    pad(5, -20.0f);
    on(3, 8);
    pad(11);  // a tom fill
    on(3, 10);
    pad(10);
    on(3, 12);
    pad(2);
    on(3, 14);
    pad(2, 30.0f);

    // ---- Bars 4-5: the sequencer, a finger paints the rim ----
    at(4, -3);
    scene = "sequencer";
    ui.pet = Pet::Cat;
    setModule(Module::Sequencer);
    const int rimSteps[4] = {3, 7, 11, 14};
    for (int i = 0; i < 4; ++i) {
        at(4, 10 + kBeat * i);
        const Rect cell = SequencerScreen::cellRect(7, rimSteps[i]);
        poke(cell.centerX(), cell.centerY(), 6);
    }
    // The beat moves on to its busier pattern at the next bar line.
    at(5, 3 * kBeat);
    down(Button::ZL);
    at(5, 3 * kBeat + 4);
    tap(Button::R, 4);
    at(5, 3 * kBeat + 12);
    up(Button::ZL);

    // ---- Bars 6-7: drift, the pond ----
    at(6, -3);
    scene = "drift";
    ui.pet = Pet::Dog;
    setModule(Module::Drift);
    ui.driftCursor = 0;
    at(6, 2);
    tap(Button::A, 4);  // the drone comes on
    const Rect pond = DriftScreen::pondRect();
    const float pondTouches[5][3] = {{1.2f, 0.3f, 0.35f}, {1.8f, 0.55f, 0.6f}, {2.6f, 0.45f, 0.3f},
                                     {3.2f, 0.7f, 0.5f}, {3.6f, 0.35f, 0.7f}};
    for (const auto& t : pondTouches) {
        until(6 * kBar + static_cast<int>(t[0] * kBeat));
        poke(pond.x + pond.w * t[1], pond.y + pond.h * t[2], 10);
    }
    on(7, 4);
    poke(pond.x + pond.w * 0.25f, pond.y + pond.h * 0.4f, 10);
    on(7, 10);
    poke(pond.x + pond.w * 0.6f, pond.y + pond.h * 0.6f, 10);

    // ---- Bars 8-10: sway, the arp over the beat ----
    at(8, -12);
    scene = "sway";
    ui.pet = Pet::Cat;
    setModule(Module::Sway);
    right.moveTo(-0.3f, 0.0f, 8);
    down(Button::ZL);
    at(8, -9);
    tap(Button::A, 3);  // the chord holds itself
    at(8, -5);
    tap(Button::X, 3);  // and the arp plucks it
    at(8, -2);
    up(Button::ZL);
    on(8, 0);
    tap(Button::Down, kPress);
    right.moveTo(0.4f, 0.15f, kBar);
    on(9, 0);
    tap(Button::Left, kPress);
    left.moveTo(0.0f, 0.5f, kBar);
    right.moveTo(-0.2f, 0.4f, kBar);
    on(10, 0);
    tap(Button::Up, kPress);
    left.moveTo(0.6f, 0.5f, kBar);
    right.moveTo(0.4f, 0.45f, kBeat * 2);
    at(10, 2 * kBeat);
    right.shakeFor(2 * kBeat - 6);

    // ---- Bar 11: the mixer ----
    at(11, -3);
    scene = "mixer";
    ui.pet = Pet::Boombox;
    setModule(Module::Mixer);
    on(11, 0);
    tap(Button::Right, kPress);  // the chord moves on under the mix
    left.moveTo(0.0f, 0.0f, kBar);
    right.moveTo(0.0f, 0.1f, kBar);
    {
        const Rect fader = MixerScreen::faderRect(kPadsPerBank + static_cast<int>(Bus::Drift));
        const int steps = 40;
        at(11, kBeat);
        for (int i = 0; i <= steps; ++i) {
            touching = true;
            touchUntil = -1;
            touchX = fader.centerX();
            touchY = fader.y + fader.h * (0.25f + 0.6f * static_cast<float>(i) / steps);
            wait(1);
        }
        poke(touchX, touchY, 2);
    }

    // ---- Bar 12: the song starter, miso writes ----
    at(12, -3);
    scene = "starter";
    ui.pet = Pet::Cat;
    openSongsPanel();
    songsPanel_->showWriting("a sunny lo-fi beat for a walk with morris", ui.time - 4.0);

    // ---- Bars 13-16: the end, the mascots again ----
    at(13, -3);
    tap(Button::B, 4);
    at(13, 0);
    scene = "outro";
    stage = true;
    setModule(Module::Sway);
    on(15, 0);
    tap(Button::Plus, kPress);  // the beat stops
    swayPlayer_.setHold(engine_.sway(), false);
    engine_.sway().releaseChord();
    engine_.sway().setArp(0);
    engine_.drift().setOn(false);
    right.moveTo(-0.74f, 0.1f, 10);
    at(15, 4);
    chord(Button::Down);
    at(15, 12);
    down(Button::R);
    right.moveTo(0.74f, 0.4f, 70, true);
    at(15, 84);
    up(Button::R);
    on(15, 12);
    tap(Button::A, kPress);
    at(16, 2 * kBeat);
    up(Button::Down);
    at(17, 0);

    afterDraw_ = nullptr;
    tape_ = nullptr;
    ok = std::fclose(out) == 0 && ok;
    const int soundFrames = static_cast<int>(tape.size() / 2);
    ok = saveWav16(soundPath, tape.data(), soundFrames, 2, kSampleRate) && ok;
    logLine("promo: %d pictures and %d frames of sound%s", now, soundFrames, ok ? "" : ", not all written");
    running_ = false;
}

}  // namespace siu
