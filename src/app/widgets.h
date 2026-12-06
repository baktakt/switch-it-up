// The pieces of the screen. Each one can claim a touch when it lands, reacts
// to its touches and buttons in update(), and draws itself.
#pragma once

#include "app/app.h"
#include "app/sound_browser.h"  // the largest piece has a header of its own

namespace siu {

// The row of chips along the top: module tabs, transport, tempo, swing,
// pattern, bank, help and the mascot.
class TopBar {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);
};

// Sixteen pads to play with fingers or buttons.
class PadsScreen {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

    // Where a pad of the current bank sits. Pad 1 (index 0) is bottom left.
    static Rect padRect(int indexInBank);
};

// The step grid: eight tracks of sixteen steps at a time.
class SequencerScreen {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

private:
    static Rect labelRect(int row);
    static Rect cellRect(int row, int column);
    static Rect pageRect();
    static bool cellAt(float x, float y, int& row, int& column);
    void toggleStep(App& app, int pad, int column);
};

// The ambient machine: a night pond where fireflies ring the notes of a
// scale over a drone, and the controls that shape it.
class DriftScreen {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

    static Rect pondRect();
    static Rect powerRect();
    static Rect controlRect(int control);  // 0 is the power chip, then the controls in rows of two

private:
    float rungFlash_[drift::kMaxRungs] = {};
    uint32_t seenRungs_[drift::kMaxRungs] = {};
};

// The mixer: a fader for each pad of the current bank, and the group faders
// for the drums, the ambient machine, the metronome and everything.
class MixerScreen {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

    // Strips 0..15 are the pads of the current bank, then one per Bus.
    static constexpr int kStripCount = kPadsPerBank + kNumBuses;
    static Rect stripRect(int strip);
    static Rect faderRect(int strip);  // the track the knob slides on

private:
    float busMeter_[kNumBuses] = {};  // follows the peaks, falls slowly
};

// The panel that lists the controls.
class HelpOverlay {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);
};

void drawMascot(Canvas& canvas, const MascotState& state, Color body, float cx, float cy);

// Small shared helpers
void drawChip(Canvas& canvas, const Rect& area, Color fill);
const char* buttonHint(int indexInBank, bool shift);  // which button plays a pad, or nullptr

}  // namespace siu
