// Offline renderer: runs the engine without an audio device and writes WAV files.
//
//   siu-render --kits <directory>         write every built-in sound as its own file
//   siu-render --demo <file.wav> [bars]   render the demo beat (default 4 bars per pattern)
//
// Handy for sound design and for checking the engine on a machine without speakers.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/engine.h"
#include "core/files.h"
#include "core/kits.h"
#include "core/project.h"
#include "core/wav.h"

namespace {

int dumpKits(const std::string& directory) {
    if (!siu::makeDirectories(directory)) {
        std::fprintf(stderr, "cannot create %s\n", directory.c_str());
        return 1;
    }
    const siu::Kit kits[] = {siu::buildBlobKit(), siu::buildBoltKit()};
    for (const siu::Kit& kit : kits) {
        int number = 1;
        for (const siu::KitSound& sound : kit.sounds) {
            char name[128];
            std::snprintf(name, sizeof name, "%s/%s-%02d-%s.wav", directory.c_str(), kit.name.c_str(), number++,
                          sound.sample.name.c_str());
            if (!siu::saveWav16(name, sound.sample.data.data(), sound.sample.frames(), sound.sample.channels,
                                sound.sample.rate)) {
                std::fprintf(stderr, "cannot write %s\n", name);
                return 1;
            }
            std::printf("%s  %.2fs\n", name, static_cast<double>(sound.sample.frames()) / sound.sample.rate);
        }
    }
    return 0;
}

int renderDemo(const std::string& path, int barsPerPattern) {
    const siu::Kit blob = siu::buildBlobKit();
    const siu::Kit bolt = siu::buildBoltKit();
    siu::Engine engine;
    siu::assignKit(engine, 0, blob);
    siu::assignKit(engine, 1, bolt);
    siu::loadDemoProject(engine);

    const double framesPerBar = siu::kSampleRate * 60.0 / engine.tempo() * 4.0;
    const int barFrames = static_cast<int>(framesPerBar);
    const int block = 512;
    std::vector<float> audio;
    std::vector<float> buffer(block * 2);

    auto renderFrames = [&](int frames) {
        while (frames > 0) {
            const int count = frames < block ? frames : block;
            engine.render(buffer.data(), count);
            audio.insert(audio.end(), buffer.begin(), buffer.begin() + count * 2);
            frames -= count;
        }
    };

    engine.play();
    renderFrames(barFrames * barsPerPattern - barFrames / 2);
    engine.requestPattern(1);  // lands on the next bar line
    renderFrames(barFrames / 2 + barFrames * barsPerPattern);
    engine.stop();
    renderFrames(siu::kSampleRate * 2);  // let the tails ring out

    if (!siu::saveWav16(path, audio.data(), static_cast<int>(audio.size() / 2), 2, siu::kSampleRate)) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return 1;
    }
    std::printf("%s  %.1fs\n", path.c_str(), static_cast<double>(audio.size()) / 2.0 / siu::kSampleRate);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--kits") == 0) return dumpKits(argv[2]);
    if (argc >= 3 && std::strcmp(argv[1], "--demo") == 0) {
        return renderDemo(argv[2], argc >= 4 ? std::atoi(argv[3]) : 4);
    }
    std::fprintf(stderr, "usage:\n  siu-render --kits <directory>\n  siu-render --demo <file.wav> [bars]\n");
    return 2;
}
