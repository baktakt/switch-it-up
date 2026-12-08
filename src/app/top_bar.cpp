#include <cmath>
#include <string>

#include "app/mascot.h"
#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

constexpr float kTop = kChipTop;
constexpr float kHeight = kChipHeight;
constexpr float kRadius = 20.0f;
constexpr float kLine = 3.0f;

constexpr Rect kTabPads = {28.0f, kTop, 80.0f, kHeight};
constexpr Rect kTabSequencer = {114.0f, kTop, 64.0f, kHeight};
constexpr Rect kTabDrift = {184.0f, kTop, 74.0f, kHeight};
constexpr Rect kTabSway = {264.0f, kTop, 78.0f, kHeight};
constexpr Rect kTabMixer = {348.0f, kTop, 64.0f, kHeight};
constexpr Rect kPlay = {424.0f, kTop, 62.0f, kHeight};
constexpr Rect kRecord = {492.0f, kTop, 62.0f, kHeight};
constexpr Rect kTempo = {566.0f, kTop, 120.0f, kHeight};
constexpr Rect kSwing = {692.0f, kTop, 120.0f, kHeight};
constexpr Rect kPattern = {818.0f, kTop, 120.0f, kHeight};
constexpr Rect kBank = {944.0f, kTop, 124.0f, kHeight};
constexpr Rect kHelp = {1080.0f, kTop, 68.0f, kHeight};
constexpr Rect kMascot = {1160.0f, 18.0f, 92.0f, 84.0f};

constexpr float kRepeatDelay = 0.4f;
constexpr float kRepeatInterval = 0.06f;
constexpr float kMascotHold = 0.6f;  // a finger resting this long on the mascot opens the picker

// Chips are a little taller to the finger than to the eye, and reach into the gaps between them.
bool hit(const Rect& chip, const Touch& touch) {
    const Rect target = {chip.x - 3.0f, 14.0f, chip.w + 6.0f, 90.0f};
    return target.contains(touch.x, touch.y);
}

void drawTab(Canvas& canvas, const Rect& area, const char* label, bool active, Color color) {
    drawChip(canvas, area, active ? color : kPaper);
    canvas.text(Font::Label, kTextPad, label, area.centerX(), area.centerY(), kInk, AlignX::Center);
}

// A value with a caption under it and an arrow on each side. A tap on the
// left half counts down, on the right half up.
void drawStepper(Canvas& canvas, const Rect& area, Font font, const std::string& value, const char* caption,
                 Color valueColor) {
    drawChip(canvas, area, kPaper);
    canvas.text(font, kNumberBig, value, area.centerX(), area.y + 25.0f, valueColor, AlignX::Center);
    canvas.text(Font::Label, kTextSmall, caption, area.centerX(), area.y + 51.0f, kInkSoft, AlignX::Center);
    canvas.triangle(area.x + 20.0f, area.centerY(), 15.0f, 180.0f, kInkSoft);
    canvas.triangle(area.right() - 20.0f, area.centerY(), 15.0f, 0.0f, kInkSoft);
}

void applyStep(App& app, int zone, int direction) {
    switch (zone) {
        case Zone::Tempo: app.changeTempo(direction); break;
        case Zone::Swing: app.changeSwing(direction); break;
        case Zone::Pattern: app.changePattern(direction); break;
        case Zone::Bank: app.setBank(app.ui.bank + direction); break;
        default: break;
    }
}

}  // namespace

void drawChip(Canvas& canvas, const Rect& area, Color fill) {
    canvas.outlineRoundRect(area, kRadius, kLine, kInk, fill);
}

bool TopBar::claim(App& app, Touch& touch) {
    if (touch.y > kContentTop) return false;

    if (hit(kTabPads, touch)) {
        touch.zone = Zone::TabPads;
        app.setModule(Module::Pads);
    } else if (hit(kTabSequencer, touch)) {
        touch.zone = Zone::TabSequencer;
        app.setModule(Module::Sequencer);
    } else if (hit(kTabDrift, touch)) {
        touch.zone = Zone::TabDrift;
        app.setModule(Module::Drift);
    } else if (hit(kTabSway, touch)) {
        touch.zone = Zone::TabSway;
        app.setModule(Module::Sway);
    } else if (hit(kTabMixer, touch)) {
        touch.zone = Zone::TabMixer;
        app.setModule(Module::Mixer);
    } else if (hit(kPlay, touch)) {
        touch.zone = Zone::Play;
        app.togglePlay();
    } else if (hit(kRecord, touch)) {
        touch.zone = Zone::Record;
        app.toggleRecordLatch();
    } else if (hit(kHelp, touch)) {
        touch.zone = Zone::Help;
        app.ui.helpOpen = true;
    } else if (kMascot.contains(touch.x, touch.y)) {
        touch.zone = Zone::Mascot;
        app.ui.mascot.squash = 1.0f;  // poke
        app.ui.mascot.mouth = 1.0f;
        app.ui.mascot.perk = 1.0f;
        app.ui.mascot.wag = 0.6f;
    } else {
        const struct {
            const Rect* area;
            int zone;
        } steppers[] = {
            {&kTempo, Zone::Tempo}, {&kSwing, Zone::Swing}, {&kPattern, Zone::Pattern}, {&kBank, Zone::Bank}};
        for (const auto& stepper : steppers) {
            if (!hit(*stepper.area, touch)) continue;
            touch.zone = stepper.zone;
            touch.value = touch.x < stepper.area->centerX() ? -1 : 1;
            touch.timer = kRepeatDelay;
            applyStep(app, touch.zone, touch.value);
            break;
        }
    }
    if (touch.zone == Zone::None) touch.zone = Zone::Blocked;  // a miss between chips does nothing
    return true;
}

void TopBar::update(App& app, double dt) {
    // Holding tempo or swing keeps counting. A finger that stays on the mascot asks for another one.
    for (Touch& touch : app.input().touches()) {
        if (touch.ended || touch.began) continue;
        if (touch.zone == Zone::Mascot && touch.age >= kMascotHold) {
            touch.zone = Zone::Blocked;
            app.openPetPicker();
        }
        if (touch.zone != Zone::Tempo && touch.zone != Zone::Swing) continue;
        touch.timer -= static_cast<float>(dt);
        while (touch.timer <= 0.0f) {
            touch.timer += kRepeatInterval;
            applyStep(app, touch.zone, touch.value);
        }
    }
}

void TopBar::draw(App& app) {
    Canvas& canvas = app.canvas();
    Engine& engine = app.engine();
    const UiState& ui = app.ui;
    const bool playing = engine.playing();
    // 0..1 inside the current beat, for anything that pulses in time.
    const float beat = playing ? std::fmod(engine.barPosition(), 4.0f) / 4.0f : 0.0f;

    drawTab(canvas, kTabPads, "pads", ui.module == Module::Pads, kTomato);
    drawTab(canvas, kTabSequencer, "seq", ui.module == Module::Sequencer, kSky);
    drawTab(canvas, kTabDrift, "drift", ui.module == Module::Drift, kPink);
    drawTab(canvas, kTabSway, "sway", ui.module == Module::Sway, kLime);
    drawTab(canvas, kTabMixer, "mix", ui.module == Module::Mixer, kMint);
    // A small dot on the tab tells that the drone plays while you are elsewhere, or that sway holds a chord.
    if (engine.drift().on() && ui.module != Module::Drift) {
        canvas.circle(kTabDrift.right() - 13.0f, kTabDrift.y + 13.0f, 6.0f, kPink);
    }
    if (engine.sway().chordHeld() && ui.module != Module::Sway) {
        canvas.circle(kTabSway.right() - 13.0f, kTabSway.y + 13.0f, 6.0f, kLime);
    }

    // Play / stop
    drawChip(canvas, kPlay, playing ? app.accent() : kPaper);
    if (playing) {
        canvas.roundRect({kPlay.centerX() - 12.0f, kPlay.centerY() - 12.0f, 24.0f, 24.0f}, 5.0f, kInk);
    } else {
        canvas.triangle(kPlay.centerX() + 1.0f, kPlay.centerY(), 30.0f, 0.0f, kInk);
    }

    // Record: armed fills the chip, recording makes the dot pulse with the beat
    const bool recording = ui.recordArmed && playing;
    drawChip(canvas, kRecord, ui.recordArmed ? kTomato : kPaper);
    const float pulse = recording ? 1.0f - beat : 0.0f;
    canvas.circle(kRecord.centerX(), kRecord.centerY(), 12.0f + 3.0f * pulse, ui.recordArmed ? kWhite : kTomato);

    drawStepper(canvas, kTempo, Font::Number, std::to_string(static_cast<int>(std::lround(engine.tempo()))), "bpm",
                kInk);
    drawStepper(canvas, kSwing, Font::Number,
                std::to_string(static_cast<int>(std::lround(engine.swing() * 100.0f))) + "%", "swing", kInk);

    // A pattern that waits for the bar line blinks until it takes over.
    const bool queued = engine.queuedPattern() >= 0;
    const bool blinkOff = queued && std::fmod(ui.time, 0.3) < 0.12;
    drawStepper(canvas, kPattern, Font::Number, std::to_string(app.shownPattern() + 1), "pattern",
                blinkOff ? kPuttyDark : (queued ? app.accent() : kInk));

    drawStepper(canvas, kBank, Font::Label, std::string(1, static_cast<char>('a' + ui.bank)), "bank", kInk);

    drawChip(canvas, kHelp, kPaper);
    canvas.text(Font::Label, kNumberBig, "?", kHelp.centerX(), kHelp.centerY() + 2.0f, kInk, AlignX::Center);

    // The mascot nods and wags with the beat, and puts on headphones to record.
    MascotPose pose;
    pose.playing = playing;
    pose.recordArmed = ui.recordArmed;
    pose.beat = beat;
    pose.time = ui.time;
    drawMascot(canvas, ui.pet, ui.mascot, pose, app.accent(), kMascot.centerX(), kMascot.centerY(), 4.0f);
}

}  // namespace siu
