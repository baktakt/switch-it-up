#include <string>

#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

constexpr Rect kPanel = {120.0f, 44.0f, 1040.0f, 632.0f};
constexpr Rect kExit = {160.0f, 598.0f, 200.0f, 60.0f};
constexpr Rect kClose = {920.0f, 598.0f, 200.0f, 60.0f};
constexpr Rect kSongs = {700.0f, 598.0f, 200.0f, 60.0f};
constexpr float kLinePitch = 34.0f;

struct Line {
    const char* keys;
    const char* what;
};

const Line kEverywhere[] = {
    {"+", "play or stop"},
    {"-", "next screen"},
    {"l  r", "bank a to d"},
    {"zl + l  r", "pattern 1 to 8"},
    {"zr", "hold to record your hits"},
    {"zl + zr", "hold and hit a pad to erase it"},
    {"left stick click", "tap the tempo"},
    {"zl + left stick click", "metronome"},
    {"zl + right stick click", "more swing"},
    {"zl + plus", "songs: save, open, midi"},
    {"zl + minus", "undo"},
    {"zr + right stick click", "pick your mascot"},
};

// Drift and sway have no pads on the screen, so this one is left out there.
const Line kWithPads[] = {
    {"right stick click", "another sound for the pad"},
};

// On sway the shoulder buttons play, so its list is shorter.
const Line kEverywhereOnSway[] = {
    {"+", "play or stop"},
    {"-", "next screen"},
    {"zl + l  r", "pattern 1 to 8"},
    {"left stick click", "tap the tempo"},
    {"zl + left stick click", "metronome"},
    {"zl + right stick click", "more swing"},
    {"zl + plus", "songs: save, open, midi"},
    {"zl + minus", "undo"},
    {"zr + right stick click", "pick your mascot"},
};

const Line kPads[] = {
    {"d-pad", "pads 1 to 4"},
    {"b  y  x  a", "pads 5 to 8"},
    {"zl", "hold for pads 9 to 16"},
    {"hold a pad", "pick another sound for it"},
};

const Line kSequencer[] = {
    {"d-pad", "move around the grid"},      {"a", "step on or off"},       {"x  y", "louder or softer"},
    {"zl + up  down", "pitch of the step"}, {"zl + y", "clear the track"}, {"zl + x", "clear the pattern"},
};

const Line kDrift[] = {
    {"a", "drone on or off"},
    {"d-pad", "pick a control"},
    {"x  y", "more, less, another sound"},
    {"b", "ring the root note"},
    {"zl + d-pad", "notes 1 to 4 of the scale"},
    {"zl + b  y  x  a", "notes 5 to 8"},
};

const Line kSway[] = {
    {"d-pad", "hold a chord"},
    {"l + d-pad", "four more chords"},
    {"b  y  x  a", "pluck the reeds"},
    {"r", "hold and lean to strum"},
    {"zr", "hush the reeds"},
    {"right stick", "move over the reeds"},
    {"right stick click", "motion: this is the middle"},
    {"left stick", "lift and swell the chord"},
    {"zl + d-pad", "pick a control"},
    {"zl + x  y", "change it"},
    {"zl + a", "the chord holds itself"},
};

const Line kMixer[] = {
    {"d-pad left  right", "pick a fader"},
    {"d-pad up  down", "louder or softer"},
    {"x  y", "louder or softer"},
    {"a", "play the pad"},
    {"a on drift or click", "turn it on or off"},
    {"a on sway", "strum, to hear its level"},
};

template <size_t Count>
float drawLines(Canvas& canvas, const Line (&lines)[Count], float x, float y, float keyWidth) {
    for (const Line& line : lines) {
        canvas.roundRect({x, y - 15.0f, keyWidth, 30.0f}, 10.0f, kPutty);
        canvas.text(Font::Label, kTextSmall, line.keys, x + keyWidth * 0.5f, y, kInk, AlignX::Center);
        canvas.text(Font::Label, kTextSmall, line.what, x + keyWidth + 14.0f, y, kInk);
        y += kLinePitch;
    }
    return y;
}

}  // namespace

bool HelpOverlay::claim(App& app, Touch& touch) {
    if (kExit.contains(touch.x, touch.y)) {
        touch.zone = Zone::HelpExit;
    } else if (kSongs.contains(touch.x, touch.y)) {
        touch.zone = Zone::HelpSongs;
    } else if (kClose.contains(touch.x, touch.y) || !kPanel.contains(touch.x, touch.y)) {
        touch.zone = Zone::HelpClose;  // the close button, or anywhere beside the panel
    } else {
        touch.zone = Zone::Blocked;
    }
    (void)app;
    return true;
}

void HelpOverlay::update(App& app, double) {
    // Act when the finger lifts, so the touch that closes the panel cannot hit what is under it.
    for (const Touch& touch : app.input().touches()) {
        if (!touch.ended) continue;
        if (touch.zone == Zone::HelpExit) app.quit();
        if (touch.zone == Zone::HelpClose) app.ui.helpOpen = false;
        if (touch.zone == Zone::HelpSongs && kSongs.contains(touch.x, touch.y)) app.openSongsPanel();
    }
}

void HelpOverlay::draw(App& app) {
    Canvas& canvas = app.canvas();
    canvas.rect({0.0f, 0.0f, kScreenWidth, kScreenHeight}, kInk.withAlpha(150));
    canvas.outlineRoundRect(kPanel, 30.0f, 4.0f, kInk, kPaper);

    const float left = kPanel.x + 40.0f;
    const float right = kPanel.x + 560.0f;
    canvas.text(Font::Label, kTextTitle, "how to play", left, kPanel.y + 40.0f, kInk);
    canvas.text(Font::Label, kTextSmall, std::string("switch it up ") + app.version(), kPanel.right() - 40.0f,
                kPanel.y + 40.0f, kInkSoft, AlignX::Right);

    const float captionY = kPanel.y + 86.0f;
    const float firstLineY = kPanel.y + 124.0f;
    // Lime is too light to read on paper: sway's captions are written in a darker green of the same family.
    const Color swayInk = mix(kLime, kInk, 0.4f);
    canvas.text(Font::Label, kTextSmall, "everywhere", left, captionY,
                app.ui.module == Module::Sway ? swayInk : app.accent());
    if (app.ui.module == Module::Sway) {
        drawLines(canvas, kEverywhereOnSway, left, firstLineY, 204.0f);
    } else {
        const float afterEverywhere = drawLines(canvas, kEverywhere, left, firstLineY, 204.0f);
        if (app.ui.module != Module::Drift) drawLines(canvas, kWithPads, left, afterEverywhere, 204.0f);
    }

    if (app.ui.module == Module::Sway) {
        canvas.text(Font::Label, kTextSmall, "in sway", right, captionY, swayInk);
        drawLines(canvas, kSway, right, firstLineY, 180.0f);
        // What the hands do in the air goes under the left list, where there is room for it.
        float y = firstLineY + 9.0f * kLinePitch + 8.0f;
        canvas.text(Font::Label, kTextSmall, "a joy-con in each hand", left, y, swayInk);
        y += kLinePitch - 4.0f;
        canvas.text(Font::Label, kTextSmall, "right: lean along the reeds, raise to brighten", left, y, kInkSoft);
        y += kLinePitch - 6.0f;
        canvas.text(Font::Label, kTextSmall, "left: lean to lift the chord, raise to swell", left, y, kInkSoft);
        y += kLinePitch - 6.0f;
        canvas.text(Font::Label, kTextSmall, "shake for shimmer. fingers on the screen play too", left, y, kInkSoft);
    } else if (app.ui.module == Module::Mixer) {
        canvas.text(Font::Label, kTextSmall, "in the mixer", right, captionY, kMint);
        float y = drawLines(canvas, kMixer, right, firstLineY, 210.0f);
        canvas.text(Font::Label, kTextSmall, "touch: drag a fader, tap a name to hear it", right, y, kInkSoft);
        y += kLinePitch;
        canvas.text(Font::Label, kTextSmall, "8 plays a sound as it is, 0 is silent", right, y, kInkSoft);
        y += kLinePitch;
        canvas.text(Font::Label, kTextSmall, "l  r shows the pads of another bank", right, y, kInkSoft);
    } else if (app.ui.module == Module::Drift) {
        canvas.text(Font::Label, kTextSmall, "in drift", right, captionY, kPink);
        float y = drawLines(canvas, kDrift, right, firstLineY, 200.0f);
        canvas.text(Font::Label, kTextSmall, "touch the pond to play, slide to strum", right, y, kInkSoft);
        y += kLinePitch;
        canvas.text(Font::Label, kTextSmall, "the drone keeps playing on the other screens", right, y, kInkSoft);
    } else {
        canvas.text(Font::Label, kTextSmall, "on the pads", right, captionY, kTomato);
        float y = drawLines(canvas, kPads, right, firstLineY, 160.0f);
        canvas.text(Font::Label, kTextSmall, "touch: loud in the middle, soft at the edge", right, y, kInkSoft);
        y += kLinePitch + 2.0f;
        canvas.text(Font::Label, kTextSmall, "in the sequencer", right, y, kSky);
        y = drawLines(canvas, kSequencer, right, y + 38.0f, 160.0f);
        canvas.text(Font::Label, kTextSmall, "touch: swipe to paint, drag up or down for level", right, y, kInkSoft);
    }

    drawChip(canvas, kExit, kPaper);
    canvas.text(Font::Label, kTextBody, "exit app", kExit.centerX(), kExit.centerY(), kInk, AlignX::Center);
    canvas.text(Font::Label, kTextSmall, "or hold + and - together", kExit.right() + 18.0f, kExit.centerY(), kInkSoft);
    drawChip(canvas, kSongs, kPaper);
    canvas.text(Font::Label, kTextBody, "songs", kSongs.centerX(), kSongs.centerY(), kInk, AlignX::Center);
    drawChip(canvas, kClose, app.accent());
    canvas.text(Font::Label, kTextBody, "got it", kClose.centerX(), kClose.centerY(), kInk, AlignX::Center);
}

}  // namespace siu
