// The pieces of the screen. Each one can claim a touch when it lands, reacts
// to its touches and buttons in update(), and draws itself.
#pragma once

#include "app/app.h"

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

// The panel that lists the controls.
class HelpOverlay {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);
};

// The sound browser: a panel over any screen that puts another sound on a
// pad. It lists the free sounds of the library online, the WAV files on the
// card and the built-in kits. A sound you try goes on the pad right away, so
// you hear it in the beat. Keep saves the choice, cancel puts the old sound
// back.
class SoundBrowser {
public:
    void open(App& app, int pad);
    bool isOpen() const { return open_; }
    int pad() const { return pad_; }

    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

    // A sound the browser asked the library for has arrived, or failed.
    void loaded(App& app, int ticket, bool ok, const std::string& error);
    // The pad's saved sound finished loading while the panel was open on it.
    void padRestored(App& app, const PadSource& source);

    static Rect rowRect(int visibleRow);  // the rows of the list, top to bottom
    static Rect categoryRect(int index);  // the kinds of sound on the left
    static Rect keepRect();

private:
    struct Category {
        enum Kind { Library, Card, Kit } kind = Library;
        std::string key;  // the folder in the library, "card", "kit0" or "kit1"
        std::string label;
    };
    struct Entry {
        std::string label;
        std::string detail;  // author, license and length
        PadSource source;
        SoundTag tag = SoundTag::None;
        size_t bytes = 0;  // library sounds: the size the list promises
    };

    void rebuildCategories(App& app);
    void rebuildEntries(App& app);
    void selectCategory(App& app, int index);
    int startCategory(App& app) const;
    void placeCursorOnPadSound();
    void tryEntry(App& app, int index);
    void keep(App& app);
    void cancel(App& app);
    void say(const std::string& message);
    void scrollToCursor();
    void clampScroll();
    int firstVisibleRow() const;
    std::string status(App& app) const;

    bool open_ = false;
    int pad_ = 0;
    SoundBank::PadSnapshot snapshot_;  // what the pad played when the panel opened
    PadSource applied_;                // what is on the pad right now
    bool changed_ = false;
    bool moved_ = false;  // the player picked a kind or a sound: do not jump elsewhere

    std::vector<Category> categories_;
    std::vector<Entry> entries_;
    std::vector<std::string> cardFiles_;
    int category_ = 0;
    int cursor_ = 0;
    float scroll_ = 0.0f;  // in pixels, shown rounded to whole rows

    int waitingTicket_ = 0;  // 0 when nothing is on its way
    PadSource waitingSource_;
    std::string waitingLabel_;
    bool waitingDownload_ = false;
    std::string message_;
    float messageTime_ = 0.0f;

    size_t seenSounds_ = 0;
    IndexState seenState_ = IndexState::None;
};

void drawMascot(Canvas& canvas, const MascotState& state, Color body, float cx, float cy);

// A finger that rests this long on a pad, or on the name of a track, opens
// the sound browser for it. Long enough that drumming never does it by
// accident; the pad shows a bar that fills from kHoldShows on.
constexpr double kHoldToBrowse = 0.6;
constexpr double kHoldShows = 0.22;

// Small shared helpers
void drawChip(Canvas& canvas, const Rect& area, Color fill);
const char* buttonHint(int indexInBank, bool shift);  // which button plays a pad, or nullptr

}  // namespace siu
