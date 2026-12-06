#include <algorithm>
#include <cmath>
#include <string>

#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

// The pond on the left, the controls on the right.
constexpr Rect kPond = {kMargin, 120.0f, 560.0f, 566.0f};
constexpr float kPondRadius = 28.0f;
constexpr float kPondInset = 26.0f;  // rungs stay this far from the top and bottom edge
constexpr float kPanelLeft = 614.0f;
constexpr float kPanelWidth = kScreenWidth - kMargin - kPanelLeft;
constexpr Rect kPower = {kPanelLeft, 120.0f, kPanelWidth, 86.0f};
constexpr float kGridTop = 218.0f;
constexpr float kGap = 12.0f;
constexpr float kControlWidth = (kPanelWidth - kGap) / 2.0f;
constexpr float kControlHeight = 83.0f;

constexpr float kRepeatDelay = 0.4f;
constexpr float kRepeatInterval = 0.12f;
constexpr float kNoteVelocity = 0.8f;

// The controls, in the order the cursor walks through them. 0 is the power chip.
enum Control : int {
    Power = 0,
    Key,
    ScaleControl,
    Octave,
    Level,
    Tone,
    Motion,
    Fireflies,
    Wander,
    Sparkle,
    Haze,
    kControlCount
};

const char* const kCaptions[kControlCount] = {"drone",  "key",       "scale",  "octave",  "drone level", "tone",
                                              "motion", "fireflies", "wander", "sparkle", "haze"};

// The buttons that play the first eight notes with zl held, like pads 1-8.
constexpr uint32_t kNoteButtons[8] = {Button::Down, Button::Left, Button::Up, Button::Right,
                                      Button::B,    Button::Y,    Button::X,  Button::A};

int valueOf(const Drift& drift, int control) {
    switch (control) {
        case Power: return drift.on() ? 1 : 0;
        case Key: return drift.key();
        case ScaleControl: return drift.scale();
        case Octave: return drift.octave();
        case Level: return drift.level();
        case Tone: return drift.tone();
        case Motion: return drift.motion();
        case Fireflies: return drift.fireflies();
        case Wander: return drift.wander();
        case Sparkle: return drift.sparkle();
        case Haze: return drift.haze();
        default: return 0;
    }
}

// Key and scale go round in a circle, everything else stops at its ends.
void change(App& app, int control, int direction) {
    Drift& drift = app.engine().drift();
    const int value = valueOf(drift, control) + direction;
    switch (control) {
        case Power: app.toggleDrone(); break;
        case Key: drift.setKey(value); break;
        case ScaleControl: drift.setScale(value); break;
        case Octave: drift.setOctave(value); break;
        case Level: drift.setLevel(value); break;
        case Tone: drift.setTone(value); break;
        case Motion: drift.setMotion(value); break;
        case Fireflies: drift.setFireflies(value); break;
        case Wander: drift.setWander(value); break;
        case Sparkle: drift.setSparkle(value); break;
        case Haze: drift.setHaze(value); break;
        default: break;
    }
}

std::string valueText(const Drift& drift, int control) {
    const int value = valueOf(drift, control);
    switch (control) {
        case Key: return drift::keyName(value);
        case ScaleControl: return drift::scale(value).name;
        case Octave: return value > 0 ? "+" + std::to_string(value) : std::to_string(value);
        default: return std::to_string(value);
    }
}

// Rung 0 is at the bottom of the pond, the highest rung at the top.
float rungY(int rung, int count) {
    const float span = kPond.h - 2.0f * kPondInset;
    return kPond.bottom() - kPondInset - span * static_cast<float>(rung) / static_cast<float>(count - 1);
}

int rungAt(float y, int count) {
    const float span = kPond.h - 2.0f * kPondInset;
    const float position = (kPond.bottom() - kPondInset - y) / span * static_cast<float>(count - 1);
    return std::max(0, std::min(count - 1, static_cast<int>(std::lround(position))));
}

float panAt(float x) { return std::max(-1.0f, std::min(1.0f, (x - kPond.centerX()) / (kPond.w * 0.5f))) * 0.7f; }

}  // namespace

Rect DriftScreen::pondRect() { return kPond; }
Rect DriftScreen::powerRect() { return kPower; }

Rect DriftScreen::controlRect(int control) {
    if (control <= Power) return kPower;
    const int index = control - 1;
    const int column = index % 2;
    const int row = index / 2;
    return {kPanelLeft + static_cast<float>(column) * (kControlWidth + kGap),
            kGridTop + static_cast<float>(row) * (kControlHeight + kGap), kControlWidth, kControlHeight};
}

bool DriftScreen::claim(App& app, Touch& touch) {
    Drift& drift = app.engine().drift();
    if (kPond.contains(touch.x, touch.y)) {
        touch.zone = Zone::DriftPond;
        touch.index = rungAt(touch.y, drift::rungCount(drift.scale()));
        drift.playRung(touch.index, kNoteVelocity, panAt(touch.x));
        return true;
    }
    if (kPower.inset(-4.0f).contains(touch.x, touch.y)) {
        touch.zone = Zone::DriftPower;
        app.ui.driftCursor = Power;
        app.toggleDrone();
        return true;
    }
    for (int control = Key; control < kControlCount; ++control) {
        const Rect area = controlRect(control);
        if (!area.inset(-kGap * 0.5f).contains(touch.x, touch.y)) continue;
        touch.zone = Zone::DriftControl;
        touch.index = control;
        touch.value = touch.x < area.centerX() ? -1 : 1;
        touch.timer = kRepeatDelay;
        app.ui.driftCursor = control;
        change(app, control, touch.value);
        return true;
    }
    return false;
}

void DriftScreen::update(App& app, double dt) {
    Input& input = app.input();
    UiState& ui = app.ui;
    Drift& drift = app.engine().drift();
    const int rungs = drift::rungCount(drift.scale());

    // ---- Fingers ----
    for (Touch& touch : input.touches()) {
        if (touch.began || touch.ended) continue;
        if (touch.zone == Zone::DriftPond) {
            // Sliding over the pond rings every rung the finger crosses.
            const int rung = rungAt(touch.y, rungs);
            if (rung != touch.index) {
                touch.index = rung;
                drift.playRung(rung, kNoteVelocity * 0.85f, panAt(touch.x));
            }
        } else if (touch.zone == Zone::DriftControl) {
            touch.timer -= static_cast<float>(dt);
            while (touch.timer <= 0.0f) {
                touch.timer += kRepeatInterval;
                change(app, touch.index, touch.value);
            }
        }
    }

    // ---- Buttons ----
    if (ui.shift) {
        // Zl turns the buttons into the first eight notes of the scale.
        for (int i = 0; i < 8; ++i) {
            if (input.pressed(kNoteButtons[i])) drift.playRung(std::min(i, rungs - 1), kNoteVelocity);
        }
    } else {
        if (input.stepY() != 0) {
            // Up and down walk the rows: the power chip, then the five rows of two.
            int row = ui.driftCursor == Power ? -1 : (ui.driftCursor - 1) / 2;
            const int column = ui.driftCursor == Power ? 0 : (ui.driftCursor - 1) % 2;
            row = std::max(-1, std::min(4, row + input.stepY()));
            ui.driftCursor = row < 0 ? Power : 1 + row * 2 + column;
        }
        if (input.stepX() != 0 && ui.driftCursor != Power) {
            const int index = ui.driftCursor - 1;
            ui.driftCursor = 1 + (index / 2) * 2 + (input.stepX() > 0 ? 1 : 0);
        }
        if (input.pressed(Button::X)) change(app, ui.driftCursor, 1);
        if (input.pressed(Button::Y)) change(app, ui.driftCursor, -1);
        if (input.pressed(Button::A)) app.toggleDrone();
        if (input.pressed(Button::B)) drift.playRung(0, kNoteVelocity);
    }

    // A computer keyboard plays the rungs from the bottom up.
    for (int i = 0; i < kPadsPerBank; ++i) {
        if (input.padKeysPressed() & (1u << i)) drift.playRung(std::min(i, rungs - 1), kNoteVelocity);
    }

    // Rungs light up when they ring, whoever rang them.
    for (int rung = 0; rung < drift::kMaxRungs; ++rung) {
        const uint32_t count = drift.rungTriggerCount(rung);
        if (count != seenRungs_[rung]) {
            seenRungs_[rung] = count;
            rungFlash_[rung] = 1.0f;
        }
        rungFlash_[rung] *= std::exp(-3.0f * static_cast<float>(dt));
    }
}

void DriftScreen::draw(App& app) {
    Canvas& canvas = app.canvas();
    const Drift& drift = app.engine().drift();
    const UiState& ui = app.ui;
    const Color accent = app.accent();
    const int scaleIndex = drift.scale();
    const drift::Scale& scale = drift::scale(scaleIndex);
    const int rungs = drift::rungCount(scaleIndex);
    const float droneLevel = drift.droneLevel();

    // ---- The pond ----
    canvas.roundRect(kPond, kPondRadius, kNight);

    // The drone: four soft bands of mist along the bottom that breathe.
    for (int voice = drift::kDroneVoices - 1; voice >= 0; --voice) {
        const float breath = drift.breath(voice);
        const float height = (40.0f + 26.0f * static_cast<float>(voice)) * (0.85f + 0.15f * breath) * droneLevel;
        if (height < 2.0f) continue;
        const float inset = 14.0f + 22.0f * static_cast<float>(voice);
        const Rect band = {kPond.x + inset, kPond.bottom() - 12.0f - height, kPond.w - 2.0f * inset, height};
        canvas.roundRect(
            band, std::min(height * 0.5f, 26.0f),
            accent.withAlpha(static_cast<uint8_t>((40.0f + 18.0f * static_cast<float>(voice)) * droneLevel)));
    }

    // The ladder of notes. Roots are thicker and named.
    for (int rung = 0; rung < rungs; ++rung) {
        const float y = rungY(rung, rungs);
        const bool root = rung % scale.count == 0;
        const float flash = rungFlash_[rung];
        const Color line = mix(root ? mix(kNightLine, accent, 0.45f) : kNightLine, kFirefly, flash * 0.9f);
        const float thickness = (root ? 4.0f : 2.0f) + 3.0f * flash;
        canvas.line(kPond.x + 56.0f, y, kPond.right() - 24.0f, y, thickness, line);
        if (root) {
            canvas.text(Font::Label, kTextSmall, drift::keyName(drift.key()), kPond.x + 30.0f, y,
                        mix(accent, kFirefly, flash), AlignX::Center);
        } else {
            canvas.circle(kPond.x + 30.0f, y, 3.0f, mix(kNightLine, kFirefly, flash));
        }
    }

    // Fingers on the pond
    for (const Touch& touch : app.input().touches()) {
        if (touch.zone != Zone::DriftPond || touch.ended) continue;
        const float y = rungY(touch.index, rungs);
        canvas.circle(touch.x, y, 26.0f, kWhite.withAlpha(60));
        canvas.circle(touch.x, y, 12.0f, kWhite.withAlpha(200));
    }

    // The fireflies, with a halo while they glow.
    const float innerLeft = kPond.x + 40.0f, innerWidth = kPond.w - 64.0f;
    for (int i = 0; i < drift::kMaxFireflies; ++i) {
        const Drift::FireflyView fly = drift.firefly(i);
        if (!fly.visible) continue;
        const float cx = innerLeft + fly.x * innerWidth;
        const float cy = kPond.y + kPondInset + fly.y * (kPond.h - 2.0f * kPondInset);
        if (fly.glow > 0.02f) {
            canvas.circle(cx, cy, 12.0f + 30.0f * fly.glow, kFirefly.withAlpha(static_cast<uint8_t>(70.0f * fly.glow)));
            canvas.circle(cx, cy, 10.0f + 10.0f * fly.glow,
                          kFirefly.withAlpha(static_cast<uint8_t>(140.0f * fly.glow)));
        }
        canvas.circle(cx, cy, 9.0f, mix(mix(kNightLine, kFirefly, 0.7f), kFirefly, fly.glow));
        canvas.circle(cx - 3.0f, cy - 1.0f, 1.8f, kNight);
        canvas.circle(cx + 3.0f, cy - 1.0f, 1.8f, kNight);
    }

    if (!drift.on() && droneLevel < 0.01f) {
        canvas.text(Font::Label, kTextBody, "touch the pond to play", kPond.centerX(), kPond.y + 46.0f,
                    mix(kNightLine, kPaper, 0.6f), AlignX::Center);
        canvas.text(Font::Label, kTextSmall, "a starts the drone", kPond.centerX(), kPond.y + 80.0f,
                    mix(kNightLine, kPaper, 0.4f), AlignX::Center);
    }

    // ---- The power chip ----
    const bool on = drift.on();
    const bool powerSelected = ui.driftCursor == Power;
    canvas.outlineRoundRect(kPower, 22.0f, powerSelected ? 5.0f : 3.0f, kInk, on ? accent : kPaper);
    const float knobX = kPower.x + 50.0f, knobY = kPower.centerY();
    canvas.circle(knobX, knobY, 26.0f, kInk);
    canvas.circle(knobX, knobY, 21.0f, on ? kPaper : kPutty);
    canvas.circle(knobX, knobY, 8.0f + 4.0f * droneLevel, on ? accent : kInkSoft);
    canvas.text(Font::Label, kTextTitle, on ? "drone on" : "drone off", kPower.x + 96.0f, kPower.centerY(), kInk);
    canvas.text(Font::Label, kTextBody, std::string(drift::keyName(drift.key())) + " " + scale.name,
                kPower.right() - 24.0f, kPower.centerY(), on ? kInk : kInkSoft, AlignX::Right);

    // ---- The controls ----
    for (int control = Key; control < kControlCount; ++control) {
        const Rect area = controlRect(control);
        const bool selected = ui.driftCursor == control;
        canvas.outlineRoundRect(area, 20.0f, selected ? 5.0f : 3.0f, kInk,
                                selected ? mix(kPaper, accent, 0.35f) : kPaper);
        canvas.text(Font::Label, kTextSmall, kCaptions[control], area.centerX(), area.y + 22.0f, kInkSoft,
                    AlignX::Center);
        const bool word = control == Key || control == ScaleControl;
        canvas.text(word ? Font::Label : Font::Number, word ? kTextPad : kNumberBig, valueText(drift, control),
                    area.centerX(), area.y + 54.0f, kInk, AlignX::Center);
        canvas.triangle(area.x + 22.0f, area.y + 52.0f, 15.0f, 180.0f, kInkSoft);
        canvas.triangle(area.right() - 22.0f, area.y + 52.0f, 15.0f, 0.0f, kInkSoft);
    }
}

}  // namespace siu
