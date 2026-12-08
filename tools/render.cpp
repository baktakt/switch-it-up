// Offline renderer: runs the engine without an audio device and writes WAV files.
//
//   siu-render --kits <directory>         write every built-in sound as its own file
//   siu-render --demo <file.wav> [bars]   render the demo beat (default 4 bars per pattern)
//   siu-render --drift <file.wav> [secs] [drone sound] [bell sound]
//                                         render the ambient machine: a drone, fireflies, a key
//                                         change and then the demo beat on top (default 40 s).
//                                         The sounds go by name: organ, glass ...
//   siu-render --sway <file.wav> [chord sound] [note sound]
//                                         render the instrument for two hands: chords, a strum, notes by
//                                         hand, and then an arpeggio over the demo beat (about 43 s)
//
// Handy for sound design and for checking the engine on a machine without speakers.
#include <chrono>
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

// The number of a drone or bell sound, from its name or from the number itself. -1 when there is none like it.
int soundNumber(const char* text, int count, const char* (*nameOf)(int)) {
    for (int index = 0; index < count; ++index) {
        if (std::strcmp(text, nameOf(index)) == 0) return index;
    }
    char* end = nullptr;
    const long number = std::strtol(text, &end, 10);
    return end != text && *end == '\0' && number >= 0 && number < count ? static_cast<int>(number) : -1;
}

int renderDrift(const std::string& path, int seconds, int droneSound, int bellSound) {
    const siu::Kit blob = siu::buildBlobKit();
    const siu::Kit bolt = siu::buildBoltKit();
    siu::Engine engine;
    siu::assignKit(engine, 0, blob);
    siu::assignKit(engine, 1, bolt);
    siu::loadDemoProject(engine);

    // C minor is the key of the demo beat, which plays along later on.
    siu::Drift& drift = engine.drift();
    drift.setKey(0);    // c
    drift.setScale(1);  // minor
    drift.setOctave(1);
    drift.setFireflies(4);
    drift.setDroneSound(droneSound);
    drift.setBellSound(bellSound);
    drift.setOn(true);

    const int block = 512;
    std::vector<float> audio;
    std::vector<float> buffer(block * 2);
    double renderSeconds = 0.0;
    auto renderFrames = [&](int frames) {
        while (frames > 0) {
            const int count = frames < block ? frames : block;
            const auto start = std::chrono::steady_clock::now();
            engine.render(buffer.data(), count);
            renderSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            audio.insert(audio.end(), buffer.begin(), buffer.begin() + count * 2);
            frames -= count;
        }
    };

    const int quarter = seconds * siu::kSampleRate / 4;
    renderFrames(quarter);
    drift.setKey(8);  // a flat, g# in the app: the drone glides down there
    drift.setOctave(0);
    drift.setScale(3);  // lydian, which has the same seven notes there
    renderFrames(quarter);
    drift.setKey(0);
    drift.setOctave(1);
    drift.setScale(1);
    engine.play();  // drums on top
    renderFrames(quarter);
    engine.stop();
    drift.setOn(false);
    renderFrames(quarter + 6 * siu::kSampleRate);

    if (!siu::saveWav16(path, audio.data(), static_cast<int>(audio.size() / 2), 2, siu::kSampleRate)) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return 1;
    }
    const double length = static_cast<double>(audio.size()) / 2.0 / siu::kSampleRate;
    std::printf("%s  %s drone, %s bells, %.1fs, rendered in %.0f ms (%.1f%% of real time on this machine)\n",
                path.c_str(), siu::drift::droneSoundName(droneSound), siu::drift::bellSoundName(bellSound), length,
                renderSeconds * 1000.0, 100.0 * renderSeconds / length);
    return 0;
}

// A short piece on sway, played the way two hands would: one holds chords,
// the other strums and plucks, and both rise and fall.
int renderSway(const std::string& path, int chordSound, int noteSound) {
    const siu::Kit blob = siu::buildBlobKit();
    const siu::Kit bolt = siu::buildBoltKit();
    siu::Engine engine;
    siu::assignKit(engine, 0, blob);
    siu::assignKit(engine, 1, bolt);
    siu::loadDemoProject(engine);
    // C minor is the key of the demo beat, which comes in halfway. Sway takes its key from drift.
    engine.drift().setKey(0);    // c
    engine.drift().setScale(1);  // minor

    siu::Sway& sway = engine.sway();
    sway.setChordSound(chordSound);
    sway.setNoteSound(noteSound);
    sway.setEcho(5);

    const int block = 500;
    std::vector<float> audio;
    std::vector<float> buffer(block * 2);
    double renderSeconds = 0.0;
    const int sixteenth = static_cast<int>(siu::kSampleRate * 60.0 / engine.tempo() / 4.0);
    // Renders `count` 16th notes.
    auto steps = [&](int count) {
        for (int frames = count * sixteenth; frames > 0; frames -= block) {
            const auto start = std::chrono::steady_clock::now();
            engine.render(buffer.data(), block);
            renderSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            audio.insert(audio.end(), buffer.begin(), buffer.end());
        }
    };
    // A finger across the reeds, low to high or back.
    auto strum = [&](int from, int to, float velocity, int gap) {
        const int direction = to >= from ? 1 : -1;
        for (int string = from, n = 0; string != to + direction; string += direction, ++n) {
            sway.pluck(string, velocity * (0.85f + 0.05f * static_cast<float>(n % 3)), n * gap);
        }
    };

    // Two chords on their own. The hand rises under the second one, which opens it up.
    sway.holdChord(0);
    steps(16);
    sway.holdChord(1);
    for (int i = 0; i < 16; ++i) {
        sway.setBloom(0.0f, -0.3f + static_cast<float>(i) / 12.0f);
        steps(1);
    }
    sway.setBloom(0.0f, 0.0f);

    // Four chords with notes by hand: a strum on the one, then the reeds under the fingers.
    const int chords[4] = {2, 3, 0, 1};
    const int tune[6] = {3, 5, 4, 6, 5, 7};
    for (int bar = 0; bar < 4; ++bar) {
        sway.holdChord(chords[bar]);
        strum(1, 7, 0.7f, 1300);
        steps(4);
        for (int n = 0; n < 6; ++n) {
            sway.setBloom(-0.4f + 0.25f * static_cast<float>(n), 0.0f);
            sway.pluck(tune[n], 0.55f + 0.1f * static_cast<float>(n % 3));
            steps(2);
        }
    }
    sway.setBloom(0.0f, 0.0f);

    // The beat comes in and an arpeggio follows it. The hand climbs the reeds and rises over eight bars.
    sway.setArp(1);
    sway.setPace(2);
    engine.play();
    const int verse[4] = {0, 1, 2, 3};
    for (int bar = 0; bar < 8; ++bar) {
        sway.holdChord(verse[bar % 4]);
        if (bar == 4) sway.setArp(3);
        for (int step = 0; step < 16; ++step) {
            const float along = static_cast<float>(bar * 16 + step) / 128.0f;
            sway.setHandStart(bar < 4 ? 2 + bar / 2 : 3 + (step / 4) % 3);
            sway.setBloom(-0.5f + 1.4f * along, -0.2f + 0.9f * along);
            sway.setLift(bar >= 6 ? 0.45f : 0.0f);
            sway.setShimmer(bar == 7 && step >= 8 ? 0.8f : 0.0f);
            steps(1);
        }
    }

    // The beat stops. One last strum on the home chord, with a shake, and the echo rings out.
    engine.stop();
    sway.setArp(0);
    sway.setLift(0.0f);
    sway.setBloom(0.3f, 0.2f);
    sway.holdChord(0);
    strum(0, 9, 0.8f, 1700);
    sway.setShimmer(0.7f);
    steps(12);
    sway.setShimmer(0.0f);
    steps(12);
    sway.releaseChord();
    steps(24);

    if (!siu::saveWav16(path, audio.data(), static_cast<int>(audio.size() / 2), 2, siu::kSampleRate)) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return 1;
    }
    const double length = static_cast<double>(audio.size()) / 2.0 / siu::kSampleRate;
    std::printf("%s  %s chords, %s notes, %.1fs, rendered in %.0f ms (%.1f%% of real time on this machine)\n",
                path.c_str(), siu::sway::chordSoundName(chordSound), siu::sway::noteSoundName(noteSound), length,
                renderSeconds * 1000.0, 100.0 * renderSeconds / length);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--kits") == 0) return dumpKits(argv[2]);
    if (argc >= 3 && std::strcmp(argv[1], "--demo") == 0) {
        return renderDemo(argv[2], argc >= 4 ? std::atoi(argv[3]) : 4);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--drift") == 0) {
        const int seconds = argc >= 4 ? std::atoi(argv[3]) : 40;
        const int droneSound =
            argc >= 5 ? soundNumber(argv[4], siu::drift::kNumDroneSounds, siu::drift::droneSoundName) : 0;
        const int bellSound =
            argc >= 6 ? soundNumber(argv[5], siu::drift::kNumBellSounds, siu::drift::bellSoundName) : 0;
        if (seconds >= 1 && seconds <= 3600 && droneSound >= 0 && bellSound >= 0) {
            return renderDrift(argv[2], seconds, droneSound, bellSound);
        }
    }
    if (argc >= 3 && std::strcmp(argv[1], "--sway") == 0) {
        const int chordSound =
            argc >= 4 ? soundNumber(argv[3], siu::sway::kNumChordSounds, siu::sway::chordSoundName) : 0;
        const int noteSound = argc >= 5 ? soundNumber(argv[4], siu::sway::kNumNoteSounds, siu::sway::noteSoundName) : 0;
        if (chordSound >= 0 && noteSound >= 0) return renderSway(argv[2], chordSound, noteSound);
    }
    std::fprintf(stderr,
                 "usage:\n  siu-render --kits <directory>\n  siu-render --demo <file.wav> [bars]\n"
                 "  siu-render --drift <file.wav> [seconds] [drone sound] [bell sound]\n"
                 "  siu-render --sway <file.wav> [chord sound] [note sound]\n"
                 "drone sounds:");
    for (int index = 0; index < siu::drift::kNumDroneSounds; ++index) {
        std::fprintf(stderr, " %s", siu::drift::droneSoundName(index));
    }
    std::fprintf(stderr, "\nbell sounds: ");
    for (int index = 0; index < siu::drift::kNumBellSounds; ++index) {
        std::fprintf(stderr, " %s", siu::drift::bellSoundName(index));
    }
    std::fprintf(stderr, "\nchord sounds:");
    for (int index = 0; index < siu::sway::kNumChordSounds; ++index) {
        std::fprintf(stderr, " %s", siu::sway::chordSoundName(index));
    }
    std::fprintf(stderr, "\nnote sounds: ");
    for (int index = 0; index < siu::sway::kNumNoteSounds; ++index) {
        std::fprintf(stderr, " %s", siu::sway::noteSoundName(index));
    }
    std::fprintf(stderr, "\n");
    return 2;
}
