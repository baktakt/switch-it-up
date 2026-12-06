#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

constexpr int kRows = 8;  // tracks on screen at once: pads 1-8 or 9-16 of the bank
constexpr float kHeaderTop = 104.0f;
constexpr float kGridTop = 142.0f;
constexpr float kRowPitch = 69.0f;
constexpr float kCellHeight = 62.0f;
constexpr float kLabelWidth = 188.0f;
constexpr float kCellsLeft = 235.0f;
constexpr float kCellWidth = 56.0f;
constexpr float kCellGap = 6.0f;
constexpr float kBeatGap = 8.0f;  // extra space between the four beats of the bar
constexpr float kCellRadius = 12.0f;

constexpr int kDefaultVelocity = 100;
constexpr int kVelocityButtonStep = 16;
constexpr float kDragThreshold = 14.0f;

// What a finger on the grid is doing, kept in Touch::value.
enum Gesture : int { Pending = 0, PaintOn, PaintOff, Velocity };

float cellX(int column) {
    return kCellsLeft + static_cast<float>(column) * (kCellWidth + kCellGap) +
           static_cast<float>(column / 4) * kBeatGap;
}

float rowY(int row) { return kGridTop + static_cast<float>(row) * kRowPitch; }

int columnAt(float x) {
    for (int column = 0; column < kNumSteps; ++column) {
        const float left = cellX(column) - kCellGap * 0.5f;
        if (x >= left && x < left + kCellWidth + kCellGap) return column;
    }
    return -1;
}

int page(const UiState& ui) { return (ui.selectedPad % kPadsPerBank) / kRows; }
int firstPadOnPage(const UiState& ui) { return ui.bank * kPadsPerBank + page(ui) * kRows; }

void setVelocity(Engine& engine, int pattern, int pad, int column, int velocity) {
    Step step = engine.step(pattern, pad, column);
    step.velocity = static_cast<uint8_t>(std::max(1, std::min(127, velocity)));
    engine.setStep(pattern, pad, column, step);
}

}  // namespace

Rect SequencerScreen::labelRect(int row) { return {kMargin, rowY(row), kLabelWidth, kCellHeight}; }

Rect SequencerScreen::cellRect(int row, int column) { return {cellX(column), rowY(row), kCellWidth, kCellHeight}; }

Rect SequencerScreen::pageRect() { return {kMargin, kHeaderTop, kLabelWidth, 32.0f}; }

bool SequencerScreen::cellAt(float x, float y, int& row, int& column) {
    if (y < kGridTop - 3.0f || y >= kGridTop + kRows * kRowPitch) return false;
    row = std::min(kRows - 1, static_cast<int>((y - (kGridTop - 3.0f)) / kRowPitch));
    column = columnAt(x);
    return column >= 0;
}

void SequencerScreen::toggleStep(App& app, int pad, int column) {
    Engine& engine = app.engine();
    const int pattern = engine.currentPattern();
    Step step = engine.step(pattern, pad, column);
    if (step.on()) {
        engine.setStep(pattern, pad, column, Step{});
        return;
    }
    step.velocity = kDefaultVelocity;
    step.pitch = 0;
    engine.setStep(pattern, pad, column, step);
    if (!engine.playing())
        engine.triggerPad(pad, static_cast<float>(kDefaultVelocity) / 127.0f);  // hear what was placed
}

bool SequencerScreen::claim(App& app, Touch& touch) {
    UiState& ui = app.ui;
    Engine& engine = app.engine();
    const int first = firstPadOnPage(ui);

    if (pageRect().inset(-6.0f).contains(touch.x, touch.y)) {
        touch.zone = Zone::PageSwitch;
        app.selectPad(ui.bank * kPadsPerBank + (ui.selectedPad % kPadsPerBank + kRows) % kPadsPerBank);
        return true;
    }

    int row = 0, column = 0;
    if (cellAt(touch.x, touch.y, row, column)) {
        const int pad = first + row;
        if (!app.sounds().pad(pad).filled) {
            touch.zone = Zone::Blocked;
            return true;
        }
        app.selectPad(pad);
        ui.cursorStep = column;
        touch.zone = Zone::StepCell;
        touch.index = pad * kNumSteps + column;
        const Step step = engine.step(engine.currentPattern(), pad, column);
        if (step.on()) {
            // Could become a tap (step off), a swipe (erase) or a vertical drag (velocity).
            touch.value = Pending;
            touch.timer = static_cast<float>(step.velocity);
        } else {
            toggleStep(app, pad, column);
            touch.value = PaintOn;
            touch.timer = static_cast<float>(kDefaultVelocity);
        }
        return true;
    }

    for (int r = 0; r < kRows; ++r) {
        const Rect label = labelRect(r);
        const Rect target = {label.x, label.y - 3.0f, label.w + 10.0f, kRowPitch};
        if (!target.contains(touch.x, touch.y)) continue;
        touch.zone = Zone::TrackLabel;
        touch.index = first + r;
        app.hitPad(first + r, 1.0f);  // select the track and hear it
        return true;
    }
    return false;
}

void SequencerScreen::update(App& app, double) {
    Input& input = app.input();
    UiState& ui = app.ui;
    Engine& engine = app.engine();
    const int pattern = engine.currentPattern();
    const int bankFirst = ui.bank * kPadsPerBank;

    // ---- Fingers on the grid ----
    for (Touch& touch : input.touches()) {
        if (touch.zone != Zone::StepCell || touch.began) continue;
        const int pad = touch.index / kNumSteps;
        const int startColumn = touch.index % kNumSteps;
        const float dx = touch.x - touch.startX;
        const float dy = touch.y - touch.startY;
        const bool vertical = std::fabs(dy) > kDragThreshold && std::fabs(dy) > std::fabs(dx);
        const int column = columnAt(touch.x);

        if (touch.ended) {
            if (touch.value == Pending) engine.setStep(pattern, pad, startColumn, Step{});  // a plain tap: step off
            continue;
        }

        if (touch.value == Pending) {
            if (vertical) {
                touch.value = Velocity;
            } else if (column >= 0 && column != startColumn) {
                touch.value = PaintOff;
                engine.setStep(pattern, pad, startColumn, Step{});
            }
        } else if (touch.value == PaintOn && !touch.dragged && vertical && column == startColumn) {
            touch.value = Velocity;  // placed a step and kept dragging: set its level right away
        }

        if (touch.value == Velocity) {
            setVelocity(engine, pattern, pad, startColumn, static_cast<int>(touch.timer - dy * 0.9f));
        } else if (touch.value == PaintOn && column >= 0 && column != startColumn) {
            touch.dragged = true;
            if (!engine.step(pattern, pad, column).on()) {
                Step step;
                step.velocity = kDefaultVelocity;
                engine.setStep(pattern, pad, column, step);
            }
        } else if (touch.value == PaintOff && column >= 0) {
            engine.setStep(pattern, pad, column, Step{});
        }
    }

    // A finger that rests on the name of a track opens the sound browser for it.
    for (Touch& touch : input.touches()) {
        if (touch.zone != Zone::TrackLabel || touch.ended) continue;
        if (std::fabs(touch.x - touch.startX) > kDragThreshold || std::fabs(touch.y - touch.startY) > kDragThreshold) {
            touch.dragged = true;
        }
        if (touch.dragged || ui.erasing || touch.age < kHoldToBrowse) continue;
        touch.zone = Zone::Blocked;
        app.openSoundBrowser(touch.index);
        return;
    }

    // ---- Buttons ----
    const int pad = ui.selectedPad;
    const Step current = engine.step(pattern, pad, ui.cursorStep);
    if (ui.shift) {
        if (input.stepY() != 0 && current.on()) {
            Step step = current;
            step.pitch =
                static_cast<int8_t>(std::max(-kMaxStepPitch, std::min(kMaxStepPitch, step.pitch - input.stepY())));
            engine.setStep(pattern, pad, ui.cursorStep, step);
        }
        if (input.pressed(Button::Y) && engine.trackHasSteps(pattern, pad)) {
            app.rememberForUndo();
            engine.clearTrack(pattern, pad);
            app.toast("cleared " + app.sounds().pad(pad).name + ". zl + minus brings it back", 2.6f);
        }
        if (input.pressed(Button::X) && engine.patternHasSteps(pattern)) {
            app.rememberForUndo();
            engine.clearPattern(pattern);
            app.toast("cleared pattern " + std::to_string(pattern + 1) + ". zl + minus brings it back", 2.6f);
        }
    } else {
        if (input.stepX() != 0) ui.cursorStep = (ui.cursorStep + input.stepX() + kNumSteps) % kNumSteps;
        if (input.stepY() != 0) {
            const int index = (pad % kPadsPerBank + input.stepY() + kPadsPerBank) % kPadsPerBank;
            app.selectPad(bankFirst + index);
        }
        const bool filled = app.sounds().pad(pad).filled;
        if (input.pressed(Button::A) && filled) toggleStep(app, pad, ui.cursorStep);
        if (input.pressed(Button::B)) app.hitPad(pad, 1.0f);
        if (input.pressed(Button::X) && current.on()) {
            setVelocity(engine, pattern, pad, ui.cursorStep, current.velocity + kVelocityButtonStep);
        }
        if (input.pressed(Button::Y) && current.on()) {
            setVelocity(engine, pattern, pad, ui.cursorStep, current.velocity - kVelocityButtonStep);
        }
    }

    // A computer keyboard can still play the pads while the grid is open.
    for (int i = 0; i < kPadsPerBank; ++i) {
        if (input.padKeysPressed() & (1u << i)) app.hitPad(bankFirst + i, 1.0f);
    }
}

void SequencerScreen::draw(App& app) {
    Canvas& canvas = app.canvas();
    Engine& engine = app.engine();
    const UiState& ui = app.ui;
    const int pattern = engine.currentPattern();
    const int first = firstPadOnPage(ui);
    const int playStep = engine.currentStep();

    // ---- Header: page switch, beat numbers and the playhead ----
    const Rect pageChip = pageRect();
    canvas.outlineRoundRect(pageChip, 16.0f, 2.5f, kInk, kPaper);
    const bool secondPage = page(ui) == 1;
    canvas.text(Font::Label, kTextSmall, secondPage ? "pads 9-16" : "pads 1-8", pageChip.x + 16.0f, pageChip.centerY(),
                kInk);
    canvas.triangle(pageChip.right() - 22.0f, pageChip.centerY(), 13.0f, secondPage ? 270.0f : 90.0f, kInk);

    for (int column = 0; column < kNumSteps; ++column) {
        const float cx = cellX(column) + kCellWidth * 0.5f;
        if (column == playStep) {
            canvas.roundRect({cellX(column), kHeaderTop + 9.0f, kCellWidth, 16.0f}, 8.0f, kInk);
        } else if (column % 4 == 0) {
            canvas.text(Font::Number, kNumberSmall, std::to_string(column + 1), cx, kHeaderTop + 17.0f, kInkSoft,
                        AlignX::Center);
        } else {
            canvas.circle(cx, kHeaderTop + 17.0f, 2.5f, kPuttyDark);
        }
    }

    // A soft band follows the playhead down all tracks.
    if (playStep >= 0) {
        canvas.roundRect({cellX(playStep) - 4.0f, kGridTop - 4.0f, kCellWidth + 8.0f,
                          static_cast<float>(kRows - 1) * kRowPitch + kCellHeight + 8.0f},
                         kCellRadius + 4.0f, mix(kPaper, app.accent(), 0.5f));
    }

    // ---- Tracks ----
    for (int row = 0; row < kRows; ++row) {
        const int pad = first + row;
        const PadInfo& info = app.sounds().pad(pad);
        const PadVisual& visual = ui.pads[static_cast<size_t>(pad)];
        const Color tag = tagColor(info.tag);
        const bool selected = pad == ui.selectedPad;

        const Rect label = labelRect(row);
        const Color labelColor = info.filled ? mix(kPutty, tag, visual.flash) : kPaperDim;
        if (selected) {
            canvas.outlineRoundRect(label, 16.0f, 3.0f, kInk, labelColor);
        } else {
            canvas.roundRect(label, 16.0f, labelColor);
        }
        const int number = pad % kPadsPerBank + 1;
        canvas.text(Font::Number, kNumberSmall, std::to_string(number), label.x + 14.0f, label.centerY(),
                    info.filled ? kInkSoft : kPuttyDark);
        if (info.filled) {
            canvas.circle(label.x + 51.0f, label.centerY(), 6.0f, mix(tag, kInk, visual.flash * 0.6f));
            const std::string name = canvas.fitText(Font::Label, kTextBody, info.name, label.w - 76.0f);
            canvas.text(Font::Label, kTextBody, name, label.x + 66.0f, label.centerY(), kInk);
        }

        for (int column = 0; column < kNumSteps; ++column) {
            const Rect cell = cellRect(row, column);
            const Step step = engine.step(pattern, pad, column);
            const bool underPlayhead = column == playStep;

            if (selected && column == ui.cursorStep) {
                // The cursor: a thick ring with a hair of paper between it and the cell.
                canvas.roundRect(cell.inset(-5.0f), kCellRadius + 5.0f, kInk);
                canvas.roundRect(cell.inset(-2.0f), kCellRadius + 2.0f, kPaper);
            }

            if (!info.filled) {
                canvas.roundRect(cell, kCellRadius, kPaperDim);
                continue;
            }
            if (!step.on()) {
                canvas.roundRect(cell, kCellRadius, column % 4 == 0 ? mix(kPutty, kPuttyDark, 0.6f) : kPutty);
                continue;
            }

            // A hit: the higher the bar, the harder the hit.
            const float level = static_cast<float>(step.velocity) / 127.0f;
            const float pop = underPlayhead ? 3.0f : 0.0f;
            const Rect body = cell.inset(-pop);
            canvas.roundRect(body, kCellRadius + pop, mix(kPutty, tag, 0.3f));
            const float barHeight = std::max(2.0f * kCellRadius, body.h * (0.25f + 0.75f * level));
            canvas.roundRect({body.x, body.bottom() - barHeight, body.w, barHeight}, kCellRadius + pop,
                             underPlayhead ? mix(tag, kWhite, 0.35f) : tag);
            if (step.pitch != 0) {
                char text[8];
                std::snprintf(text, sizeof text, "%+d", static_cast<int>(step.pitch));
                canvas.text(Font::Number, kNumberSmall, text, cell.centerX(), cell.bottom() - 17.0f, kInk,
                            AlignX::Center);
            }
        }
    }
}

}  // namespace siu
