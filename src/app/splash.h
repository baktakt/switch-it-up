// The splash: the logo on paper while the app starts, then a short fade into
// the app. The four pads of the tile are hit one after the other, like a bar
// of four beats. Any button or touch skips it.
#pragma once

namespace siu {

class Canvas;

constexpr float kSplashSeconds = 1.6f;  // how long the logo stays once the app is ready
constexpr float kSplashFade = 0.3f;     // then it fades into the app

// age: seconds since the splash began. opacity: 1 while it shows, down to 0 as it fades.
void drawSplash(Canvas& canvas, float age, float opacity);

}  // namespace siu
