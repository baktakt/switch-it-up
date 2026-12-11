#include "app/canvas.h"

#include <algorithm>
#include <cmath>

#include "app/fonts.h"

namespace siu {
namespace {

constexpr int kAtlasSize = 1024;
constexpr uint32_t kClear = 0x00FFFFFFu;  // transparent, but white: filtered edges never turn dark

// Fixed shapes live in the top strip of the atlas, strings below it.
constexpr int kDiscRadius[4] = {64, 32, 16, 8};
constexpr SDL_Rect kDiscArea[4] = {{2, 2, 128, 128}, {134, 2, 64, 64}, {202, 2, 32, 32}, {238, 2, 16, 16}};
constexpr SDL_Rect kTriangleArea = {134, 70, 64, 64};
constexpr SDL_Rect kWhiteArea = {202, 38, 8, 8};
constexpr int kTextTop = 136;

uint32_t whiteWithAlpha(float alpha) {
    const uint32_t a = static_cast<uint32_t>(std::max(0.0f, std::min(1.0f, alpha)) * 255.0f + 0.5f);
    return (a << 24) | 0x00FFFFFFu;
}

float snap(float value) { return std::floor(value + 0.5f); }

// A white disc whose edge pixels carry their coverage as alpha.
void paintDisc(std::vector<uint32_t>& pixels, const SDL_Rect& area) {
    const float radius = static_cast<float>(area.w) * 0.5f;
    for (int y = 0; y < area.h; ++y) {
        for (int x = 0; x < area.w; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - radius;
            const float dy = static_cast<float>(y) + 0.5f - radius;
            const float distance = std::sqrt(dx * dx + dy * dy);
            pixels[static_cast<size_t>((area.y + y) * kAtlasSize + area.x + x)] =
                whiteWithAlpha(radius - distance + 0.5f);
        }
    }
}

// A white triangle pointing right, smoothed by sampling every pixel 4x4 times.
void paintTriangle(std::vector<uint32_t>& pixels, const SDL_Rect& area) {
    const float s = static_cast<float>(area.w);
    const float ax = s * 0.16f, ay = s * 0.08f;  // top left
    const float bx = s * 0.16f, by = s * 0.92f;  // bottom left
    const float cx = s * 0.92f, cy = s * 0.5f;   // tip
    const auto edge = [](float px, float py, float x0, float y0, float x1, float y1) {
        return (px - x0) * (y1 - y0) - (py - y0) * (x1 - x0);
    };
    for (int y = 0; y < area.h; ++y) {
        for (int x = 0; x < area.w; ++x) {
            int inside = 0;
            for (int sy = 0; sy < 4; ++sy) {
                for (int sx = 0; sx < 4; ++sx) {
                    const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) / 4.0f;
                    const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) / 4.0f;
                    const bool in = edge(px, py, ax, ay, cx, cy) <= 0.0f && edge(px, py, cx, cy, bx, by) <= 0.0f &&
                                    edge(px, py, bx, by, ax, ay) <= 0.0f;
                    inside += in ? 1 : 0;
                }
            }
            pixels[static_cast<size_t>((area.y + y) * kAtlasSize + area.x + x)] =
                whiteWithAlpha(static_cast<float>(inside) / 16.0f);
        }
    }
}

}  // namespace

bool Canvas::init(SDL_Renderer* renderer) {
    renderer_ = renderer;

    std::vector<uint32_t> pixels(static_cast<size_t>(kAtlasSize) * kAtlasSize, kClear);
    for (int i = 0; i < kDiscCount; ++i) {
        discs_[i] = kDiscArea[i];
        paintDisc(pixels, discs_[i]);
    }
    triangle_ = kTriangleArea;
    paintTriangle(pixels, triangle_);
    for (int y = 0; y < kWhiteArea.h; ++y) {
        for (int x = 0; x < kWhiteArea.w; ++x) {
            pixels[static_cast<size_t>((kWhiteArea.y + y) * kAtlasSize + kWhiteArea.x + x)] = 0xFFFFFFFFu;
        }
    }
    // Sample the middle of the white block, well away from its edges.
    white_ = {kWhiteArea.x + 3, kWhiteArea.y + 3, 2, 2};

    atlas_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, kAtlasSize, kAtlasSize);
    if (!atlas_) return false;
    SDL_SetTextureBlendMode(atlas_, SDL_BLENDMODE_BLEND);
    return SDL_UpdateTexture(atlas_, nullptr, pixels.data(), kAtlasSize * 4) == 0;
}

void Canvas::shutdown() {
    texts_.clear();
    shelves_.clear();
    for (auto& entry : faces_) TTF_CloseFont(entry.second.font);
    faces_.clear();
    if (atlas_) SDL_DestroyTexture(atlas_);
    atlas_ = nullptr;
}

void Canvas::copy(const SDL_Rect& source, const SDL_FRect& target, Color color) {
    SDL_SetTextureColorMod(atlas_, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(atlas_, color.a);
    SDL_RenderCopyF(renderer_, atlas_, &source, &target);
}

// The smallest disc that is at least as big as the wanted radius: shrinking
// keeps edges crisp, enlarging would blur them.
const SDL_Rect& Canvas::discFor(float radius) const {
    int best = 0;
    for (int i = 0; i < kDiscCount; ++i) {
        if (static_cast<float>(kDiscRadius[i]) >= radius) best = i;
    }
    return discs_[best];
}

void Canvas::clear(Color color) {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, 255);
    SDL_RenderClear(renderer_);
}

void Canvas::rect(const Rect& area, Color color) {
    const SDL_FRect target = {snap(area.x), snap(area.y), snap(area.x + area.w) - snap(area.x),
                              snap(area.y + area.h) - snap(area.y)};
    if (target.w > 0.0f && target.h > 0.0f) copy(white_, target, color);
}

void Canvas::roundRect(const Rect& area, float radius, Color color) {
    // Whole pixels only, so the pieces meet without seams.
    const float x0 = snap(area.x), y0 = snap(area.y);
    const float x1 = snap(area.x + area.w), y1 = snap(area.y + area.h);
    const float width = x1 - x0, height = y1 - y0;
    if (width <= 0.0f || height <= 0.0f) return;

    const float r = snap(std::min(radius, std::min(width, height) * 0.5f));
    if (r < 1.0f) {
        copy(white_, {x0, y0, width, height}, color);
        return;
    }

    // Four corners cut from a disc, three bars to fill the rest.
    const SDL_Rect& disc = discFor(r);
    const int half = disc.w / 2;
    const SDL_Rect corners[4] = {{disc.x, disc.y, half, half},
                                 {disc.x + half, disc.y, half, half},
                                 {disc.x, disc.y + half, half, half},
                                 {disc.x + half, disc.y + half, half, half}};
    const SDL_FRect targets[4] = {{x0, y0, r, r}, {x1 - r, y0, r, r}, {x0, y1 - r, r, r}, {x1 - r, y1 - r, r, r}};
    for (int i = 0; i < 4; ++i) copy(corners[i], targets[i], color);

    const SDL_FRect bars[3] = {
        {x0 + r, y0, width - 2.0f * r, r},
        {x0, y0 + r, width, height - 2.0f * r},
        {x0 + r, y1 - r, width - 2.0f * r, r},
    };
    for (const SDL_FRect& bar : bars) {
        if (bar.w > 0.0f && bar.h > 0.0f) copy(white_, bar, color);
    }
}

void Canvas::outlineRoundRect(const Rect& area, float radius, float thickness, Color line, Color fill) {
    roundRect(area, radius, line);
    roundRect(area.inset(thickness), std::max(0.0f, radius - thickness), fill);
}

void Canvas::circle(float cx, float cy, float radius, Color color) { ellipse(cx, cy, radius, radius, color); }

void Canvas::ellipse(float cx, float cy, float rx, float ry, Color color) {
    if (rx <= 0.0f || ry <= 0.0f) return;
    copy(discFor(std::max(rx, ry)), {cx - rx, cy - ry, rx * 2.0f, ry * 2.0f}, color);
}

void Canvas::triangle(float cx, float cy, float size, float degrees, Color color) {
    SDL_SetTextureColorMod(atlas_, color.r, color.g, color.b);
    SDL_SetTextureAlphaMod(atlas_, color.a);
    const SDL_FRect target = {cx - size * 0.5f, cy - size * 0.5f, size, size};
    SDL_RenderCopyExF(renderer_, atlas_, &triangle_, &target, static_cast<double>(degrees), nullptr, SDL_FLIP_NONE);
}

void Canvas::line(float x1, float y1, float x2, float y2, float thickness, Color color) {
    const float dx = x2 - x1, dy = y2 - y1;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length > 0.01f) {
        SDL_SetTextureColorMod(atlas_, color.r, color.g, color.b);
        SDL_SetTextureAlphaMod(atlas_, color.a);
        const SDL_FRect target = {x1, y1 - thickness * 0.5f, length, thickness};
        const SDL_FPoint pivot = {0.0f, thickness * 0.5f};
        const double degrees = std::atan2(static_cast<double>(dy), static_cast<double>(dx)) * 180.0 / 3.14159265358979;
        SDL_RenderCopyExF(renderer_, atlas_, &white_, &target, degrees, &pivot, SDL_FLIP_NONE);
    }
    circle(x1, y1, thickness * 0.5f, color);
    circle(x2, y2, thickness * 0.5f, color);
}

Canvas::Face* Canvas::face(Font font, int size) {
    const int key = static_cast<int>(font) * 1000 + size;
    auto found = faces_.find(key);
    if (found != faces_.end()) return &found->second;

    const unsigned char* data = siu_font_label;
    std::size_t length = siu_font_label_size;
    if (font == Font::Number) {
        data = siu_font_number;
        length = siu_font_number_size;
    } else if (font == Font::Logo) {
        data = siu_font_logo;
        length = siu_font_logo_size;
    }
    SDL_RWops* source = SDL_RWFromConstMem(data, static_cast<int>(length));
    TTF_Font* opened = source ? TTF_OpenFontRW(source, 1, size) : nullptr;
    if (!opened) return nullptr;

    Face result;
    result.font = opened;
    result.ascent = TTF_FontAscent(opened);
    // Centre text on the height of its lowercase letters (labels) or digits (numbers).
    int minX = 0, maxX = 0, minY = 0, maxY = 0, advance = 0;
    const Uint16 probe = font == Font::Number ? '0' : 'x';
    if (TTF_GlyphMetrics(opened, probe, &minX, &maxX, &minY, &maxY, &advance) == 0) {
        result.middle = font == Font::Number ? maxY / 2 : (maxY * 11) / 20;
    } else {
        result.middle = result.ascent / 3;
    }
    return &faces_.emplace(key, result).first->second;
}

// Finds room for a string in the atlas. Strings of similar height share a shelf.
bool Canvas::placeText(int width, int height, SDL_Rect& where) {
    const int paddedWidth = width + 2, paddedHeight = height + 2;
    if (paddedWidth > kAtlasSize) return false;
    for (Shelf& shelf : shelves_) {
        if (shelf.height >= paddedHeight && shelf.height <= paddedHeight + 6 &&
            shelf.used + paddedWidth <= kAtlasSize) {
            where = {shelf.used + 1, shelf.y + 1, width, height};
            shelf.used += paddedWidth;
            return true;
        }
    }
    const int y = shelves_.empty() ? kTextTop : shelves_.back().y + shelves_.back().height;
    if (y + paddedHeight > kAtlasSize) return false;
    Shelf shelf;
    shelf.y = y;
    shelf.height = paddedHeight;
    shelf.used = paddedWidth;
    shelves_.push_back(shelf);
    where = {1, y + 1, width, height};
    return true;
}

// The atlas is full: wipe the strings and let them come back as they are drawn.
void Canvas::forgetTexts() {
    SDL_RenderFlush(renderer_);  // draws queued so far still need the old contents
    texts_.clear();
    shelves_.clear();
    const std::vector<uint32_t> blank(static_cast<size_t>(kAtlasSize) * (kAtlasSize - kTextTop), kClear);
    const SDL_Rect area = {0, kTextTop, kAtlasSize, kAtlasSize - kTextTop};
    SDL_UpdateTexture(atlas_, &area, blank.data(), kAtlasSize * 4);
}

const SDL_Rect* Canvas::cachedText(Font font, int size, const std::string& text) {
    std::string key;
    key.reserve(text.size() + 8);
    key += font == Font::Label ? 'l' : (font == Font::Number ? 'n' : 'w');
    key += std::to_string(size);
    key += ':';
    key += text;

    auto found = texts_.find(key);
    if (found != texts_.end()) return &found->second;

    Face* typeface = face(font, size);
    if (!typeface) return nullptr;
    const SDL_Color white = {255, 255, 255, 255};
    SDL_Surface* rendered = TTF_RenderUTF8_Blended(typeface->font, text.c_str(), white);
    if (!rendered) return nullptr;
    SDL_Surface* surface = rendered;
    if (rendered->format->format != SDL_PIXELFORMAT_ARGB8888) {
        surface = SDL_ConvertSurfaceFormat(rendered, SDL_PIXELFORMAT_ARGB8888, 0);
        SDL_FreeSurface(rendered);
        if (!surface) return nullptr;
    }

    SDL_Rect where;
    bool placed = placeText(surface->w, surface->h, where);
    if (!placed) {
        forgetTexts();
        placed = placeText(surface->w, surface->h, where);
    }
    const bool ok = placed && SDL_UpdateTexture(atlas_, &where, surface->pixels, surface->pitch) == 0;
    SDL_FreeSurface(surface);
    if (!ok) return nullptr;
    return &texts_.emplace(std::move(key), where).first->second;
}

float Canvas::text(Font font, int size, const std::string& text, float x, float y, Color color, AlignX alignX,
                   AlignY alignY) {
    if (text.empty()) return 0.0f;
    const SDL_Rect* source = cachedText(font, size, text);
    Face* typeface = face(font, size);
    if (!source || !typeface) return 0.0f;

    const float width = static_cast<float>(source->w);
    float left = x;
    if (alignX == AlignX::Center) left -= width * 0.5f;
    if (alignX == AlignX::Right) left -= width;

    float top = y;
    if (alignY == AlignY::Baseline) top -= static_cast<float>(typeface->ascent);
    if (alignY == AlignY::Middle) top -= static_cast<float>(typeface->ascent - typeface->middle);

    copy(*source, {snap(left), snap(top), width, static_cast<float>(source->h)}, color);
    return width;
}

float Canvas::textWidth(Font font, int size, const std::string& text) {
    Face* typeface = face(font, size);
    int width = 0, height = 0;
    if (!typeface || text.empty() || TTF_SizeUTF8(typeface->font, text.c_str(), &width, &height) != 0) return 0.0f;
    return static_cast<float>(width);
}

std::string Canvas::fitText(Font font, int size, const std::string& text, float maxWidth) {
    if (textWidth(font, size, text) <= maxWidth) return text;
    std::string shorter = text;
    while (!shorter.empty()) {
        shorter.pop_back();
        // Never cut a UTF-8 character in half.
        while (!shorter.empty() && (static_cast<unsigned char>(shorter.back()) & 0xC0) == 0x80) shorter.pop_back();
        while (!shorter.empty() && shorter.back() == ' ') shorter.pop_back();
        if (textWidth(font, size, shorter) <= maxWidth) break;
    }
    return shorter;
}

bool Canvas::saveScreenshot(const std::string& path) {
    int width = 0, height = 0;
    if (SDL_GetRendererOutputSize(renderer_, &width, &height) != 0) return false;
    SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) return false;
    bool ok = SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch) == 0;
    ok = ok && SDL_SaveBMP(surface, path.c_str()) == 0;
    SDL_FreeSurface(surface);
    return ok;
}

}  // namespace siu
