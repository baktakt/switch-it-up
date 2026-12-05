// Rectangles and colours used all over the UI.
#pragma once

#include <cstdint>

namespace siu {

struct Rect {
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;

    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    float centerX() const { return x + w * 0.5f; }
    float centerY() const { return y + h * 0.5f; }
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    Rect inset(float amount) const { return {x + amount, y + amount, w - 2.0f * amount, h - 2.0f * amount}; }
    Rect moved(float dx, float dy) const { return {x + dx, y + dy, w, h}; }
};

struct Color {
    uint8_t r = 0, g = 0, b = 0, a = 255;

    constexpr Color withAlpha(uint8_t alpha) const { return Color{r, g, b, alpha}; }
};

constexpr Color rgb(uint32_t hex) {
    return Color{static_cast<uint8_t>((hex >> 16) & 0xFF), static_cast<uint8_t>((hex >> 8) & 0xFF),
                 static_cast<uint8_t>(hex & 0xFF), 255};
}

// Blends from `from` (amount 0) to `to` (amount 1).
inline Color mix(Color from, Color to, float amount) {
    if (amount < 0.0f) amount = 0.0f;
    if (amount > 1.0f) amount = 1.0f;
    const auto channel = [amount](uint8_t a, uint8_t b) {
        return static_cast<uint8_t>(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * amount +
                                    0.5f);
    };
    return Color{channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b), channel(from.a, to.a)};
}

}  // namespace siu
