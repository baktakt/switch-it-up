// The mascot in the corner of the top bar and the panel where the player
// picks it: a dog, a cat, or a little boombox for those who are neither.
#pragma once

#include "app/app.h"

namespace siu {

// What the music is doing, which is what the mascot dances to.
struct MascotPose {
    bool playing = false;
    bool recordArmed = false;
    float beat = 0.0f;  // 0..1 inside the current beat while playing
    double time = 0.0;  // seconds, for moves that do not follow the beat
};

// What the mascot is called: pepper the dog, miso the cat, boomer the boombox.
const char* petCallName(Pet pet);

// Draws the mascot centred on cx, cy. One pixel of its art covers `pixel`
// pixels of the screen: the art is 22 wide and 20 high.
void drawMascot(Canvas& canvas, Pet pet, const MascotState& state, const MascotPose& pose, Color accent, float cx,
                float cy, float pixel);

// "Are you a dog person or a cat person?" Shown on the first start and
// whenever the player asks for it.
class PetPicker {
public:
    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

    static Rect cardRect(int card);  // 0 dog, 1 cat, 2 neither
};

}  // namespace siu
