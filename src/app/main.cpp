// Entry point.
//
// On the Switch there are no arguments. On a desktop:
//
//   sway                              run the app in a window
//   sway --data <dir>                 keep the project and samples in <dir>
//   sway --tour <dir>                 play a scripted tour and save a picture of every screen
//
// The tour needs no display or sound card when SDL_VIDEODRIVER=dummy is set,
// which is how the automated checks look at the UI.
#define SDL_MAIN_HANDLED
#include <cstdio>
#include <cstring>

#include <SDL.h>

#include "app/app.h"

int main(int argc, char** argv) {
    SDL_SetMainReady();

    siu::AppOptions options;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--tour") == 0 && i + 1 < argc) {
            options.screenshotDir = argv[++i];
            options.headless = true;
        } else if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            options.dataDir = argv[++i];
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("usage: %s [--data <dir>] [--tour <dir>]\n", argv[0]);
            return 0;
        }
    }

    // The app owns the engine and its pattern memory: keep it off the stack.
    static siu::App app;
    const bool ok = app.init(options);
    if (ok) app.run();
    app.shutdown();
    return ok ? 0 : 1;
}
