// Where the sixteen pads of a bank sit on the screen, and which buttons play
// them. The pads screen draws and plays by this, and so does the thread that
// answers a hit before the screen has seen it: see app/quick_pads.h.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "app/geometry.h"
#include "app/input.h"
#include "app/theme.h"
#include "core/config.h"

namespace siu {
namespace padgrid {

constexpr float kTop = 136.0f;
constexpr float kGap = 12.0f;
constexpr float kPadWidth = (theme::kScreenWidth - 2.0f * theme::kMargin - 3.0f * kGap) / 4.0f;
constexpr float kPadHeight = (theme::kContentBottom - kTop - 3.0f * kGap) / 4.0f;

// The buttons that play pads 1-8 (or 9-16 with ZL), in pad order: for each
// hand bottom, left, top, right.
constexpr int kNumButtons = 8;
constexpr uint32_t kButtons[kNumButtons] = {Button::Down, Button::Left, Button::Up, Button::Right,
                                            Button::B,    Button::Y,    Button::X,  Button::A};
constexpr int kShiftedBy = 8;  // how many pads further the same buttons reach while ZL is held

// Where a pad of a bank sits. Pad 1 (index 0) is bottom left.
inline Rect rect(int indexInBank) {
    const int column = indexInBank % 4;
    const int row = indexInBank / 4;  // row 0 is at the bottom, like on a drum machine
    return {theme::kMargin + static_cast<float>(column) * (kPadWidth + kGap),
            kTop + static_cast<float>(3 - row) * (kPadHeight + kGap), kPadWidth, kPadHeight};
}

// The pad of a bank that a finger at this spot plays, -1 when it is on none.
// The gaps between pads belong to the nearest pad: no dead spots while drumming.
inline int at(float x, float y) {
    for (int i = 0; i < kPadsPerBank; ++i) {
        const Rect area = rect(i);
        const Rect target = {area.x - kGap * 0.5f, area.y - kGap * 0.5f, area.w + kGap, area.h + kGap};
        if (target.contains(x, y)) return i;
    }
    return -1;
}

// A tap in the middle of a pad is loud, a tap near its edge is soft: the
// Switch screen cannot feel pressure, so position stands in for it.
inline float velocityAt(int indexInBank, float x, float y) {
    const Rect pad = rect(indexInBank);
    const float dx = std::fabs(x - pad.centerX()) / (pad.w * 0.5f);
    const float dy = std::fabs(y - pad.centerY()) / (pad.h * 0.5f);
    const float distance = std::min(1.0f, std::max(dx, dy));
    return 1.0f - 0.55f * distance * distance;
}

}  // namespace padgrid
}  // namespace siu
