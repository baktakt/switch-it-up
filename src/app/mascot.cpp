#include "app/mascot.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "app/pet_sprites.h"
#include "app/widgets.h"

namespace siu {
namespace {

using namespace theme;

constexpr int kArtWidth = 22;
constexpr int kArtHeight = 20;

// The colours the letters in pet_sprites.h stand for.
Color paletteColor(char letter, Color accent) {
    switch (letter) {
        case 'o': return kInk;           // outlines
        case 'b': return rgb(0x34312E);  // the dog's black coat
        case 'g': return rgb(0x403C38);  // wiry hair
        case 'h': return rgb(0x5E5852);  // lighter hair, speaker cones
        case 'e': return rgb(0x8F5A26);  // the dog's amber eyes
        case 'p': return rgb(0x0E0D0C);  // pupils
        case 'n': return rgb(0x0E0D0C);  // nose
        case 'w': return kWhite;
        case 't': return kPink;          // tongue, the inside of an ear
        case 'c': return rgb(0xF7E3BE);  // the cat's cream fur
        case 'd': return rgb(0x6B4F3A);  // its dark mask, ears and tail
        case 'k': return rgb(0x2E2622);  // darkest parts
        case 'u': return kSky;           // the cat's blue eyes
        case 'r': return kTomato;        // everything that records
        case 's': return kInkSoft;
        case 'A': return accent;
        default: break;
    }
    return kInk;
}

struct Painter {
    Canvas& canvas;
    Color accent;
    float left, top, pixel;

    // Draws one piece with its top left corner at x, y of the art. Runs of
    // the same colour become one rectangle.
    template <size_t Rows>
    void piece(const char* const (&rows)[Rows], int x, int y, bool mirror = false) const {
        for (size_t row = 0; row < Rows; ++row) {
            const char* line = rows[row];
            int width = 0;
            while (line[width] != '\0') ++width;
            int column = 0;
            while (column < width) {
                const char letter = line[mirror ? width - 1 - column : column];
                int end = column + 1;
                while (end < width && line[mirror ? width - 1 - end : end] == letter) ++end;
                if (letter != '.') {
                    canvas.rect({left + static_cast<float>(x + column) * pixel,
                                 top + static_cast<float>(y + static_cast<int>(row)) * pixel,
                                 static_cast<float>(end - column) * pixel, pixel},
                                paletteColor(letter, accent));
                }
                column = end;
            }
        }
    }
};

// Everything the pieces need to know, worked out once per frame. Pixel art
// moves in whole pixels, so the smooth values of the state become steps.
struct Moves {
    int bob = 0;   // how far the head is pushed down
    int tail = 1;  // 0, 1, 2: left, middle, right
    bool earsUp = false;
    bool eyesShut = false;
    bool mouthOpen = false;
    int lookX = 0, lookY = 0;
    bool onBeat = false;  // the first part of a beat
    bool turn = false;    // flips twice per beat, four times while recording
    bool recording = false;
};

Moves movesFor(const MascotState& state, const MascotPose& pose) {
    Moves moves;
    moves.recording = pose.playing && pose.recordArmed;
    moves.onBeat = pose.playing && pose.beat < 0.22f;
    moves.bob = (moves.onBeat ? 1 : 0) + (state.squash > 0.45f ? 1 : 0);

    // Wagging: one swing per beat with the music, two while recording, and a
    // quick flurry after a hit when the beat is stopped.
    float swing = -1.0f;
    if (pose.playing) {
        swing = std::fmod(pose.beat * (moves.recording ? 2.0f : 1.0f), 1.0f);
    } else if (state.wag > 0.0f) {
        swing = static_cast<float>(std::fmod(pose.time * 5.0, 1.0));
    }
    if (swing >= 0.0f) moves.tail = swing < 0.4f ? 0 : (swing < 0.5f ? 1 : (swing < 0.9f ? 2 : 1));
    moves.turn = pose.playing && std::fmod(pose.beat * (moves.recording ? 4.0f : 2.0f), 1.0f) >= 0.5f;

    moves.earsUp = state.perk > 0.35f;
    moves.eyesShut = state.blink > 0.0f;
    moves.mouthOpen = state.mouth > 0.3f;
    moves.lookX = state.lookX > 0.4f ? 1 : (state.lookX < -0.4f ? -1 : 0);
    moves.lookY = state.lookY > 0.4f ? 1 : 0;
    return moves;
}

void drawDog(const Painter& paint, const Moves& moves, bool headphones) {
    using namespace sprites;
    const int y = 3 + moves.bob;  // top of the head
    if (moves.tail == 0) paint.piece(kDogTail0, 17, 10);
    if (moves.tail == 1) paint.piece(kDogTail1, 17, 10);
    if (moves.tail == 2) paint.piece(kDogTail2, 17, 10);
    if (moves.earsUp) {
        paint.piece(kDogEarUp, 0, y - 3);
        paint.piece(kDogEarUp, 15, y - 3, true);
    } else {
        paint.piece(kDogEar, 0, y);
        paint.piece(kDogEar, 15, y, true);
    }
    paint.piece(kDogHead, 1, y);
    if (moves.eyesShut) {
        paint.piece(kDogEyeShut, 4, y + 5);
        paint.piece(kDogEyeShut, 12, y + 5);
    } else {
        paint.piece(kDogEye, 4 + moves.lookX, y + 5 + moves.lookY);
        paint.piece(kDogEye, 12 + moves.lookX, y + 5 + moves.lookY);
    }
    if (moves.mouthOpen) paint.piece(kDogMouth, 8, y + 11);
    if (headphones) paint.piece(kHeadphones, 0, y - 1);
}

void drawCat(const Painter& paint, const Moves& moves, bool headphones) {
    using namespace sprites;
    const int y = 5 + moves.bob;
    if (moves.tail == 0) paint.piece(kCatTail0, 17, 9);
    if (moves.tail == 1) paint.piece(kCatTail1, 17, 9);
    if (moves.tail == 2) paint.piece(kCatTail2, 17, 9);
    if (moves.earsUp) {
        paint.piece(kCatEarUp, 1, y - 5);
        paint.piece(kCatEarUp, 13, y - 5, true);
    } else {
        paint.piece(kCatEar, 1, y - 4);
        paint.piece(kCatEar, 13, y - 4, true);
    }
    paint.piece(kCatHead, 1, y);
    if (moves.eyesShut) {
        paint.piece(kCatEyeShut, 4, y + 4);
        paint.piece(kCatEyeShut, 12, y + 4);
    } else {
        paint.piece(kCatEye, 4 + moves.lookX, y + 4 + moves.lookY);
        paint.piece(kCatEye, 12 + moves.lookX, y + 4 + moves.lookY);
    }
    if (moves.mouthOpen) paint.piece(kCatMouth, 8, y + 9);
    if (headphones) paint.piece(kHeadphones, 0, y - 1);
}

void drawBoombox(const Painter& paint, const Moves& moves, bool armed) {
    using namespace sprites;
    const int y = 6 + moves.bob;  // top of the body
    if (moves.tail == 0) paint.piece(kBoxTail0, 16, y - 5);
    if (moves.tail == 1) paint.piece(kBoxTail1, 16, y - 5);
    if (moves.tail == 2) paint.piece(kBoxTail2, 16, y - 5);
    paint.piece(kBoxHandle, 5, y - (moves.earsUp ? 4 : 3));
    paint.piece(kBoxBody, 1, y);

    if (moves.bob > 0) {
        paint.piece(kBoxSpeakerThump, 2, y + 4);
        paint.piece(kBoxSpeakerThump, 15, y + 4);
    } else {
        paint.piece(kBoxSpeaker, 2, y + 4);
        paint.piece(kBoxSpeaker, 15, y + 4);
    }

    if (armed) {
        paint.piece(kBoxWindowRec, 7, y + 1);
    } else {
        paint.piece(kBoxWindow, 7, y + 1);
    }
    const int eyeY = y + 2 + moves.lookY;  // the window leaves the reels one pixel to look down
    if (moves.eyesShut) {
        paint.piece(kBoxEyeShut, 8, eyeY);
        paint.piece(kBoxEyeShut, 12, eyeY);
    } else if (armed) {
        if (moves.turn) {
            paint.piece(kBoxEyeRecTurned, 8, eyeY);
            paint.piece(kBoxEyeRecTurned, 12, eyeY);
        } else {
            paint.piece(kBoxEyeRec, 8, eyeY);
            paint.piece(kBoxEyeRec, 12, eyeY);
        }
    } else if (moves.turn) {
        paint.piece(kBoxEyeTurned, 8, eyeY);
        paint.piece(kBoxEyeTurned, 12, eyeY);
    } else {
        paint.piece(kBoxEye, 8, eyeY);
        paint.piece(kBoxEye, 12, eyeY);
    }
    if (moves.mouthOpen) {
        paint.piece(kBoxMouth, 9, y + 7);
    } else {
        paint.piece(kBoxSmile, 9, y + 7);
    }
    // The lamp blinks with the beat while a take is running.
    if (armed && (!moves.recording || !moves.turn)) paint.piece(kBoxLamp, 2, y + 1);
}

// ---------------------------------------------------------------------------
// The picker
// ---------------------------------------------------------------------------

constexpr Rect kPanel = {130.0f, 84.0f, 1020.0f, 552.0f};
constexpr float kCardWidth = 292.0f;
constexpr float kCardHeight = 300.0f;
constexpr float kCardGap = 28.0f;
constexpr float kCardTop = 216.0f;
constexpr Pet kCards[] = {Pet::Dog, Pet::Cat, Pet::Boombox};
constexpr const char* kCardLabels[] = {"dog person", "cat person", "neither"};
constexpr int kCardCount = 3;

}  // namespace

const char* petCallName(Pet pet) {
    switch (pet) {
        case Pet::Cat: return "miso";
        case Pet::Boombox: return "boomer";
        case Pet::Dog:
        case Pet::Unset: break;
    }
    return "morris";
}

void drawMascot(Canvas& canvas, Pet pet, const MascotState& state, const MascotPose& pose, Color accent, float cx,
                float cy, float pixel) {
    const Painter paint = {canvas, accent, cx - 0.5f * kArtWidth * pixel, cy - 0.5f * kArtHeight * pixel, pixel};
    const Moves moves = movesFor(state, pose);
    switch (pet) {
        case Pet::Cat: drawCat(paint, moves, pose.recordArmed); break;
        case Pet::Boombox: drawBoombox(paint, moves, pose.recordArmed); break;
        case Pet::Dog:
        case Pet::Unset: drawDog(paint, moves, pose.recordArmed); break;
    }
}

Rect PetPicker::cardRect(int card) {
    const float total = kCardCount * kCardWidth + (kCardCount - 1) * kCardGap;
    const float left = kPanel.centerX() - total * 0.5f;
    return {left + static_cast<float>(card) * (kCardWidth + kCardGap), kCardTop, kCardWidth, kCardHeight};
}

bool PetPicker::claim(App& app, Touch& touch) {
    touch.zone = Zone::Blocked;
    for (int card = 0; card < kCardCount; ++card) {
        if (!cardRect(card).contains(touch.x, touch.y)) continue;
        touch.zone = Zone::PetCard;
        touch.index = card;
        app.ui.petCursor = card;
    }
    // Beside the panel closes it, but only when there is a mascot to go back to.
    if (!kPanel.contains(touch.x, touch.y) && app.ui.pet != Pet::Unset) touch.zone = Zone::HelpClose;
    return true;
}

void PetPicker::update(App& app, double dt) {
    UiState& ui = app.ui;
    const bool fresh = ui.petPickerAge <= 0.0f;
    ui.petPickerAge += static_cast<float>(dt);
    if (fresh) return;  // the press that opened the panel is not an answer

    Input& input = app.input();
    ui.petCursor = ((ui.petCursor + input.stepX()) % kCardCount + kCardCount) % kCardCount;
    if (input.pressed(Button::A)) {
        app.choosePet(kCards[ui.petCursor]);
        return;
    }
    if (ui.pet != Pet::Unset && input.pressed(Button::B | Button::StickR)) {
        ui.petPickerOpen = false;
        return;
    }
    // Act when the finger lifts, so the touch that picks cannot hit what is under the panel.
    for (const Touch& touch : input.touches()) {
        if (!touch.ended) continue;
        if (touch.zone == Zone::PetCard && cardRect(touch.index).contains(touch.x, touch.y)) {
            app.choosePet(kCards[touch.index]);
            return;
        }
        if (touch.zone == Zone::HelpClose) ui.petPickerOpen = false;
    }
}

void PetPicker::draw(App& app) {
    Canvas& canvas = app.canvas();
    const UiState& ui = app.ui;
    canvas.rect({0.0f, 0.0f, kScreenWidth, kScreenHeight}, kInk.withAlpha(150));
    canvas.outlineRoundRect(kPanel, 30.0f, 4.0f, kInk, kPaper);

    canvas.text(Font::Label, kTextTitle, "are you a dog person or a cat person?", kPanel.centerX(), kPanel.y + 56.0f,
                kInk, AlignX::Center);
    canvas.text(Font::Label, kTextSmall, "your pick lives in the corner and dances to your beat", kPanel.centerX(),
                kPanel.y + 98.0f, kInkSoft, AlignX::Center);

    for (int card = 0; card < kCardCount; ++card) {
        const Rect area = cardRect(card);
        const bool selected = card == ui.petCursor;
        if (selected) {
            canvas.outlineRoundRect({area.x - 4.0f, area.y - 4.0f, area.w + 8.0f, area.h + 8.0f}, 28.0f, 7.0f,
                                    app.accent(), kWhite);
        } else {
            canvas.outlineRoundRect(area, 24.0f, 3.0f, kInk, kPaperDim);
        }

        // The one under the cursor shows off, the others wait and blink.
        MascotState state;
        state.blink = ui.mascot.blink;
        MascotPose pose;
        pose.time = ui.time;
        if (selected) {
            pose.playing = true;
            pose.beat = static_cast<float>(std::fmod(ui.time * 1.8, 1.0));
        }
        drawMascot(canvas, kCards[card], state, pose, app.accent(), area.centerX() + 4.0f, area.y + 124.0f, 9.0f);

        canvas.text(Font::Label, kTextTitle, kCardLabels[card], area.centerX(), area.bottom() - 44.0f, kInk,
                    AlignX::Center);
        if (kCards[card] == ui.pet) {
            canvas.text(Font::Label, kTextSmall, "yours now", area.centerX(), area.y + 24.0f, kInkSoft, AlignX::Center);
        }
    }

    const float footer = kPanel.bottom() - 34.0f;
    canvas.text(Font::Label, kTextSmall, "touch one, or d-pad and a", kPanel.x + 40.0f, footer, kInkSoft);
    canvas.text(Font::Label, kTextSmall, "change your mind any time: zr + right stick click", kPanel.right() - 40.0f,
                footer, kInkSoft, AlignX::Right);
}

}  // namespace siu
