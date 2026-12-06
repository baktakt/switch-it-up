#include <cmath>
#include <string>

#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

constexpr float kTop = kChipTop;
constexpr float kHeight = kChipHeight;
constexpr float kRadius = 20.0f;
constexpr float kLine = 3.0f;

constexpr Rect kTabPads = {28.0f, kTop, 86.0f, kHeight};
constexpr Rect kTabSequencer = {120.0f, kTop, 72.0f, kHeight};
constexpr Rect kTabDrift = {198.0f, kTop, 82.0f, kHeight};
constexpr Rect kTabMixer = {286.0f, kTop, 72.0f, kHeight};
constexpr Rect kPlay = {370.0f, kTop, 68.0f, kHeight};
constexpr Rect kRecord = {444.0f, kTop, 68.0f, kHeight};
constexpr Rect kTempo = {524.0f, kTop, 134.0f, kHeight};
constexpr Rect kSwing = {664.0f, kTop, 134.0f, kHeight};
constexpr Rect kPattern = {804.0f, kTop, 134.0f, kHeight};
constexpr Rect kBank = {944.0f, kTop, 124.0f, kHeight};
constexpr Rect kHelp = {1080.0f, kTop, 68.0f, kHeight};
constexpr Rect kMascot = {1160.0f, 18.0f, 92.0f, 84.0f};

constexpr float kRepeatDelay = 0.4f;
constexpr float kRepeatInterval = 0.06f;

// Chips are a little taller to the finger than to the eye.
bool hit(const Rect& chip, const Touch& touch) {
    const Rect target = {chip.x - 4.0f, 14.0f, chip.w + 8.0f, 90.0f};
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
    // Holding tempo or swing keeps counting.
    for (Touch& touch : app.input().touches()) {
        if (touch.ended || touch.began) continue;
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
    drawTab(canvas, kTabMixer, "mix", ui.module == Module::Mixer, kMint);
    // A small dot on the tab tells that the drone plays while you are elsewhere.
    if (engine.drift().on() && ui.module != Module::Drift) {
        canvas.circle(kTabDrift.right() - 14.0f, kTabDrift.y + 14.0f, 6.0f, kPink);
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

    // The mascot bobs on every beat while the music plays.
    MascotState mascot = ui.mascot;
    if (playing) mascot.squash = std::min(1.0f, mascot.squash + 0.3f * std::exp(-beat * 5.0f));
    drawMascot(canvas, mascot, app.accent(), kMascot.centerX(), kMascot.centerY() + 2.0f);
}

void drawMascot(Canvas& canvas, const MascotState& state, Color body, float cx, float cy) {
    const float radius = 31.0f;
    const float rx = radius * (1.0f + 0.16f * state.squash);
    const float ry = radius * (1.0f - 0.2f * state.squash);
    const float ground = cy + radius;  // the feet stay put while the body squashes
    const float bodyY = ground - ry;

    canvas.ellipse(cx, ground + 1.0f, rx * 0.8f, 4.0f, kPuttyDark);
    canvas.ellipse(cx, bodyY, rx, ry, body);

    const float eyeY = bodyY - ry * 0.2f;
    const float eyeGap = rx * 0.4f;
    for (int side = -1; side <= 1; side += 2) {
        const float ex = cx + static_cast<float>(side) * eyeGap + state.lookX * 2.0f;
        if (state.blink > 0.0f) {
            canvas.line(ex - 6.0f, eyeY, ex + 6.0f, eyeY, 3.5f, kInk);
        } else {
            canvas.circle(ex, eyeY, 8.5f, kWhite);
            canvas.circle(ex + state.lookX * 3.0f, eyeY + state.lookY * 3.0f, 4.3f, kInk);
        }
    }
    canvas.ellipse(cx + state.lookX * 2.0f, bodyY + ry * 0.45f, 5.0f + 2.0f * state.mouth, 2.0f + 6.0f * state.mouth,
                   kInk);
}

}  // namespace siu
