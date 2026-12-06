// The sound browser. See the class comment in sound_browser.h.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

#include "app/sound_browser.h"
#include "app/widgets.h"
#include "core/files.h"

namespace siu {
namespace {

using namespace theme;

constexpr Rect kPanel = {64.0f, 26.0f, 1152.0f, 668.0f};
constexpr float kCategoryX = 96.0f;
constexpr float kCategoryTop = 132.0f;
constexpr float kCategoryWidth = 132.0f;
constexpr float kCategoryHeight = 50.0f;
constexpr float kCategoryGap = 8.0f;
constexpr int kCategoryRows = 8;
constexpr int kMaxCategories = 2 * kCategoryRows;
constexpr int kFixedCategories = 3;  // your card and the two kits are always there

constexpr Rect kList = {392.0f, 132.0f, 776.0f, 464.0f};
constexpr float kRowHeight = 58.0f;
constexpr int kVisibleRows = 8;

constexpr Rect kCancel = {804.0f, 614.0f, 180.0f, 62.0f};
constexpr Rect kKeep = {1004.0f, 614.0f, 180.0f, 62.0f};

constexpr float kDragThreshold = 14.0f;

std::string seconds(int millis) {
    const int tenths = std::max(1, (millis + 50) / 100);
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " s";
}

// "CC-BY-4.0" becomes "cc-by": the short name people know.
std::string shortLicense(const std::string& license) {
    if (license == "CC0-1.0") return "cc0";
    if (license == "CC-BY-4.0") return "cc-by";
    std::string lowered;
    for (char c : license) lowered += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lowered;
}

// The folder of the library that holds sounds like the one on the pad.
const char* folderFor(SoundTag tag) {
    switch (tag) {
        case SoundTag::Kick: return "kicks";
        case SoundTag::Snare: return "snares";
        case SoundTag::Hat: return "hats";
        case SoundTag::Perc: return "percussion";
        case SoundTag::Tone: return "tones";
        case SoundTag::Voice: return "voices";
        case SoundTag::User:
        case SoundTag::None: break;
    }
    return "";
}

// "sounds/kicks/808.wav" is in "kicks".
std::string folderOf(const std::string& libraryPath) {
    const size_t first = libraryPath.find('/') + 1;
    return libraryPath.substr(first, libraryPath.find('/', first) - first);
}

// What a pad plays when the player never chose anything, as a source, so the
// kit lists can show it. Pads of banks C and D have no such source.
PadSource builtInSource(int pad) {
    PadSource source;
    if (pad / kPadsPerBank < 2) {
        source.kind = PadSourceKind::Kit;
        source.kit = pad / kPadsPerBank;
        source.sound = pad % kPadsPerBank;
    }
    return source;
}

}  // namespace

Rect SoundBrowser::categoryRect(int index) {
    const int column = index / kCategoryRows;
    const int row = index % kCategoryRows;
    return {kCategoryX + static_cast<float>(column) * (kCategoryWidth + kCategoryGap),
            kCategoryTop + static_cast<float>(row) * (kCategoryHeight + kCategoryGap), kCategoryWidth, kCategoryHeight};
}

Rect SoundBrowser::rowRect(int visibleRow) {
    return {kList.x, kList.y + static_cast<float>(visibleRow) * kRowHeight, kList.w, kRowHeight - 6.0f};
}

Rect SoundBrowser::keepRect() { return kKeep; }

void SoundBrowser::open(App& app, int pad) {
    if (pad < 0 || pad >= kNumPads) return;
    open_ = true;
    pad_ = pad;
    snapshot_ = app.sounds().snapshot(app.engine(), pad);
    applied_ = snapshot_.source.kind == PadSourceKind::Default ? builtInSource(pad) : snapshot_.source;
    changed_ = false;
    moved_ = false;
    waitingTicket_ = 0;
    message_.clear();
    messageTime_ = 0.0f;
    app.library().refreshIndex();

    // The files on the card can change between visits: look every time.
    cardFiles_.clear();
    for (const std::string& path : listWavFiles(app.library().samplesDir())) {
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (isSafeCardName(name)) cardFiles_.push_back(name);
    }

    category_ = -1;
    rebuildCategories(app);
    category_ = startCategory(app);
    cursor_ = 0;
    scroll_ = 0.0f;
    rebuildEntries(app);
    placeCursorOnPadSound();
}

// Where the panel opens: on the sound the pad has, or, when the player never
// chose one, on the folder of the library with sounds of the same kind.
int SoundBrowser::startCategory(App& app) const {
    (void)app;
    std::string wanted;
    const PadSource& source = snapshot_.source;
    const bool haveLibrary = !categories_.empty() && categories_[0].kind == Category::Library;
    if (source.kind == PadSourceKind::Library) {
        wanted = folderOf(source.path);
    } else if (source.kind == PadSourceKind::Card) {
        wanted = "card";
    } else if (source.kind == PadSourceKind::Kit) {
        wanted = source.kit == 0 ? "kit0" : "kit1";
    } else if (haveLibrary) {
        wanted = folderFor(snapshot_.info.tag);
    } else {
        const int bank = pad_ / kPadsPerBank;
        wanted = bank == 0 ? "kit0" : (bank == 1 ? "kit1" : "card");
    }
    for (size_t i = 0; i < categories_.size(); ++i) {
        if (categories_[i].key == wanted) return static_cast<int>(i);
    }
    return 0;
}

void SoundBrowser::placeCursorOnPadSound() {
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (applied_.kind != PadSourceKind::Default && entries_[i].source == applied_) cursor_ = static_cast<int>(i);
    }
    scrollToCursor();
}

void SoundBrowser::rebuildCategories(App& app) {
    const std::string current = category_ >= 0 && category_ < static_cast<int>(categories_.size())
                                    ? categories_[static_cast<size_t>(category_)].key
                                    : std::string();
    categories_.clear();
    for (const std::string& name : libraryCategories(app.library().sounds())) {
        if (static_cast<int>(categories_.size()) >= kMaxCategories - kFixedCategories) break;
        categories_.push_back({Category::Library, name, name});
    }
    categories_.push_back({Category::Card, "card", "your card"});
    categories_.push_back({Category::Kit, "kit0", app.sounds().bankName(0)});
    categories_.push_back({Category::Kit, "kit1", app.sounds().bankName(1)});
    category_ = 0;
    for (size_t i = 0; i < categories_.size(); ++i) {
        if (categories_[i].key == current) category_ = static_cast<int>(i);
    }
    seenSounds_ = app.library().sounds().size();
    seenState_ = app.library().indexState();
}

void SoundBrowser::selectCategory(App& app, int index) {
    const int count = static_cast<int>(categories_.size());
    index = ((index % count) + count) % count;
    if (index != category_) {
        cursor_ = 0;
        scroll_ = 0.0f;
    }
    category_ = index;
    rebuildEntries(app);
    placeCursorOnPadSound();
}

void SoundBrowser::rebuildEntries(App& app) {
    entries_.clear();
    const Category& category = categories_[static_cast<size_t>(category_)];
    if (category.kind == Category::Library) {
        for (const LibrarySound& sound : app.library().sounds()) {
            if (sound.category != category.key) continue;
            Entry entry;
            entry.label = sound.name;
            if (!sound.author.empty()) entry.detail = sound.author + "   ";
            if (!sound.license.empty()) entry.detail += shortLicense(sound.license) + "   ";
            entry.detail += seconds(sound.millis);
            entry.source.kind = PadSourceKind::Library;
            entry.source.path = sound.path;
            entry.tag = tagForCategory(sound.category);
            entry.bytes = sound.bytes;
            entries_.push_back(entry);
        }
    } else if (category.kind == Category::Card) {
        for (const std::string& name : cardFiles_) {
            Entry entry;
            entry.label = tidySoundName(fileStem(name));
            entry.detail = "your file";
            entry.source.kind = PadSourceKind::Card;
            entry.source.path = name;
            entry.tag = SoundTag::User;
            entries_.push_back(entry);
        }
    } else {
        const int kitIndex = category.key == "kit0" ? 0 : 1;
        const Kit& kit = app.sounds().kit(kitIndex);
        for (size_t i = 0; i < kit.sounds.size(); ++i) {
            Entry entry;
            entry.label = kit.sounds[i].sample.name;
            entry.detail = "built in";
            entry.source.kind = PadSourceKind::Kit;
            entry.source.kit = kitIndex;
            entry.source.sound = static_cast<int>(i);
            entry.tag = kit.sounds[i].tag;
            entries_.push_back(entry);
        }
    }
    cursor_ = std::max(0, std::min(cursor_, static_cast<int>(entries_.size()) - 1));
    clampScroll();
}

int SoundBrowser::firstVisibleRow() const { return static_cast<int>(std::lround(scroll_ / kRowHeight)); }

void SoundBrowser::scrollToCursor() {
    const float top = static_cast<float>(cursor_) * kRowHeight;
    if (top < scroll_) scroll_ = top;
    if (top + kRowHeight > scroll_ + kList.h) scroll_ = top + kRowHeight - kList.h;
    clampScroll();
}

void SoundBrowser::clampScroll() {
    const float most = std::max(0.0f, static_cast<float>(entries_.size()) * kRowHeight - kList.h);
    scroll_ = std::max(0.0f, std::min(scroll_, most));
}

void SoundBrowser::say(const std::string& message) {
    // Some messages come from the network library, in its own capitals. The screen speaks lowercase.
    message_ = message;
    for (char& c : message_) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    messageTime_ = 5.0f;
}

// Puts a sound on the pad and plays it. A sound that is not in memory yet is
// asked for first: it lands in loaded().
void SoundBrowser::tryEntry(App& app, int index) {
    if (index < 0 || index >= static_cast<int>(entries_.size())) return;
    cursor_ = index;
    moved_ = true;
    scrollToCursor();
    const Entry& entry = entries_[static_cast<size_t>(index)];

    if (app.sounds().applySource(app.engine(), pad_, entry.source)) {
        applied_ = entry.source;
        changed_ = true;
        waitingTicket_ = 0;
        messageTime_ = 0.0f;
        app.engine().triggerPad(pad_, 0.9f);
        return;
    }
    waitingDownload_ =
        entry.source.kind == PadSourceKind::Library && !app.library().downloaded(entry.source.path, entry.bytes);
    waitingTicket_ = app.library().request(pad_, entry.source, true);
    waitingSource_ = entry.source;
    waitingLabel_ = entry.label;
    messageTime_ = 0.0f;
}

void SoundBrowser::loaded(App& app, int ticket, bool ok, const std::string& error) {
    if (!open_ || ticket != waitingTicket_) return;  // the player moved on to another sound
    waitingTicket_ = 0;
    if (!ok || !app.sounds().applySource(app.engine(), pad_, waitingSource_)) {
        say(waitingLabel_ + ": " + (error.empty() ? "could not load it" : error));
        return;
    }
    applied_ = waitingSource_;
    changed_ = true;
    app.engine().triggerPad(pad_, 0.9f);
}

void SoundBrowser::padRestored(App& app, const PadSource& source) {
    // Cancel must now lead back to the saved sound, not to what the pad played while it loaded.
    SoundBank& bank = app.sounds();
    const SoundBank::PadSnapshot current = bank.snapshot(app.engine(), pad_);
    if (!bank.applySource(app.engine(), pad_, source)) return;
    snapshot_ = bank.snapshot(app.engine(), pad_);
    if (changed_) {
        bank.restore(app.engine(), current);
    } else {
        applied_ = source;
    }
}

void SoundBrowser::keep(App& app) {
    if (changed_) {
        // The pad's own kit sound needs no line in the file.
        const PadSource choice = applied_ == builtInSource(pad_) ? PadSource{} : applied_;
        app.sounds().sources()[static_cast<size_t>(pad_)] = choice;
        if (app.savePadSounds()) {
            app.toast("pad " + std::to_string(pad_ % kPadsPerBank + 1) + " plays " + app.sounds().pad(pad_).name, 1.8f);
        } else {
            app.toast("could not save to the sd card", 3.5f);
        }
    }
    open_ = false;
}

void SoundBrowser::cancel(App& app) {
    if (changed_) app.sounds().restore(app.engine(), snapshot_);
    open_ = false;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

bool SoundBrowser::claim(App& app, Touch& touch) {
    (void)app;
    touch.zone = Zone::Blocked;  // the panel is modal: nothing under it reacts
    if (kKeep.contains(touch.x, touch.y)) {
        touch.zone = Zone::BrowserKeep;
    } else if (kCancel.contains(touch.x, touch.y)) {
        touch.zone = Zone::BrowserCancel;
    } else if (kList.contains(touch.x, touch.y)) {
        touch.zone = Zone::BrowserList;
        touch.timer = scroll_;  // where the list was when the finger landed
    } else {
        for (int i = 0; i < static_cast<int>(categories_.size()); ++i) {
            if (!categoryRect(i).contains(touch.x, touch.y)) continue;
            touch.zone = Zone::BrowserCategory;
            touch.index = i;
        }
    }
    return true;
}

void SoundBrowser::update(App& app, double dt) {
    messageTime_ = std::max(0.0f, messageTime_ - static_cast<float>(dt));

    // The list of the library arrived or changed while the panel is open.
    if (app.library().sounds().size() != seenSounds_ || app.library().indexState() != seenState_) {
        rebuildCategories(app);
        if (!moved_) category_ = startCategory(app);
        rebuildEntries(app);
        if (!moved_) placeCursorOnPadSound();
    }

    Input& input = app.input();
    if (input.pressed(Button::B)) {
        cancel(app);
        return;
    }
    if (input.pressed(Button::X)) {
        keep(app);
        return;
    }
    if (input.pressed(Button::A)) tryEntry(app, cursor_);

    int turn = input.stepX();
    if (input.pressed(Button::L)) turn = -1;
    if (input.pressed(Button::R)) turn = 1;
    if (turn != 0) {
        moved_ = true;
        selectCategory(app, category_ + turn);
    }
    if (input.stepY() != 0 && !entries_.empty()) {
        moved_ = true;
        const int jump = app.ui.shift ? kVisibleRows : 1;  // zl turns a whole page
        cursor_ = std::max(0, std::min(cursor_ + input.stepY() * jump, static_cast<int>(entries_.size()) - 1));
        scrollToCursor();
    }

    for (Touch& touch : input.touches()) {
        if (touch.began) continue;
        if (touch.zone == Zone::BrowserList) {
            if (std::fabs(touch.y - touch.startY) > kDragThreshold) touch.dragged = true;
            if (touch.dragged) {
                scroll_ = touch.timer + (touch.startY - touch.y);
                clampScroll();
            }
            if (touch.ended && touch.dragged) {
                scroll_ = static_cast<float>(firstVisibleRow()) * kRowHeight;  // come to rest on a whole row
                clampScroll();
            }
            if (touch.ended && !touch.dragged) {
                const int row = firstVisibleRow() + static_cast<int>((touch.y - kList.y) / kRowHeight);
                tryEntry(app, row);
            }
        }
        if (!touch.ended) continue;
        if (touch.zone == Zone::BrowserCategory && categoryRect(touch.index).contains(touch.x, touch.y)) {
            moved_ = true;
            selectCategory(app, touch.index);
        }
        if (touch.zone == Zone::BrowserKeep && kKeep.contains(touch.x, touch.y)) {
            keep(app);
            return;
        }
        if (touch.zone == Zone::BrowserCancel && kCancel.contains(touch.x, touch.y)) {
            cancel(app);
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

std::string SoundBrowser::status(App& app) const {
    if (waitingTicket_ != 0) return (waitingDownload_ ? "downloading " : "loading ") + waitingLabel_ + "...";
    if (messageTime_ > 0.0f) return message_;

    const IndexState state = app.library().indexState();
    const bool haveLibrary = categories_[0].kind == Category::Library;
    if (!haveLibrary) {
        if (state == IndexState::Loading) return "getting the list of free sounds...";
        if (!app.library().networkEnabled()) return "no network in this build: these sounds always work";
        return "could not reach the sound library: these sounds always work";
    }
    const Category& category = categories_[static_cast<size_t>(category_)];
    if (category.kind == Category::Card) return "the wav files in your samples folder";
    if (category.kind == Category::Kit) return "the sounds the app makes itself";
    if (state == IndexState::Loading) return "looking for new sounds...";
    if (state == IndexState::Fresh) {
        return std::to_string(app.library().sounds().size()) + " free sounds. dot: on your card. ring: online";
    }
    return "offline: sounds with a dot are on your card";
}

void SoundBrowser::draw(App& app) {
    Canvas& canvas = app.canvas();
    const Color accent = app.accent();
    canvas.rect({0.0f, 0.0f, kScreenWidth, kScreenHeight}, kInk.withAlpha(150));
    canvas.outlineRoundRect(kPanel, 30.0f, 4.0f, kInk, kPaper);

    // Which pad, and what is on it right now.
    const float titleY = kPanel.y + 46.0f;
    const std::string title = std::string("pad ") + std::to_string(pad_ % kPadsPerBank + 1) + " of bank " +
                              static_cast<char>('a' + pad_ / kPadsPerBank);
    const float titleWidth = canvas.text(Font::Label, kTextTitle, title, kCategoryX, titleY, kInk);
    const PadInfo& info = app.sounds().pad(pad_);
    const float pillX = kCategoryX + titleWidth + 22.0f;
    const std::string current = canvas.fitText(Font::Label, kTextBody, info.filled ? info.name : "empty", 300.0f);
    const float pillWidth = canvas.textWidth(Font::Label, kTextBody, current) + 44.0f;
    const float flash = app.ui.pads[static_cast<size_t>(pad_)].flash;
    canvas.roundRect({pillX, titleY - 23.0f, pillWidth, 46.0f}, 23.0f,
                     info.filled ? mix(tagColor(info.tag), kWhite, flash * 0.6f) : kPutty);
    canvas.text(Font::Label, kTextBody, current, pillX + 22.0f, titleY, kInk);
    canvas.text(Font::Label, kTextSmall, "a: try   x: keep   b: cancel   l r: kind", kPanel.right() - 32.0f, titleY,
                kInkSoft, AlignX::Right);
    canvas.rect({kPanel.x + 4.0f, kPanel.y + 88.0f, kPanel.w - 8.0f, 3.0f}, kPutty);

    // The kinds of sound.
    for (int i = 0; i < static_cast<int>(categories_.size()) && i < kMaxCategories; ++i) {
        const Rect area = categoryRect(i);
        const Category& category = categories_[static_cast<size_t>(i)];
        const bool active = i == category_;
        Color fill = kPaper;
        if (active) fill = category.kind == Category::Library ? tagColor(tagForCategory(category.key)) : accent;
        canvas.outlineRoundRect(area, 16.0f, active ? 3.0f : 2.0f, active ? kInk : kPuttyDark, fill);
        const std::string label = canvas.fitText(Font::Label, kTextSmall, category.label, area.w - 14.0f);
        canvas.text(Font::Label, kTextSmall, label, area.centerX(), area.centerY(), kInk, AlignX::Center);
    }

    // The sounds of that kind.
    const Category& shown = categories_[static_cast<size_t>(category_)];
    if (entries_.empty()) {
        const char* line =
            shown.kind == Category::Card ? "no wav files in your samples folder yet" : "nothing here yet";
        canvas.text(Font::Label, kTextBody, line, kList.centerX(), kList.y + 90.0f, kInkSoft, AlignX::Center);
    }
    const int first = firstVisibleRow();
    const float pulse = 0.5f + 0.5f * static_cast<float>(std::sin(app.ui.time * 9.0));
    for (int visible = 0; visible < kVisibleRows; ++visible) {
        const int index = first + visible;
        if (index >= static_cast<int>(entries_.size())) break;
        const Entry& entry = entries_[static_cast<size_t>(index)];
        const Rect row = rowRect(visible);
        const bool onPad = applied_.kind != PadSourceKind::Default && entry.source == applied_;
        const bool waiting = waitingTicket_ != 0 && entry.source == waitingSource_;
        const Color fill = onPad ? mix(kPaper, tagColor(entry.tag), 0.6f) : kPaperDim;
        if (index == cursor_) {
            canvas.outlineRoundRect(row, 16.0f, 3.0f, kInk, fill);
        } else {
            canvas.roundRect(row, 16.0f, fill);
        }
        canvas.circle(row.x + 28.0f, row.centerY(), 8.0f, tagColor(entry.tag));
        const std::string label = canvas.fitText(Font::Label, kTextBody, entry.label, 320.0f);
        canvas.text(Font::Label, kTextBody, label, row.x + 50.0f, row.centerY(), kInk);
        const std::string detail = canvas.fitText(Font::Label, kTextSmall, entry.detail, 320.0f);
        canvas.text(Font::Label, kTextSmall, detail, row.right() - 58.0f, row.centerY(), kInkSoft, AlignX::Right);

        // Dot: on the card. Ring: still online. Pulsing: on its way.
        const float dotX = row.right() - 30.0f;
        if (waiting) {
            canvas.circle(dotX, row.centerY(), 6.0f + 4.0f * pulse, accent);
        } else if (entry.source.kind == PadSourceKind::Library) {
            if (app.library().downloaded(entry.source.path, entry.bytes)) {
                canvas.circle(dotX, row.centerY(), 8.0f, kInk);
            } else {
                canvas.circle(dotX, row.centerY(), 9.0f, kInkSoft);
                canvas.circle(dotX, row.centerY(), 6.0f, fill);
            }
        }
    }
    // A bar on the right shows where you are in a long list.
    const float total = static_cast<float>(entries_.size()) * kRowHeight;
    if (total > kList.h) {
        const float track = kList.h - 6.0f;
        const float barHeight = std::max(40.0f, track * kList.h / total);
        const float progress = static_cast<float>(first) * kRowHeight / (total - kList.h);
        canvas.roundRect(
            {kList.right() + 10.0f, kList.y + (track - barHeight) * std::min(1.0f, progress), 6.0f, barHeight}, 3.0f,
            kPuttyDark);
    }

    // What is going on, then cancel and keep.
    const std::string line = canvas.fitText(Font::Label, kTextSmall, status(app), kCancel.x - kCategoryX - 24.0f);
    canvas.text(Font::Label, kTextSmall, line, kCategoryX, kCancel.centerY(), kInkSoft);
    drawChip(canvas, kCancel, kPaper);
    canvas.text(Font::Label, kTextBody, "cancel", kCancel.centerX(), kCancel.centerY(), kInk, AlignX::Center);
    drawChip(canvas, kKeep, changed_ ? accent : kPaper);
    canvas.text(Font::Label, kTextBody, "keep", kKeep.centerX(), kKeep.centerY(), kInk, AlignX::Center);
}

}  // namespace siu
