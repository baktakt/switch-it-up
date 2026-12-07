#include <algorithm>
#include <cmath>
#include <string>

#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

// Two rows of eight pad strips on the left, the tall group strips on the right.
constexpr float kTop = 120.0f;
constexpr float kBottom = 686.0f;
constexpr float kPadGap = 8.0f;
constexpr float kPadArea = 712.0f;
constexpr float kPadWidth = (kPadArea - 7.0f * kPadGap) / 8.0f;
constexpr float kRowGap = 12.0f;
constexpr float kPadHeight = (kBottom - kTop - kRowGap) / 2.0f;
constexpr float kBusLeft = kMargin + kPadArea + 20.0f;
constexpr float kBusGap = 10.0f;
constexpr float kBusWidth =
    (kScreenWidth - kMargin - kBusLeft - static_cast<float>(kNumBuses - 1) * kBusGap) / static_cast<float>(kNumBuses);
constexpr float kNameHeight = 68.0f;  // the top of a pad strip: a tap there plays the pad
constexpr float kStripRadius = 18.0f;
constexpr float kKnobWidth = 48.0f;
constexpr float kKnobHeight = 28.0f;
constexpr float kPlayVelocity = 0.9f;

const char* const kBusNames[kNumBuses] = {"drums", "drift", "sway", "click", "main"};
const Color kBusColors[kNumBuses] = {kTomato, kPink, kLime, kSky, kMint};

bool isBus(int strip) { return strip >= kPadsPerBank; }
Bus busOf(int strip) { return static_cast<Bus>(strip - kPadsPerBank); }

int selectedStrip(const UiState& ui) {
    return ui.mixerBus >= 0 ? kPadsPerBank + ui.mixerBus : ui.selectedPad % kPadsPerBank;
}

void selectStrip(App& app, int strip) {
    if (isBus(strip)) {
        app.ui.mixerBus = strip - kPadsPerBank;
    } else {
        app.ui.mixerBus = -1;
        app.selectPad(app.ui.bank * kPadsPerBank + strip);
    }
}

int levelOf(App& app, int strip) {
    Engine& engine = app.engine();
    return isBus(strip) ? engine.busLevel(busOf(strip)) : engine.padLevel(app.ui.bank * kPadsPerBank + strip);
}

void setLevel(App& app, int strip, int level) {
    Engine& engine = app.engine();
    if (isBus(strip)) {
        engine.setBusLevel(busOf(strip), level);
    } else {
        engine.setPadLevel(app.ui.bank * kPadsPerBank + strip, level);
    }
}

// Where the knob sits for a level, and the other way round.
float knobY(const Rect& track, int level) {
    return track.bottom() - track.h * static_cast<float>(level) / static_cast<float>(kMaxMixLevel);
}

int levelAt(const Rect& track, float y) {
    const float position = (track.bottom() - y) / track.h * static_cast<float>(kMaxMixLevel);
    return std::max(0, std::min(kMaxMixLevel, static_cast<int>(std::lround(position))));
}

// A on a strip: hear what it controls.
void activate(App& app, int strip) {
    if (isBus(strip) && busOf(strip) == Bus::Drift) {
        app.toggleDrone();
    } else if (isBus(strip) && busOf(strip) == Bus::Sway) {
        // A strum over the four reeds in the middle, to set its level by.
        Sway& sway = app.engine().sway();
        for (int i = 0; i < sway::kHandSize; ++i) sway.pluck(3 + i, 0.8f, i * kSampleRate / 40);
    } else if (isBus(strip) && busOf(strip) == Bus::Click) {
        app.toggleMetronome();
    } else {
        app.hitPad(app.ui.selectedPad, kPlayVelocity);
    }
}

void drawFader(Canvas& canvas, const Rect& track, int level, Color color, bool lit) {
    const float cx = track.centerX();
    const float y = knobY(track, level);
    canvas.roundRect(track, track.w * 0.5f, kPutty);
    if (level > 0) {
        canvas.roundRect({track.x, y, track.w, track.bottom() - y}, track.w * 0.5f, lit ? color : kPuttyDark);
    }
    // A tick where the fader plays a sound as it is.
    const float unity = knobY(track, kUnityMixLevel);
    canvas.line(track.x - 14.0f, unity, track.x - 4.0f, unity, 3.0f, kInkSoft);
    canvas.line(track.right() + 4.0f, unity, track.right() + 14.0f, unity, 3.0f, kInkSoft);

    const Rect knob = {cx - kKnobWidth * 0.5f, y - kKnobHeight * 0.5f, kKnobWidth, kKnobHeight};
    canvas.outlineRoundRect(knob, 10.0f, 3.0f, kInk, kPaper);
    canvas.line(knob.x + 12.0f, y, knob.right() - 12.0f, y, 3.0f, kInk);
}

// A peak level as a share of the meter: -48 dB at the bottom, 0 dB at the top.
float meterHeight(float peak) {
    if (peak <= 0.0f) return 0.0f;
    const float db = 20.0f * std::log10(peak);
    return std::max(0.0f, std::min(1.0f, (db + 48.0f) / 48.0f));
}

}  // namespace

Rect MixerScreen::stripRect(int strip) {
    if (isBus(strip)) {
        const int bus = strip - kPadsPerBank;
        return {kBusLeft + static_cast<float>(bus) * (kBusWidth + kBusGap), kTop, kBusWidth, kBottom - kTop};
    }
    const int column = strip % 8;
    const int row = strip / 8;  // pads 1-8 on top, 9-16 below
    return {kMargin + static_cast<float>(column) * (kPadWidth + kPadGap),
            kTop + static_cast<float>(row) * (kPadHeight + kRowGap), kPadWidth, kPadHeight};
}

Rect MixerScreen::faderRect(int strip) {
    const Rect area = stripRect(strip);
    const float top = area.y + (isBus(strip) ? 104.0f : kNameHeight + 20.0f);
    const float bottom = area.bottom() - (isBus(strip) ? 66.0f : 52.0f);
    return {area.centerX() - 6.0f, top, 12.0f, bottom - top};
}

bool MixerScreen::claim(App& app, Touch& touch) {
    for (int strip = 0; strip < kStripCount; ++strip) {
        const Rect area = stripRect(strip);
        if (!area.inset(-5.0f).contains(touch.x, touch.y)) continue;
        touch.index = strip;
        selectStrip(app, strip);
        if (!isBus(strip) && touch.y < area.y + kNameHeight) {
            touch.zone = Zone::MixerName;
            app.hitPad(app.ui.selectedPad, kPlayVelocity);
        } else {
            touch.zone = Zone::MixerFader;
            setLevel(app, strip, levelAt(faderRect(strip), touch.y));
        }
        return true;
    }
    return false;
}

void MixerScreen::update(App& app, double dt) {
    Input& input = app.input();
    UiState& ui = app.ui;
    Engine& engine = app.engine();

    // ---- Fingers: a fader follows the finger that holds it ----
    for (Touch& touch : input.touches()) {
        if (touch.began || touch.zone != Zone::MixerFader) continue;
        setLevel(app, touch.index, levelAt(faderRect(touch.index), touch.y));
    }

    // ---- Buttons ----
    if (!ui.shift) {
        const int strip = selectedStrip(ui);
        if (input.stepX() != 0) selectStrip(app, std::max(0, std::min(kStripCount - 1, strip + input.stepX())));
        const int current = selectedStrip(ui);
        int change = -input.stepY();  // up is louder
        if (input.pressed(Button::X)) ++change;
        if (input.pressed(Button::Y)) --change;
        if (change != 0) setLevel(app, current, levelOf(app, current) + change);
        if (input.pressed(Button::A)) activate(app, current);
    }

    // A computer keyboard plays the pads, to hear the balance.
    for (int i = 0; i < kPadsPerBank; ++i) {
        if (input.padKeysPressed() & (1u << i)) app.hitPad(ui.bank * kPadsPerBank + i, kPlayVelocity);
    }

    // Meters jump up with the sound and fall back slowly.
    const float fall = std::exp(-2.5f * static_cast<float>(dt));
    for (int bus = 0; bus < kNumBuses; ++bus) {
        busMeter_[bus] = std::max(engine.busPeak(static_cast<Bus>(bus)), busMeter_[bus] * fall);
    }
}

void MixerScreen::draw(App& app) {
    Canvas& canvas = app.canvas();
    Engine& engine = app.engine();
    const UiState& ui = app.ui;
    const Color accent = app.accent();
    const int selected = selectedStrip(ui);

    // ---- Pad strips ----
    for (int strip = 0; strip < kPadsPerBank; ++strip) {
        const Rect area = stripRect(strip);
        const int pad = ui.bank * kPadsPerBank + strip;
        const PadInfo& info = app.sounds().pad(pad);
        const int level = engine.padLevel(pad);
        const bool isSelected = strip == selected;
        const Color color = theme::tagColor(info.tag);
        const float flash = ui.pads[static_cast<size_t>(pad)].flash * mixGain(level);

        Color fill = isSelected ? mix(kPaper, accent, 0.35f) : kPaper;
        fill = mix(fill, color, flash * 0.6f);
        canvas.outlineRoundRect(area, kStripRadius, isSelected ? 5.0f : 3.0f, kInk, fill);

        const std::string number = std::string(1, static_cast<char>('a' + ui.bank)) + std::to_string(strip + 1);
        canvas.text(Font::Label, kTextSmall, number, area.centerX(), area.y + 22.0f, kInkSoft, AlignX::Center);
        const std::string name =
            info.filled ? canvas.fitText(Font::Label, kTextSmall, info.name, area.w - 14.0f) : std::string("empty");
        canvas.text(Font::Label, kTextSmall, name, area.centerX(), area.y + 48.0f, info.filled ? kInk : kInkSoft,
                    AlignX::Center);

        drawFader(canvas, faderRect(strip), level, color, info.filled);
        canvas.text(Font::Number, kNumberSmall, std::to_string(level), area.centerX(), area.bottom() - 26.0f,
                    level == 0 ? kInkSoft : kInk, AlignX::Center);
    }

    // ---- Group strips ----
    for (int bus = 0; bus < kNumBuses; ++bus) {
        const int strip = kPadsPerBank + bus;
        const Rect area = stripRect(strip);
        const Rect track = faderRect(strip);
        const bool isSelected = strip == selected;
        const int level = engine.busLevel(static_cast<Bus>(bus));
        const Color color = kBusColors[bus];

        canvas.outlineRoundRect(area, kStripRadius + 4.0f, isSelected ? 5.0f : 3.0f, kInk,
                                isSelected ? mix(kPaper, accent, 0.35f) : kPaper);
        canvas.text(Font::Label, kTextBody, kBusNames[bus], area.centerX(), area.y + 30.0f, kInk, AlignX::Center);

        // What a press of a changes, for the drone and the metronome, and the chord sway holds.
        std::string state;
        if (static_cast<Bus>(bus) == Bus::Drift) state = engine.drift().on() ? "on" : "off";
        if (static_cast<Bus>(bus) == Bus::Sway && engine.sway().chordHeld()) state = engine.sway().chordNow().name;
        if (static_cast<Bus>(bus) == Bus::Click) state = engine.metronome() ? "on" : "off";
        if (!state.empty()) {
            canvas.text(Font::Label, kTextSmall, canvas.fitText(Font::Label, kTextSmall, state, area.w - 12.0f),
                        area.centerX(), area.y + 62.0f, kInkSoft, AlignX::Center);
        }

        // The meter: a thin bar to the right of the track.
        const Rect meter = {track.right() + 20.0f, track.y, 7.0f, track.h};
        canvas.roundRect(meter, 4.0f, kPaperDim);
        const float height = meter.h * meterHeight(busMeter_[bus]);
        if (height > 1.0f) canvas.roundRect({meter.x, meter.bottom() - height, meter.w, height}, 4.0f, color);

        drawFader(canvas, track, level, color, true);
        canvas.text(Font::Number, kNumberBig, std::to_string(level), area.centerX(), area.bottom() - 32.0f,
                    level == 0 ? kInkSoft : kInk, AlignX::Center);
    }
}

}  // namespace siu
