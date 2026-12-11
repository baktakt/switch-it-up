#include "app/splash.h"

#include <algorithm>
#include <cstdint>
#include <string>

#include "app/canvas.h"
#include "app/theme.h"

namespace siu {
namespace {

using namespace theme;

// The tile is drawn on a 256 grid, like the icon in tools/make_logo.py.
constexpr float kTile = 232.0f;  // pixels on screen
constexpr float kGrid = kTile / 256.0f;

// The word, the same as tools/make_logo.py: Fredoka SemiBold, each letter
// placed by hand so the gaps between them look even. Starts are parts of the
// font size.
constexpr const char* kLetters[] = {"s", "w", "a", "y"};
constexpr float kLetterStarts[] = {0.0f, 0.4545f, 1.2068f, 1.7591f};
constexpr float kWordSize = 0.74f;     // font size, as a part of the tile
constexpr float kGap = 0.20f;          // between tile and word, as a part of the tile
constexpr float kWordWidth = 2.2591f;  // the y ends about 0.5 after its start

constexpr Color kPads[] = {kTomato, kSky, kPink, kLime};  // pads, sequencer, drift, sway
constexpr float kPadCells[4][2] = {{35.0f, 35.0f}, {135.0f, 35.0f}, {35.0f, 135.0f}, {135.0f, 135.0f}};

Color darker(Color color) { return mix(color, Color{0, 0, 0, color.a}, 0.22f); }

Color faded(Color color, float opacity) {
    return color.withAlpha(static_cast<uint8_t>(static_cast<float>(color.a) * opacity + 0.5f));
}

// How far a pad is pressed down, 0..1: a pad is hit every 0.2 s from 0.25 s,
// goes down at once and comes back up over 0.18 s.
float pressOf(int pad, float age) {
    const float since = age - (0.25f + 0.2f * static_cast<float>(pad));
    if (since < 0.0f || since > 0.18f) return 0.0f;
    return 1.0f - since / 0.18f;
}

}  // namespace

void drawSplash(Canvas& canvas, float age, float opacity) {
    opacity = std::clamp(opacity, 0.0f, 1.0f);
    if (opacity <= 0.0f) return;
    canvas.rect({0.0f, 0.0f, kScreenWidth, kScreenHeight}, faded(kPaper, opacity));

    const int wordSize = static_cast<int>(kTile * kWordSize + 0.5f);
    const float width = kTile + kTile * kGap + kWordWidth * static_cast<float>(wordSize);
    const float left = (kScreenWidth - width) * 0.5f;
    const float top = (kScreenHeight - kTile) * 0.5f - 24.0f;

    // The tile.
    const auto grid = [left, top](float x0, float y0, float x1, float y1) {
        return Rect{left + x0 * kGrid, top + y0 * kGrid, (x1 - x0) * kGrid, (y1 - y0) * kGrid};
    };
    canvas.roundRect(grid(4.0f, 4.0f, 252.0f, 252.0f), 58.0f * kGrid, faded(kInk, opacity));
    canvas.roundRect(grid(17.0f, 17.0f, 239.0f, 239.0f), 46.0f * kGrid, faded(rgb(0xF1EDE2), opacity));
    constexpr float kPad = 86.0f, kSide = 7.0f;
    for (int i = 0; i < 4; ++i) {
        const float x = kPadCells[i][0], y = kPadCells[i][1];
        const float down = kSide * pressOf(i, age);  // a hit pad sinks onto its side
        canvas.roundRect(grid(x, y + kSide, x + kPad, y + kPad), 18.0f * kGrid, faded(darker(kPads[i]), opacity));
        canvas.roundRect(grid(x, y + down, x + kPad, y + kPad - kSide + down), 18.0f * kGrid, faded(kPads[i], opacity));
    }

    // The word: its x-height (0.502 of the font size) centred on the tile.
    const float wordLeft = left + kTile * (1.0f + kGap);
    const float baseline = top + kTile * 0.5f + 0.5f * 0.502f * static_cast<float>(wordSize);
    for (int i = 0; i < 4; ++i) {
        canvas.text(Font::Logo, wordSize, kLetters[i], wordLeft + kLetterStarts[i] * static_cast<float>(wordSize),
                    baseline, faded(kInk, opacity), AlignX::Left, AlignY::Baseline);
    }

    canvas.text(Font::Label, kTextSmall, std::string("version ") + SIU_VERSION, kScreenWidth * 0.5f,
                kScreenHeight - 64.0f, faded(kInkSoft, opacity), AlignX::Center);
}

}  // namespace siu
