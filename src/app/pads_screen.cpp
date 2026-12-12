#include <algorithm>
#include <cmath>
#include <string>

#include "app/pad_grid.h"
#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

// Where the pads sit and which buttons play them is in app/pad_grid.h: the
// thread that answers a hit before this screen sees it goes by the same.
using padgrid::kGap;
constexpr float kPadRadius = 22.0f;
constexpr float kPadDepth = 7.0f;   // how far a pad stands out
constexpr float kPadTravel = 5.0f;  // how far it sinks when pressed

constexpr const uint32_t* kPadButtons = padgrid::kButtons;
constexpr const char* kPadHints[padgrid::kNumButtons] = {"down", "left", "up", "right", "b", "y", "x", "a"};

void drawHint(Canvas& canvas, const char* hint, float cx, float cy) {
    canvas.circle(cx, cy, 16.0f, kInk);
    canvas.circle(cx, cy, 13.5f, kPaper);
    const std::string name = hint;
    if (name == "right") {
        canvas.triangle(cx + 1.0f, cy, 15.0f, 0.0f, kInk);
    } else if (name == "down") {
        canvas.triangle(cx, cy + 1.0f, 15.0f, 90.0f, kInk);
    } else if (name == "left") {
        canvas.triangle(cx - 1.0f, cy, 15.0f, 180.0f, kInk);
    } else if (name == "up") {
        canvas.triangle(cx, cy - 1.0f, 15.0f, 270.0f, kInk);
    } else {
        canvas.text(Font::Label, kTextSmall, name, cx, cy, kInk, AlignX::Center);
    }
}

// A bar along the bottom of a pad that fills while a finger rests on it.
void drawHold(Canvas& canvas, const Rect& face, float progress) {
    const Rect track = {face.x + 18.0f, face.bottom() - 13.0f, face.w - 36.0f, 6.0f};
    canvas.roundRect(track, 3.0f, kPuttyDark);
    canvas.roundRect({track.x, track.y, std::max(6.0f, track.w * progress), track.h}, 3.0f, kInk);
}

}  // namespace

const char* buttonHint(int indexInBank, bool shift) {
    const int first = shift ? 8 : 0;
    if (indexInBank < first || indexInBank >= first + 8) return nullptr;
    return kPadHints[indexInBank - first];
}

Rect PadsScreen::padRect(int indexInBank) { return padgrid::rect(indexInBank); }

// A finger that lands on a pad plays it. (Where the thread that feeds the
// sound reads the touch screen, it has done this before the frame saw the
// finger, and the finger does not come by here: see App::handleTouches().)
bool PadsScreen::claim(App& app, Touch& touch) {
    const int i = padgrid::at(touch.x, touch.y);
    if (i < 0) return false;
    touch.zone = Zone::Pad;
    touch.index = app.ui.bank * kPadsPerBank + i;
    app.hitPad(touch.index, padgrid::velocityAt(i, touch.x, touch.y));
    return true;
}

void PadsScreen::update(App& app, double) {
    Input& input = app.input();
    UiState& ui = app.ui;
    const int first = ui.bank * kPadsPerBank;
    const int shift = ui.shift ? padgrid::kShiftedBy : 0;

    // A press that was answered before this frame saw it is not "pressed" here any more, only held.
    for (int i = 0; i < padgrid::kNumButtons; ++i) {
        const int pad = first + shift + i;
        if (input.pressed(kPadButtons[i])) app.hitPad(pad, 1.0f);
        if (input.held(kPadButtons[i])) ui.pads[static_cast<size_t>(pad)].pressed = true;
    }
    // Keys of a computer keyboard reach all sixteen pads directly.
    for (int i = 0; i < kPadsPerBank; ++i) {
        const uint32_t bit = 1u << i;
        if (input.padKeysPressed() & bit) app.hitPad(first + i, 1.0f);
        if (input.padKeysHeld() & bit) ui.pads[static_cast<size_t>(first + i)].pressed = true;
    }
    const bool recording = ui.recordArmed && app.engine().playing();
    for (Touch& touch : input.touches()) {
        if (touch.zone != Zone::Pad || touch.ended) continue;
        ui.pads[static_cast<size_t>(touch.index)].pressed = true;

        // A finger that rests on a pad opens the sound browser for it. Sliding off calls it off.
        const Rect area = padRect(touch.index % kPadsPerBank);
        if (!area.inset(-kGap).contains(touch.x, touch.y)) touch.dragged = true;
        if (touch.dragged || ui.erasing || recording || touch.age < kHoldToBrowse) continue;
        touch.zone = Zone::Blocked;  // this finger has done its job
        app.openSoundBrowser(touch.index);
        break;
    }
}

void PadsScreen::draw(App& app) {
    Canvas& canvas = app.canvas();
    Engine& engine = app.engine();
    const UiState& ui = app.ui;
    const int first = ui.bank * kPadsPerBank;
    const int pattern = engine.currentPattern();

    // A strip of sixteen lights: the playhead, and where the selected pad hits.
    const int playStep = engine.currentStep();
    const Color selectedColor = tagColor(app.sounds().pad(ui.selectedPad).tag);
    const float lightWidth = (kScreenWidth - 2.0f * kMargin - 15.0f * 6.0f) / 16.0f;
    for (int index = 0; index < kNumSteps; ++index) {
        const float x = kMargin + static_cast<float>(index) * (lightWidth + 6.0f);
        const bool hasHit = engine.step(pattern, ui.selectedPad, index).on();
        Color color = index % 4 == 0 ? kPuttyDark : kPutty;
        if (hasHit) color = selectedColor;
        float height = 10.0f;
        if (index == playStep) {
            color = kInk;
            height = 14.0f;
        }
        canvas.roundRect({x, 117.0f - height * 0.5f, lightWidth, height}, height * 0.5f, color);
    }

    // How far a resting finger is from opening the sound browser, per pad.
    float hold[kPadsPerBank] = {};
    for (const Touch& touch : app.input().touches()) {
        if (touch.zone != Zone::Pad || touch.dragged || touch.ended || touch.index / kPadsPerBank != ui.bank) continue;
        const double progress = (touch.age - kHoldShows) / (kHoldToBrowse - kHoldShows);
        hold[touch.index % kPadsPerBank] = static_cast<float>(std::max(0.0, std::min(1.0, progress)));
    }

    bool anyFilled = false;
    for (int i = 0; i < kPadsPerBank; ++i) {
        const int pad = first + i;
        const PadInfo& info = app.sounds().pad(pad);
        const PadVisual& visual = ui.pads[static_cast<size_t>(pad)];
        const Rect area = padRect(i);
        anyFilled = anyFilled || info.filled;

        if (!info.filled) {
            // Nothing on this pad: it lies flat and stays quiet.
            const Rect face = {area.x, area.y + kPadDepth, area.w, area.h - kPadDepth};
            canvas.roundRect(face, kPadRadius, kPaperDim);
            canvas.text(Font::Number, kNumberSmall, std::to_string(i + 1), face.x + 18.0f, face.y + 24.0f, kPuttyDark);
            if (hold[i] > 0.0f) drawHold(canvas, face, hold[i]);
            continue;
        }

        const Color tag = tagColor(info.tag);
        const float sink = visual.press * kPadTravel;
        const Rect side = {area.x, area.y + kPadDepth, area.w, area.h - kPadDepth};
        const Rect face = {area.x, area.y + sink, area.w, area.h - kPadDepth};
        const Color faceColor = mix(kPutty, tag, visual.flash);

        canvas.roundRect(side, kPadRadius, mix(kPuttyDark, mix(tag, kInk, 0.35f), visual.flash * 0.8f));
        if (pad == ui.selectedPad) {
            canvas.roundRect(face, kPadRadius, kInk);
            canvas.roundRect(face.inset(3.0f), kPadRadius - 3.0f, faceColor);
        } else {
            canvas.roundRect(face, kPadRadius, faceColor);
        }

        const float numberWidth =
            canvas.text(Font::Number, kNumberSmall, std::to_string(i + 1), face.x + 18.0f, face.y + 25.0f, kInkSoft);
        canvas.circle(face.x + 18.0f + numberWidth + 14.0f, face.y + 25.0f, 6.0f, mix(tag, kInk, visual.flash * 0.6f));
        const std::string name = canvas.fitText(Font::Label, kTextPad, info.name, face.w - 36.0f);
        canvas.text(Font::Label, kTextPad, name, face.x + 18.0f, face.bottom() - 30.0f, kInk);

        if (const char* hint = buttonHint(i, ui.shift)) drawHint(canvas, hint, face.right() - 32.0f, face.y + 30.0f);
        if (hold[i] > 0.0f) drawHold(canvas, face, hold[i]);
    }

    if (!anyFilled) {
        // A friendly word instead of sixteen dead pads.
        const float cx = kScreenWidth * 0.5f;
        const Rect card = {cx - 330.0f, 312.0f, 660.0f, 188.0f};
        canvas.outlineRoundRect(card, 26.0f, 3.0f, kInk, kPaper);
        canvas.text(Font::Label, kTextTitle, "no sounds here yet", cx, card.y + 48.0f, kInk, AlignX::Center);
        canvas.text(Font::Label, kTextBody, "hold a pad to pick a sound for it", cx, card.y + 100.0f, kInkSoft,
                    AlignX::Center);
        canvas.text(Font::Label, kTextBody, "or put wav files in /switch/switch-it-up/samples", cx, card.y + 140.0f,
                    kInkSoft, AlignX::Center);
    }
}

}  // namespace siu
