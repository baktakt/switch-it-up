// The sound browser: the panel that puts another sound on a pad.
#pragma once

#include <string>
#include <vector>

#include "app/app.h"

namespace siu {

// A finger that rests this long on a pad, or on the name of a track, opens
// the sound browser for it. Long enough that drumming never does it by
// accident; the pad shows a bar that fills from kHoldShows on.
constexpr double kHoldToBrowse = 0.6;
constexpr double kHoldShows = 0.22;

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

}  // namespace siu
