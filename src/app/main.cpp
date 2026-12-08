// Entry point.
//
// On the Switch there are no arguments. On a desktop:
//
//   switch-it-up                      run the app in a window
//   switch-it-up --data <dir>         keep the project and samples in <dir>
//   switch-it-up --tour <dir>         play a scripted tour and save a picture of every screen
//   switch-it-up --film <dir>         play sway by a script and keep every picture and the sound,
//                                     for tools/film.py to make a video of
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
        } else if (std::strcmp(argv[i], "--film") == 0 && i + 1 < argc) {
            options.filmDir = argv[++i];
            options.headless = true;
        } else if (std::strcmp(argv[i], "--promo") == 0 && i + 1 < argc) {
            options.promoDir = argv[++i];
            options.headless = true;
        } else if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            options.dataDir = argv[++i];
        } else if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("usage: %s [--data <dir>] [--tour <dir>] [--film <dir>]\n", argv[0]);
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
