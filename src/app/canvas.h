// Drawing: flat shapes with smooth edges, and text.
//
// Everything on screen comes out of one texture, the atlas. It holds a few
// white shapes (discs, a triangle, a plain block) and every string that has
// been drawn so far. Shapes are tinted and stretched into place.
//
// Why: SDL merges draws that use the same texture into a single call to the
// GPU. With one atlas a whole frame is one draw call, which keeps the Switch
// at a steady 60 frames per second, and edges are smooth without
// multisampling.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include <SDL.h>
#include <SDL_ttf.h>

#include "app/geometry.h"

namespace siu {

enum class Font { Label, Number, Logo };
enum class AlignX { Left, Center, Right };
enum class AlignY { Top, Middle, Baseline };

class Canvas {
public:
    bool init(SDL_Renderer* renderer);
    void shutdown();

    void clear(Color color);
    void rect(const Rect& area, Color color);
    void roundRect(const Rect& area, float radius, Color color);
    // A filled shape with a border, drawn as two rounded rectangles.
    void outlineRoundRect(const Rect& area, float radius, float thickness, Color line, Color fill);
    void circle(float cx, float cy, float radius, Color color);
    void ellipse(float cx, float cy, float rx, float ry, Color color);
    // A triangle that points right at 0 degrees. Angles turn clockwise.
    void triangle(float cx, float cy, float size, float degrees, Color color);
    void line(float x1, float y1, float x2, float y2, float thickness, Color color);

    // Draws text and returns its width. AlignY::Middle centres on the body of
    // the letters, which looks right for lowercase labels and for numbers.
    float text(Font font, int size, const std::string& text, float x, float y, Color color,
               AlignX alignX = AlignX::Left, AlignY alignY = AlignY::Middle);
    float textWidth(Font font, int size, const std::string& text);
    // Returns the longest start of `text` that fits into `maxWidth`.
    std::string fitText(Font font, int size, const std::string& text, float maxWidth);

    bool saveScreenshot(const std::string& path);

private:
    struct Face {
        TTF_Font* font = nullptr;
        int ascent = 0;
        int middle = 0;  // distance from the baseline up to the optical middle
    };
    struct Shelf {  // a row of strings of similar height in the atlas
        int y = 0, height = 0, used = 0;
    };

    void copy(const SDL_Rect& source, const SDL_FRect& target, Color color);
    const SDL_Rect& discFor(float radius) const;
    Face* face(Font font, int size);
    const SDL_Rect* cachedText(Font font, int size, const std::string& text);
    bool placeText(int width, int height, SDL_Rect& where);
    void forgetTexts();

    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* atlas_ = nullptr;

    static constexpr int kDiscCount = 4;
    SDL_Rect discs_[kDiscCount] = {};
    SDL_Rect triangle_ = {};
    SDL_Rect white_ = {};

    std::unordered_map<int, Face> faces_;              // key: font and size
    std::unordered_map<std::string, SDL_Rect> texts_;  // where each string sits in the atlas
    std::vector<Shelf> shelves_;
};

}  // namespace siu
