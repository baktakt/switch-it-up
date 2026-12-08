#include <algorithm>
#include <cmath>
#include <string>

#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;
using sway::kNumChords;
using sway::kNumStrings;

// The field with the reeds on the left, the chord cards under it, the controls on the right.
constexpr Rect kField = {kMargin, 120.0f, 560.0f, 396.0f};
constexpr float kFieldRadius = 28.0f;
constexpr float kReedLeft = kField.x + 52.0f;  // the first reed
constexpr float kReedSpan = kField.w - 104.0f;
constexpr float kReedBase = 458.0f;  // where the reeds stand
constexpr float kReedTall = 172.0f;  // the lowest note
constexpr float kReedShort = 88.0f;  // the highest
constexpr float kNameY = 477.0f;     // the names of the notes
constexpr float kHintY = 499.0f;     // the buttons that pluck them
constexpr float kWindowTop = 270.0f;
constexpr float kGap = 10.0f;
constexpr float kCardTop = 526.0f;
constexpr float kCardHeight = 75.0f;
constexpr float kCardWidth = (kField.w - 3.0f * kGap) / 4.0f;
constexpr float kPanelLeft = 614.0f;
constexpr float kPanelWidth = kScreenWidth - kMargin - kPanelLeft;
constexpr Rect kHold = {kPanelLeft, 120.0f, kPanelWidth, 76.0f};
constexpr float kGridTop = 206.0f;
constexpr float kControlWidth = (kPanelWidth - kGap) / 2.0f;
constexpr float kControlHeight = 71.0f;
constexpr int kColumns = 2;

constexpr float kRepeatDelay = 0.4f;
constexpr float kRepeatInterval = 0.12f;
constexpr float kTapVelocity = 0.8f;
constexpr float kStrokeVelocity = 0.7f;
constexpr int kFingerSource = 100;  // who holds a chord: the d-pad is 0..3, fingers start here

// The controls, in the order the cursor walks through them: 0 is the hold
// chip, the rest sit in rows of two. Key and scale are drift's: the two
// machines play in the same key.
enum Control : int {
    Hold = 0,
    Key,
    ScaleControl,
    Octave,
    Shape,
    ChordSound,
    ChordLevel,
    NoteSound,
    Tone,
    Arp,
    Pace,
    Echo,
    MotionControl,
    kControlCount
};
constexpr int kRows = (kControlCount - 1) / kColumns;

const char* const kCaptions[kControlCount] = {"hold",        "key",         "scale",      "octave", "chords",
                                              "chord sound", "chord level", "note sound", "tone",   "arp",
                                              "arp pace",    "echo",        "motion"};
const char* const kMotionNames[kNumMotionModes] = {"off", "on", "flip lean", "flip raise", "flip both"};

// The buttons that play, as long as zl is up.
constexpr uint32_t kPlayButtons = Button::Down | Button::Left | Button::Up | Button::Right | Button::A | Button::B |
                                  Button::X | Button::Y | Button::L | Button::R | Button::ZR;
// The d-pad in the order of the chords, and the buttons in the order of the four reeds under the hand.
constexpr const char* kChordHints[sway::kChordsPerLayer] = {"down", "left", "up", "right"};
constexpr const char* kReedHints[sway::kHandSize] = {"b", "y", "x", "a"};

int valueOf(App& app, int control) {
    const Sway& sway = app.engine().sway();
    const Drift& drift = app.engine().drift();
    switch (control) {
        case Hold: return app.swayPlayer().hold() ? 1 : 0;
        case Key: return drift.key();
        case ScaleControl: return drift.scale();
        case Octave: return sway.octave();
        case Shape: return sway.shape();
        case ChordSound: return sway.chordSound();
        case ChordLevel: return sway.chordLevel();
        case NoteSound: return sway.noteSound();
        case Tone: return sway.tone();
        case Arp: return sway.arp();
        case Pace: return sway.pace();
        case Echo: return sway.echo();
        case MotionControl: return static_cast<int>(app.ui.motionMode);
        default: return 0;
    }
}

// The controls that show a word instead of a number.
bool showsWord(int control) { return control != Octave && control != ChordLevel && control != Tone && control != Echo; }

void toggleHold(App& app) {
    SwayPlayer& player = app.swayPlayer();
    player.setHold(app.engine().sway(), !player.hold());
}

// The lists go round in a circle, the numbers stop at their ends.
void change(App& app, int control, int direction) {
    Sway& sway = app.engine().sway();
    Drift& drift = app.engine().drift();
    const int value = valueOf(app, control) + direction;
    switch (control) {
        case Hold: toggleHold(app); break;
        case Key: drift.setKey(value); break;
        case ScaleControl: drift.setScale(value); break;
        case Octave: sway.setOctave(value); break;
        case Shape: sway.setShape(value); break;
        case ChordSound: sway.setChordSound(value); break;
        case ChordLevel: sway.setChordLevel(value); break;
        case NoteSound:
            sway.setNoteSound(value);
            // Pluck one, so the choice can be heard at once.
            sway.pluck(sway.handStart() + 1, kTapVelocity);
            break;
        case Tone: sway.setTone(value); break;
        case Arp: sway.setArp(value); break;
        case Pace: sway.setPace(value); break;
        case Echo: sway.setEcho(value); break;
        case MotionControl: app.changeMotionMode(direction); break;
        default: break;
    }
}

std::string valueText(App& app, int control) {
    const int value = valueOf(app, control);
    switch (control) {
        case Key: return drift::keyName(value);
        case ScaleControl: return drift::scale(value).name;
        case Octave: return value > 0 ? "+" + std::to_string(value) : std::to_string(value);
        case Shape: return sway::shapeName(value);
        case ChordSound: return sway::chordSoundName(value);
        case NoteSound: return sway::noteSoundName(value);
        case Arp: return sway::arpName(value);
        case Pace: return sway::paceName(value);
        case MotionControl: return kMotionNames[std::max(0, std::min(kNumMotionModes - 1, value))];
        default: return std::to_string(value);
    }
}

// Reed 0 is the lowest note and stands on the left. The hand can be between two reeds.
float reedXAt(float reed) { return kReedLeft + kReedSpan * reed / static_cast<float>(kNumStrings - 1); }

// The same for the height: between two reeds it is the height of a reed that would stand there.
float reedHeightAt(float reed) {
    return kReedTall + (kReedShort - kReedTall) * reed / static_cast<float>(kNumStrings - 1);
}

float reedHeight(int reed) { return reedHeightAt(static_cast<float>(reed)); }

int reedAt(float x) {
    const float position = (x - kReedLeft) / kReedSpan * static_cast<float>(kNumStrings - 1);
    return std::max(0, std::min(kNumStrings - 1, static_cast<int>(std::lround(position))));
}

// The largest of the three label sizes in which a chord name fits.
int nameSize(Canvas& canvas, const std::string& name, float width) {
    for (int size : {kTextPad, kTextBody}) {
        if (canvas.textWidth(Font::Label, size, name) <= width) return size;
    }
    return kTextSmall;
}

// A small round key cap with a letter or an arrow on it.
void drawHint(Canvas& canvas, const char* hint, float cx, float cy, Color cap, Color mark) {
    canvas.circle(cx, cy, 13.0f, cap);
    const std::string name = hint;
    if (name == "right") {
        canvas.triangle(cx + 1.0f, cy, 13.0f, 0.0f, mark);
    } else if (name == "down") {
        canvas.triangle(cx, cy + 1.0f, 13.0f, 90.0f, mark);
    } else if (name == "left") {
        canvas.triangle(cx - 1.0f, cy, 13.0f, 180.0f, mark);
    } else if (name == "up") {
        canvas.triangle(cx, cy - 1.0f, 13.0f, 270.0f, mark);
    } else {
        canvas.text(Font::Label, kTextSmall, name, cx, cy, mark, AlignX::Center);
    }
}

}  // namespace

Rect SwayScreen::fieldRect() { return kField; }

Rect SwayScreen::chordRect(int slot) {
    const int column = slot % sway::kChordsPerLayer;
    const int row = slot / sway::kChordsPerLayer;
    return {kField.x + static_cast<float>(column) * (kCardWidth + kGap),
            kCardTop + static_cast<float>(row) * (kCardHeight + kGap), kCardWidth, kCardHeight};
}

Rect SwayScreen::controlRect(int control) {
    if (control <= Hold) return kHold;
    const int index = control - 1;
    const int column = index % kColumns;
    const int row = index / kColumns;
    return {kPanelLeft + static_cast<float>(column) * (kControlWidth + kGap),
            kGridTop + static_cast<float>(row) * (kControlHeight + kGap), kControlWidth, kControlHeight};
}

float SwayScreen::reedX(int reed) { return reedXAt(static_cast<float>(reed)); }

bool SwayScreen::claim(App& app, Touch& touch) {
    Sway& sway = app.engine().sway();
    SwayPlayer& player = app.swayPlayer();
    if (kField.contains(touch.x, touch.y)) {
        touch.zone = Zone::SwayReeds;
        touch.index = reedAt(touch.x);
        player.pluck(sway, touch.index, kTapVelocity);
        return true;
    }
    for (int slot = 0; slot < kNumChords; ++slot) {
        if (!chordRect(slot).inset(-kGap * 0.5f).contains(touch.x, touch.y)) continue;
        touch.zone = Zone::SwayChord;
        touch.index = slot;
        player.pressChord(sway, slot, kFingerSource + touch.id);
        return true;
    }
    if (kHold.inset(-4.0f).contains(touch.x, touch.y)) {
        touch.zone = Zone::SwayHold;
        app.ui.swayCursor = Hold;
        toggleHold(app);
        return true;
    }
    for (int control = Key; control < kControlCount; ++control) {
        const Rect area = controlRect(control);
        if (!area.inset(-kGap * 0.5f).contains(touch.x, touch.y)) continue;
        touch.zone = Zone::SwayControl;
        touch.index = control;
        touch.value = touch.x < area.centerX() ? -1 : 1;
        touch.timer = kRepeatDelay;
        app.ui.swayCursor = control;
        change(app, control, touch.value);
        return true;
    }
    return false;
}

void SwayScreen::update(App& app, double dt) {
    Input& input = app.input();
    UiState& ui = app.ui;
    Sway& sway = app.engine().sway();
    SwayPlayer& player = app.swayPlayer();
    // Buttons that are down when the screen gets them were pressed for something else.
    const bool arriving = app.swayTakesButtons();

    // ---- Fingers ----
    for (Touch& touch : input.touches()) {
        if (touch.began) continue;
        if (touch.zone == Zone::SwayChord) {
            // A chord card sounds for as long as the finger stays on it.
            if (touch.ended) player.releaseChord(sway, kFingerSource + touch.id);
            continue;
        }
        if (touch.ended) continue;
        if (touch.zone == Zone::SwayReeds) {
            // A stroke over the field plucks every reed the finger crosses, one after the other.
            const int reed = reedAt(touch.x);
            if (reed != touch.index) {
                const int direction = reed > touch.index ? 1 : -1;
                const int crossed = (reed - touch.index) * direction;
                const float gap = static_cast<float>(dt) * kSampleRate / static_cast<float>(crossed);
                for (int n = 1; n <= crossed; ++n) {
                    player.pluck(sway, touch.index + n * direction, kStrokeVelocity,
                                 static_cast<int>(gap * static_cast<float>(n - 1)));
                }
                touch.index = reed;
            }
        } else if (touch.zone == Zone::SwayControl) {
            touch.timer -= static_cast<float>(dt);
            while (touch.timer <= 0.0f) {
                touch.timer += kRepeatInterval;
                change(app, touch.index, touch.value);
            }
        }
    }

    // ---- Buttons ----
    // Zl turns them over to the controls. A button that went down under zl,
    // or before the screen had the buttons, plays nothing until it comes up.
    const uint32_t held = input.heldButtons();
    if (arriving) {
        borrowed_ = held & kPlayButtons;
        playing_ = 0;
    }
    if (ui.shift) borrowed_ |= held & kPlayButtons;
    borrowed_ &= held;
    const uint32_t playing = held & kPlayButtons & ~borrowed_;

    SwayPlayer::Frame frame;
    app.readHands(frame.left, frame.right);
    frame.leftX = input.leftX();
    frame.leftY = input.leftY();
    frame.rightX = input.rightX();
    frame.rightY = input.rightY();
    frame.held = playing;
    frame.pressed = playing & ~playing_;
    frame.released = playing_ & ~playing;
    frame.dt = dt;
    playing_ = playing;
    player.update(sway, frame);

    if (ui.shift) {
        if (input.stepY() != 0) {
            // Up and down walk the rows: the hold chip, then the rows of two.
            int row = ui.swayCursor == Hold ? -1 : (ui.swayCursor - 1) / kColumns;
            const int column = ui.swayCursor == Hold ? 0 : (ui.swayCursor - 1) % kColumns;
            row = std::max(-1, std::min(kRows - 1, row + input.stepY()));
            ui.swayCursor = row < 0 ? Hold : 1 + row * kColumns + column;
        }
        if (input.stepX() != 0 && ui.swayCursor != Hold) {
            const int index = ui.swayCursor - 1;
            ui.swayCursor = 1 + (index / kColumns) * kColumns + (input.stepX() > 0 ? 1 : 0);
        }
        if (input.pressed(Button::X)) change(app, ui.swayCursor, 1);
        if (input.pressed(Button::Y)) change(app, ui.swayCursor, -1);
        if (input.pressed(Button::A)) toggleHold(app);
    }
    // A click of the right stick: the way the controllers are held now is the middle.
    if (input.pressed(Button::StickR) && !ui.shift && !input.held(Button::ZR)) app.centerMotion(true);

    // A computer keyboard plucks the reeds from the lowest up.
    for (int reed = 0; reed < kNumStrings; ++reed) {
        if (input.padKeysPressed() & (1u << reed)) player.pluck(sway, reed, kTapVelocity);
    }

    // Reeds light up and swing when they ring, whoever plucked them.
    const float seconds = static_cast<float>(dt);
    for (int reed = 0; reed < kNumStrings; ++reed) {
        const uint32_t count = sway.stringTriggerCount(reed);
        if (count != seenReeds_[reed]) {
            seenReeds_[reed] = count;
            reedFlash_[reed] = 0.4f + 0.6f * sway.stringTriggerVelocity(reed);
            reedAge_[reed] = 0.0f;
        }
        reedFlash_[reed] *= std::exp(-2.6f * seconds);
        reedAge_[reed] += seconds;
    }
    // The mark around the four reeds under the hand glides after them.
    window_ += (static_cast<float>(player.handStart()) - window_) * (1.0f - std::exp(-22.0f * seconds));
}

void SwayScreen::draw(App& app) {
    Canvas& canvas = app.canvas();
    const Sway& sway = app.engine().sway();
    const Drift& drift = app.engine().drift();
    const UiState& ui = app.ui;
    const SwayPlayer& player = app.swayPlayer();
    const Color accent = app.accent();

    const int key = drift.key();
    const int octave = sway.octave();
    const sway::Chord chord = sway.chordNow();
    const bool chordHeld = sway.chordHeld();
    const float chordLevel = sway.padLevel();
    const float shimmer = player.shimmer();
    const std::string chordName = chord.name;

    float ringing = 0.0f;
    for (float flash : reedFlash_) ringing = std::max(ringing, flash);

    // ---- The field ----
    canvas.roundRect(kField, kFieldRadius, kNight);

    // The moon is the chord: a thin sickle while it is quiet, full and
    // named while a chord sounds. The left hand moves it: leaning carries
    // it along, raising lifts it.
    const float moonX = kField.x + 96.0f + (0.5f + 0.5f * player.lift()) * (kField.w - 192.0f);
    const float moonY = kField.y + 112.0f - 20.0f * player.chordBloom();
    const float moonRadius = 32.0f;
    canvas.circle(moonX, moonY, moonRadius, mix(kNightLine, kMoon, 0.35f));
    canvas.circle(moonX + 13.0f, moonY - 6.0f, moonRadius - 5.0f, kNight);
    if (chordLevel > 0.02f) {
        // The ring around it is the colour of sway while the chord holds itself.
        const Color halo = player.hold() ? accent : kMoon;
        const float full = std::min(1.0f, chordLevel * 3.0f);
        canvas.circle(moonX, moonY, moonRadius + 12.0f + 10.0f * chordLevel,
                      halo.withAlpha(static_cast<uint8_t>(40.0f * chordLevel)));
        canvas.circle(moonX, moonY, moonRadius + 6.0f, halo.withAlpha(static_cast<uint8_t>(90.0f * chordLevel)));
        const uint8_t shown = static_cast<uint8_t>(255.0f * full);
        canvas.circle(moonX, moonY, moonRadius, kMoon.withAlpha(shown));
        // The name is written on the moon. One that is too long for it is written
        // above, and the moon keeps the note the name begins with.
        const float room = 2.0f * moonRadius - 6.0f;
        if (canvas.textWidth(Font::Label, kTextSmall, chordName) <= room) {
            canvas.text(Font::Label, nameSize(canvas, chordName, room), chordName, moonX, moonY,
                        kNight.withAlpha(shown), AlignX::Center);
        } else {
            const std::string note = chordName.substr(0, chordName.size() > 1 && chordName[1] == '#' ? 2 : 1);
            canvas.text(Font::Label, nameSize(canvas, note, room), note, moonX, moonY, kNight.withAlpha(shown),
                        AlignX::Center);
            canvas.text(Font::Label, kTextSmall, chordName, moonX, moonY - moonRadius - 36.0f - 10.0f * chordLevel,
                        kMoon.withAlpha(shown), AlignX::Center);
        }
    }

    // Mist where the reeds stand: the chord, as loud as it is.
    for (int band = 2; band >= 0; --band) {
        const float breath = 0.9f + 0.1f * static_cast<float>(std::sin(ui.time * (0.9 + 0.3 * band)));
        const float height = (22.0f + 16.0f * static_cast<float>(band)) * chordLevel * breath;
        if (height < 2.0f) continue;
        const float inset = 12.0f + 26.0f * static_cast<float>(band);
        const Rect mist = {kField.x + inset, kReedBase + 5.0f - height, kField.w - 2.0f * inset, height};
        canvas.roundRect(
            mist, height * 0.5f,
            accent.withAlpha(static_cast<uint8_t>((26.0f + 12.0f * static_cast<float>(band)) * chordLevel)));
    }

    // The four reeds under the hand: one for each of b, y, x and a.
    const float windowLeft = reedXAt(window_) - 25.0f;
    const float windowRight = reedXAt(window_ + static_cast<float>(sway::kHandSize - 1)) + 25.0f;
    canvas.roundRect({windowLeft, kWindowTop, windowRight - windowLeft, kField.bottom() - 6.0f - kWindowTop}, 22.0f,
                     kWhite.withAlpha(18));

    // The reeds: tall for low notes. A plucked one lights up and swings. The
    // ones that carry the root of the chord wear its colour.
    for (int reed = 0; reed < kNumStrings; ++reed) {
        const float x = reedXAt(static_cast<float>(reed));
        const float height = reedHeight(reed);
        const float flash = reedFlash_[reed];
        const bool root = sway::stringIsRoot(chord, key, octave, reed);
        const float swing = flash * 10.0f * std::sin(reedAge_[reed] * (20.0f + 1.5f * static_cast<float>(reed))) +
                            shimmer * 3.0f * static_cast<float>(std::sin(ui.time * 34.0 + 1.9 * reed));
        const auto bent = [x, height, swing](float along, float& px, float& py) {
            px = x + swing * along * along;
            py = kReedBase - height * along;
        };
        const Color stalk = mix(kReed, kFirefly, flash * 0.85f);
        // A reed that stands still is one line, one that swings is five pieces.
        const int pieces = std::fabs(swing) < 0.3f ? 1 : 5;
        float fromX = x, fromY = kReedBase;
        for (int piece = 1; piece <= pieces; ++piece) {
            float toX = 0.0f, toY = 0.0f;
            bent(static_cast<float>(piece) / static_cast<float>(pieces), toX, toY);
            canvas.line(fromX, fromY, toX, toY, 4.0f, stalk);
            fromX = toX;
            fromY = toY;
        }
        float headLowX = 0.0f, headLowY = 0.0f, headHighX = 0.0f, headHighY = 0.0f;
        bent(1.0f - 52.0f / height, headLowX, headLowY);
        bent(1.0f - 14.0f / height, headHighX, headHighY);
        canvas.line(headLowX, headLowY, headHighX, headHighY, 13.0f, mix(root ? accent : kReedHead, kFirefly, flash));

        const int note = sway::stringNote(chord, key, octave, reed);
        canvas.text(Font::Label, kTextSmall, drift::keyName(note % 12), x, kNameY,
                    mix(root ? accent : kNightType, kFirefly, flash), AlignX::Center);
    }
    for (int i = 0; i < sway::kHandSize; ++i) {
        drawHint(canvas, kReedHints[i], reedXAt(window_ + static_cast<float>(i)), kHintY, mix(kNight, kMoon, 0.8f),
                 kNight);
    }

    // The right hand is a firefly over the reeds: leaning moves it along
    // them, raising lifts it. With r held it touches the reeds, and plucks
    // every one it passes.
    const bool strumming = player.strumming();
    const float flyX = reedXAt(player.hand());
    const float flyY = kReedBase - reedHeightAt(player.hand()) - 24.0f - 50.0f * player.noteBloom();
    const float glow = std::min(1.0f, (strumming ? 0.8f : 0.3f) + 0.5f * ringing + 0.4f * shimmer);
    if (strumming) {
        const int under = std::max(0, std::min(kNumStrings - 1, static_cast<int>(std::lround(player.hand()))));
        canvas.line(flyX, flyY, flyX, kReedBase - reedHeight(under), 2.0f, kFirefly.withAlpha(110));
    }
    canvas.circle(flyX, flyY, 12.0f + 26.0f * glow, kFirefly.withAlpha(static_cast<uint8_t>(60.0f * glow)));
    canvas.circle(flyX, flyY, 10.0f + 9.0f * glow, kFirefly.withAlpha(static_cast<uint8_t>(130.0f * glow)));
    canvas.circle(flyX, flyY, 9.0f, mix(mix(kNightLine, kFirefly, 0.7f), kFirefly, glow));
    canvas.circle(flyX - 3.0f, flyY - 1.0f, 1.8f, kNight);
    canvas.circle(flyX + 3.0f, flyY - 1.0f, 1.8f, kNight);

    if (!chordHeld && chordLevel < 0.01f && ringing < 0.02f) {
        canvas.text(Font::Label, kTextBody, "hold the d-pad for a chord", kField.centerX(), kField.y + 34.0f,
                    mix(kNightLine, kPaper, 0.6f), AlignX::Center);
        canvas.text(Font::Label, kTextSmall, "b y x a pluck the reeds. hold r and lean to strum", kField.centerX(),
                    kField.y + 66.0f, mix(kNightLine, kPaper, 0.4f), AlignX::Center);
    }

    // ---- The chord cards: the d-pad on top, the same with l below ----
    const bool second = player.secondLayer();
    for (int slot = 0; slot < kNumChords; ++slot) {
        const Rect area = chordRect(slot);
        const int row = slot / sway::kChordsPerLayer;
        const sway::Chord card = sway::chord(key, drift.scale(), sway.shape(), slot);
        const bool sounding = chordHeld && sway.chordSlot() == slot;
        const bool tuned = sway.chordSlot() == slot;  // the reeds play this chord
        const bool reachable = (row == 1) == second;  // the d-pad plays this row right now
        canvas.outlineRoundRect(area, 18.0f, sounding || player.pressedSlot() == slot ? 5.0f : 3.0f, kInk,
                                sounding ? accent : (tuned ? mix(kPaper, accent, 0.35f) : kPaper));
        const std::string name = card.name;
        canvas.text(Font::Label, nameSize(canvas, name, area.w - 16.0f), name, area.centerX(), area.y + 25.0f, kInk,
                    AlignX::Center);
        const Color cap = reachable ? kInk : mix(kPuttyDark, kInk, 0.3f);
        const float hintY = area.y + 54.0f;
        if (row == 0) {
            drawHint(canvas, kChordHints[slot], area.centerX(), hintY, cap, kPaper);
        } else {
            // The second row: l and the direction.
            canvas.roundRect({area.centerX() - 30.0f, hintY - 13.0f, 26.0f, 26.0f}, 8.0f, cap);
            canvas.text(Font::Label, kTextSmall, "l", area.centerX() - 17.0f, hintY, kPaper, AlignX::Center);
            drawHint(canvas, kChordHints[slot - sway::kChordsPerLayer], area.centerX() + 17.0f, hintY, cap, kPaper);
        }
    }

    // ---- The hold chip ----
    const bool hold = player.hold();
    const bool holdSelected = ui.swayCursor == Hold;
    canvas.outlineRoundRect(kHold, 22.0f, holdSelected ? 5.0f : 3.0f, kInk, hold ? accent : kPaper);
    const float knobX = kHold.x + 46.0f, knobY = kHold.centerY();
    canvas.circle(knobX, knobY, 24.0f, kInk);
    canvas.circle(knobX, knobY, 19.5f, hold ? kPaper : kPutty);
    canvas.circle(knobX, knobY, 7.5f + 3.5f * chordLevel, hold ? accent : kInkSoft);
    canvas.text(Font::Label, kTextTitle, hold ? "hold on" : "hold off", kHold.x + 88.0f, kHold.centerY(), kInk);
    canvas.text(Font::Label, kTextBody, std::string(drift::keyName(key)) + " " + drift::scale(drift.scale()).name,
                kHold.right() - 24.0f, kHold.centerY(), hold ? kInk : kInkSoft, AlignX::Right);

    // ---- The controls ----
    for (int control = Key; control < kControlCount; ++control) {
        const Rect area = controlRect(control);
        const bool selected = ui.swayCursor == control;
        canvas.outlineRoundRect(area, 18.0f, selected ? 5.0f : 3.0f, kInk,
                                selected ? mix(kPaper, accent, 0.35f) : kPaper);
        // Tilting does nothing without a sensor, whatever the setting says: tell.
        const char* caption = kCaptions[control];
        if (control == MotionControl && !app.motionFound()) caption = "motion: no sensor";
        canvas.text(Font::Label, kTextSmall, caption, area.centerX(), area.y + 19.0f, kInkSoft, AlignX::Center);
        const bool word = showsWord(control);
        canvas.text(word ? Font::Label : Font::Number, word ? kTextPad : kNumberBig, valueText(app, control),
                    area.centerX(), area.y + 46.0f, kInk, AlignX::Center);
        canvas.triangle(area.x + 22.0f, area.y + 44.0f, 15.0f, 180.0f, kInkSoft);
        canvas.triangle(area.right() - 22.0f, area.y + 44.0f, 15.0f, 0.0f, kInkSoft);
    }
}

}  // namespace siu
