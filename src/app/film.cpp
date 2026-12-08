// A film of sway being played. Like the tour, it drives the app with made-up
// input. Unlike the tour, it keeps every picture and the sound that goes with
// it, so that tools/film.py can make a video of the two.
//
// The hands are made up as well: two controllers that are leaned, raised and
// shaken, reported the way the motion sensors of a console report them. What
// the app makes of the buttons and the sensors is the real thing.
//
// What is written, into the folder given with --film:
//
//   film.frames   for every picture a line of text, kFilmHeader bytes long
//                 with its line break, then the picture: three bytes for every
//                 pixel (red, green, blue), row by row from the top. The first
//                 line of the file says how large the pictures are.
//   film.wav      the sound: kSampleRate / kFilmRate frames for every picture
//
// film.frames may be a pipe: the app then waits for whoever reads it. Like the
// tour, the film counts on the demo beat: start it with an empty data folder
// (--data), the way tools/film.py does.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "core/wav.h"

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

void App::runFilm() {
    const double dt = 1.0 / kFilmRate;
    const std::string framesPath = options_.filmDir + "/film.frames";
    const std::string soundPath = options_.filmDir + "/film.wav";

    int width = 0, height = 0;
    if (SDL_GetRendererOutputSize(renderer_, &width, &height) != 0 || width <= 0 || height <= 0) {
        logLine("film: no picture to take: %s", SDL_GetError());
        return;
    }
    std::FILE* out = std::fopen(framesPath.c_str(), "wb");
    if (!out) {
        logLine("film: cannot write %s", framesPath.c_str());
        return;
    }
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);
    std::vector<float> tape;
    bool ok = true;

    // One line of text, filled up with spaces to the length every reader counts on.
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
    std::string caption;
    int now = 0;           // the picture that comes next
    bool rolling = false;  // pictures and sound are kept

    // One picture of the film: the hands and the buttons as they are right now.
    const auto picture = [&]() {
        RawInput raw;
        raw.buttons = buttons;
        left.read(raw.motion[0], static_cast<float>(dt));
        right.read(raw.motion[1], static_cast<float>(dt));
        input_.update(raw, dt);
        frame(dt);
        if (rolling) {
            char text[kFilmHeader];
            std::snprintf(
                text, sizeof text, "picture %d buttons %u left %.4f %.4f %.3f right %.4f %.4f %.3f caption %s", now,
                static_cast<unsigned>(buttons), static_cast<double>(left.lean), static_cast<double>(left.raise),
                static_cast<double>(left.shake), static_cast<double>(right.lean), static_cast<double>(right.raise),
                static_cast<double>(right.shake), caption.c_str());
            writeLine(text);
            ok = ok && SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_RGB24, pixels.data(), width * 3) == 0;
            ok = ok && std::fwrite(pixels.data(), 1, pixels.size(), out) == pixels.size();
            ++now;
        }
        // Buttons that were only tapped come up again.
        for (size_t i = 0; i < taps.size();) {
            if (taps[i].until <= now) {
                buttons &= ~taps[i].buttons;
                taps.erase(taps.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    };
    // Lets the film run up to a picture.
    const auto until = [&](int target) {
        while (now < target && ok) picture();
    };
    const auto down = [&](uint32_t which) { buttons |= which; };
    const auto up = [&](uint32_t which) { buttons &= ~which; };
    // A short press: down now, and up again by itself.
    const auto tap = [&](uint32_t which, int pictures = 4) {
        buttons |= which;
        taps.push_back({which, now + pictures});
    };
    // The thumb rolls from one chord to the next on the d-pad.
    const auto chord = [&](uint32_t direction) {
        up(Button::Down | Button::Left | Button::Up | Button::Right);
        down(direction);
    };

    // ---- Before the film rolls ----
    // The demo beat is in c minor. The film plays in a minor, where no chord has a sharp in
    // its name, so the bass, the three notes and the stab of the beat come down to a as well.
    engine_.setTempo(kFilmTempo);
    engine_.drift().setKey(9);
    engine_.drift().setScale(1);
    engine_.sway().setOctave(-1);
    constexpr int kTuned[5] = {12, 28, 29, 30, 31};
    for (int pattern = 0; pattern < kNumPatterns; ++pattern) {
        for (const int pad : kTuned) {
            for (int index = 0; index < kNumSteps; ++index) {
                Step step = engine_.step(pattern, pad, index);
                if (!step.on()) continue;
                step.pitch = static_cast<int8_t>(step.pitch - 3);
                engine_.setStep(pattern, pad, index, step);
            }
        }
    }
    // The film is about the instrument: it stands in front of the beat.
    engine_.setBusLevel(Bus::Drums, 6);
    engine_.setBusLevel(Bus::Sway, kMaxMixLevel);
    setModule(Module::Sway);
    // The cursor walks down to the arp, where it is needed later, and the sensors get the
    // time to find their rest position.
    const auto wait = [&](int pictures) {
        for (int i = 0; i < pictures; ++i) picture();
    };
    wait(4);
    down(Button::ZL);
    for (int i = 0; i < 5; ++i) {
        wait(3);
        down(Button::Down);
        wait(3);
        up(Button::Down);
    }
    wait(3);
    up(Button::ZL);
    wait(40);
    centerMotion(false);
    tape_ = &tape;
    rolling = true;
    {
        char text[kFilmHeader];
        std::snprintf(text, sizeof text, "switch-it-up film 1 width %d height %d rate %d sound %d", width, height,
                      kFilmRate, kSampleRate);
        writeLine(text);
    }

    // ---- Two hands, no beat yet ----
    // This part keeps to the grid of the beat as well: its bar `bar` begins with the picture
    // kOpening + bar * kBar.
    const auto in = [&](int bar, int pictures) { until(kOpening + bar * kBar + pictures); };

    // A chord on the d-pad.
    caption = "sway: an instrument for two hands";
    in(0, -kBeat);
    chord(Button::Down);
    in(0, kBeat);
    caption = "the d-pad holds a chord";

    // The four reeds under the hand.
    in(1, 0);
    caption = "b y x a pluck the four reeds under your hand";
    const uint32_t fromBelow[4] = {Button::B, Button::Y, Button::X, Button::A};
    for (int i = 0; i < 4; ++i) {
        in(1, kBeat * i);
        tap(fromBelow[i], kPress);
    }

    // The next chord, and the right hand leans along the reeds.
    in(2, 0);
    chord(Button::Left);
    caption = "lean the right joy-con to move along the reeds";
    right.moveTo(0.42f, 0.0f, 30);
    const uint32_t upAndDown[6] = {Button::B, Button::Y, Button::X, Button::A, Button::X, Button::Y};
    for (int i = 0; i < 6; ++i) {
        in(2, kBeat + 2 * kStep * i);
        tap(upAndDown[i], kPress);
    }

    // A strum: r is a finger on the reeds, and the hand sweeps over them.
    in(3, -14);
    right.moveTo(-0.74f, 0.0f, 24);
    in(3, 0);
    chord(Button::Up);
    caption = "hold r and lean to strum";
    in(3, 16);
    down(Button::R);
    right.moveTo(0.74f, 0.05f, 36, true);
    in(3, 56);
    up(Button::R);
    in(3, 2 * kBeat);
    down(Button::R);
    right.moveTo(-0.74f, 0.0f, 44, true);
    in(3, 2 * kBeat + 48);
    up(Button::R);

    // Raised, the hand plays brighter and harder.
    in(4, 0);
    chord(Button::Right);
    caption = "raise it for brighter notes, lower it for softer ones";
    right.moveTo(0.0f, 0.45f, 30);
    const uint32_t bright[4] = {Button::B, Button::X, Button::A, Button::X};
    for (int i = 0; i < 4; ++i) {
        in(4, kBeat + 2 * kStep * i);
        tap(bright[i], kPress);
    }
    in(4, 3 * kBeat - 6);
    right.moveTo(0.0f, -0.4f, 22);
    in(4, 3 * kBeat + 2 * kStep);
    tap(Button::A, kPress);
    in(4, 4 * kBeat - 2);
    tap(Button::X, kPress);

    // The left hand has the chord: leaning lifts it, raising swells it.
    in(5, 0);
    chord(Button::Down);
    caption = "the left joy-con lifts the chord and swells it";
    right.moveTo(0.0f, 0.0f, 24);
    in(5, 10);
    left.moveTo(0.6f, 0.0f, 44);
    in(5, 2 * kBeat - 8);
    left.moveTo(0.6f, 0.45f, 36);

    // A shake makes it all shimmer.
    in(6, 0);
    chord(Button::Left);
    caption = "shake for a shimmer";
    right.shakeFor(54);
    tap(Button::B, kPress);
    in(6, kBeat);
    tap(Button::A, kPress);
    in(6, 2 * kBeat);
    tap(Button::X, kPress);
    left.moveTo(0.0f, 0.0f, 50);

    // ---- Getting ready for the beat ----
    // The chord holds itself, and both hands are free.
    in(7, 0);
    up(Button::Down | Button::Left | Button::Up | Button::Right);
    in(7, 8);
    caption = "zl + a: the chord holds itself";
    down(Button::ZL);
    in(7, 14);
    tap(Button::A, 6);
    in(7, 24);
    up(Button::ZL);
    in(7, kBeat);
    tap(Button::Down, kPress);
    const uint32_t handsFree[3] = {Button::B, Button::X, Button::A};
    for (int i = 0; i < 3; ++i) {
        in(7, 2 * kBeat + 2 * kStep * i);
        tap(handsFree[i], kPress);
    }
    in(8, 0);
    caption = "+ starts the beat";

    // ---- With the beat ----
    // Bar `bar` of the beat begins with the picture `start + bar * kBar`. A press lands on a
    // step when it is made one picture earlier: the engine hears of it with the next picture.
    const int start = kOpening + 8 * kBar + 2 * kBeat;
    const auto on = [&](int bar, int step) { until(start + bar * kBar + step * kStep - 1); };

    on(0, 0);
    tap(Button::Plus, kPress);
    // By hand over the beat: the reeds are tuned to the chord, so every note fits.
    const int tuneSteps[5] = {3, 6, 8, 11, 14};
    const uint32_t tune[5] = {Button::X, Button::A, Button::Y, Button::X, Button::A};
    for (int i = 0; i < 5; ++i) {
        on(0, tuneSteps[i]);
        tap(tune[i], kPress);
        if (i == 0) caption = "the reeds follow the chord: every note fits";
    }
    right.moveTo(-0.74f, 0.1f, 18);

    // The next chord comes with a strum.
    on(1, 0);
    tap(Button::Left, kPress);
    down(Button::R);
    right.moveTo(0.74f, 0.2f, 27, true);
    until(start + kBar + 30);
    up(Button::R);
    right.moveTo(0.0f, 0.1f, 22);
    const int answerSteps[3] = {8, 10, 12};
    const uint32_t answer[3] = {Button::A, Button::X, Button::Y};
    for (int i = 0; i < 3; ++i) {
        on(1, answerSteps[i]);
        tap(answer[i], kPress);
    }

    // The arp takes over: it plucks the four reeds under the hand in time with the beat.
    until(start + 2 * kBar - kBeat);
    caption = "zl + x: the arp joins in";
    until(start + 2 * kBar - 34);
    right.moveTo(-0.3f, 0.0f, 20);
    until(start + 2 * kBar - 18);
    down(Button::ZL);
    until(start + 2 * kBar - 12);
    tap(Button::X);
    until(start + 2 * kBar - 5);
    up(Button::ZL);
    on(2, 0);
    tap(Button::Up, kPress);
    until(start + 2 * kBar + kBeat);
    right.moveTo(0.36f, 0.1f, 2 * kBar - 2 * kBeat);
    until(start + 2 * kBar + 2 * kBeat);
    caption = "lean, and the arp climbs the reeds";
    on(3, 0);
    tap(Button::Right, kPress);

    // Twice as fast, and the busier pattern of the beat. The right hand rises: brighter.
    until(start + 4 * kBar - kBeat);
    caption = "the arp twice as fast, the beat on its next pattern";
    until(start + 4 * kBar - 30);
    down(Button::ZL);
    until(start + 4 * kBar - 26);
    tap(Button::Right);
    until(start + 4 * kBar - 19);
    tap(Button::X);
    until(start + 4 * kBar - 12);
    tap(Button::R);
    until(start + 4 * kBar - 5);
    up(Button::ZL);
    on(4, 0);
    tap(Button::Down, kPress);
    right.moveTo(0.0f, 0.4f, kBar);
    until(start + 4 * kBar + 2 * kBeat);
    left.moveTo(0.0f, 0.5f, kBar);
    on(5, 0);
    tap(Button::Left, kPress);
    caption = "raise the left hand: the chord swells";
    right.moveTo(0.3f, 0.45f, kBar);

    // The left hand leans: the chord climbs.
    on(6, 0);
    tap(Button::Up, kPress);
    caption = "lean it: the chord climbs";
    left.moveTo(0.62f, 0.5f, kBar + kBeat);
    right.moveTo(0.5f, 0.3f, kBar);
    on(7, 0);
    tap(Button::Right, kPress);
    right.moveTo(0.1f, 0.5f, 2 * kBeat);
    until(start + 7 * kBar + 2 * kBeat);
    caption = "shake!";
    right.shakeFor(2 * kBeat - 6);

    // ---- The beat stops ----
    // The arp keeps time by itself, the hands come down.
    on(8, 0);
    tap(Button::Plus, kPress);
    tap(Button::Down, kPress);
    caption = "the beat stops, the arp keeps time";
    left.moveTo(0.0f, 0.2f, kBar);
    right.moveTo(-0.2f, 0.0f, kBar);

    // Arp off, one last strum over all the reeds, and the chord is let go.
    until(start + 9 * kBar - 16);
    down(Button::ZL);
    until(start + 9 * kBar - 12);
    tap(Button::Left);
    until(start + 9 * kBar - 5);
    tap(Button::Y);
    until(start + 9 * kBar + 2);
    up(Button::ZL);
    caption = "";
    right.moveTo(-0.74f, 0.1f, 20);
    until(start + 9 * kBar + 26);
    down(Button::R);
    right.moveTo(0.74f, 0.4f, 54, true);
    until(start + 9 * kBar + 84);
    up(Button::R);
    left.moveTo(0.0f, 0.0f, 60);
    until(start + 9 * kBar + 3 * kBeat + 6);
    right.moveTo(0.0f, 0.0f, 50);
    down(Button::ZL);
    until(start + 9 * kBar + 3 * kBeat + 12);
    tap(Button::A);
    until(start + 9 * kBar + 3 * kBeat + 20);
    up(Button::ZL);
    until(start + 11 * kBar);

    tape_ = nullptr;
    ok = std::fclose(out) == 0 && ok;
    const int soundFrames = static_cast<int>(tape.size() / 2);
    ok = saveWav16(soundPath, tape.data(), soundFrames, 2, kSampleRate) && ok;
    logLine("film: %d pictures and %d frames of sound in %s%s", now, soundFrames, options_.filmDir.c_str(),
            ok ? "" : ", but not all of it could be written");
    running_ = false;
}

}  // namespace siu
