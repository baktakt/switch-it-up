// Unit tests for everything that runs without a window or a console: the
// audio engine, the file formats and the input handling. No test framework
// needed: build the `siu-tests` target and run it, or use `ctest`.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app/input.h"
#include "app/motion.h"
#include "app/pad_grid.h"
#include "app/pet_sprites.h"
#include "app/quick_pads.h"
#include "app/sound_library.h"
#include "app/sway_player.h"
#include "core/audio_feed.h"
#include "core/audio_health.h"
#include "core/drift.h"
#include "core/engine.h"
#include "core/files.h"
#include "core/json.h"
#include "core/keys.h"
#include "core/kits.h"
#include "core/library.h"
#include "core/limiter.h"
#include "core/log.h"
#include "core/midi.h"
#include "core/pretend_renderer.h"
#include "core/project.h"
#include "core/settings.h"
#include "core/song_starter.h"
#include "core/songs.h"
#include "core/spsc_queue.h"
#include "core/wav.h"

namespace {

int failures = 0;
int checks = 0;

#define CHECK(condition)                                                         \
    do {                                                                         \
        ++checks;                                                                \
        if (!(condition)) {                                                      \
            ++failures;                                                          \
            std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                        \
    } while (0)

#define CHECK_EQ(actual, expected)                                                                               \
    do {                                                                                                         \
        ++checks;                                                                                                \
        const long long actualValue = static_cast<long long>(actual);                                            \
        const long long expectedValue = static_cast<long long>(expected);                                        \
        if (actualValue != expectedValue) {                                                                      \
            ++failures;                                                                                          \
            std::printf("  FAILED %s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #actual, actualValue, \
                        expectedValue);                                                                          \
        }                                                                                                        \
    } while (0)

using siu::Engine;
using siu::Limiter;
using siu::Sample;
using siu::Step;

// What the engine hands out is this many frames behind its clock: the limiter
// at the end of the mix needs that time. A pad hit on frame 0 is heard here.
const int kLate = Engine::kLatencyFrames;

Sample makeTone(int frames, float level = 0.5f, int channels = 1) {
    Sample sample;
    sample.name = "test";
    sample.channels = channels;
    sample.data.assign(static_cast<size_t>(frames * channels), level);
    return sample;
}

// One steady note, mono. It starts at zero, on its way up.
Sample makeSine(int frames, float hertz, float level) {
    Sample sample;
    sample.name = "sine";
    sample.data.resize(static_cast<size_t>(frames));
    for (int i = 0; i < frames; ++i) {
        const double phase = 2.0 * 3.14159265358979323846 * hertz * i / siu::kSampleRate;
        sample.data[static_cast<size_t>(i)] = level * static_cast<float>(std::sin(phase));
    }
    return sample;
}

Step hit(int velocity = 100, int pitch = 0) {
    Step step;
    step.velocity = static_cast<uint8_t>(velocity);
    step.pitch = static_cast<int8_t>(pitch);
    return step;
}

// Renders one frame at a time and returns the frames on which `pad` was triggered.
std::vector<int> triggerFrames(Engine& engine, int pad, int frames, int startFrame = 0) {
    std::vector<int> result;
    float out[2];
    uint32_t seen = engine.padTriggerCount(pad);
    for (int frame = 0; frame < frames; ++frame) {
        engine.render(out, 1);
        const uint32_t now = engine.padTriggerCount(pad);
        if (now != seen) {
            result.push_back(startFrame + frame);
            seen = now;
        }
    }
    return result;
}

void renderFrames(Engine& engine, int frames) {
    std::vector<float> out(static_cast<size_t>(frames) * 2);
    engine.render(out.data(), frames);
}

std::string tempDirectory() {
    const char* base = std::getenv("TMPDIR");
    std::string path = base ? base : "/tmp";
    path += "/siu-tests-" + std::to_string(static_cast<long long>(std::rand()));
    return path;
}

// ---------------------------------------------------------------------------

void testQueue() {
    siu::SpscQueue<int, 8> queue;
    int value = 0;
    CHECK(!queue.pop(value));
    for (int i = 0; i < 7; ++i) CHECK(queue.push(i));
    CHECK(!queue.push(99));  // one slot always stays free
    for (int i = 0; i < 7; ++i) {
        CHECK(queue.pop(value));
        CHECK_EQ(value, i);
    }
    CHECK(!queue.pop(value));
    CHECK(queue.push(42));
    CHECK(queue.pop(value));
    CHECK_EQ(value, 42);
}

void testWavRoundTrip() {
    std::vector<float> audio;
    for (int i = 0; i < 1000; ++i) {
        audio.push_back(std::sin(i * 0.05f) * 0.8f);
        audio.push_back(std::cos(i * 0.03f) * 0.6f);
    }
    const std::vector<uint8_t> bytes = siu::encodeWav16(audio.data(), 1000, 2, 44100);
    Sample sample;
    std::string error;
    CHECK(siu::parseWav(bytes.data(), bytes.size(), sample, &error));
    CHECK_EQ(sample.rate, 44100);
    CHECK_EQ(sample.channels, 2);
    CHECK_EQ(sample.frames(), 1000);
    float worst = 0.0f;
    for (size_t i = 0; i < audio.size() && i < sample.data.size(); ++i) {
        worst = std::max(worst, std::fabs(audio[i] - sample.data[i]));
    }
    CHECK(worst < 1.0f / 16000.0f);
}

std::vector<uint8_t> buildWav(uint16_t format, int channels, int rate, int bits, const std::vector<uint8_t>& data,
                              bool extensible = false, bool extraChunk = false) {
    std::vector<uint8_t> bytes;
    auto u16 = [&bytes](uint32_t v) {
        bytes.push_back(static_cast<uint8_t>(v & 0xFF));
        bytes.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto u32 = [&u16](uint32_t v) {
        u16(v & 0xFFFF);
        u16(v >> 16);
    };
    auto tag = [&bytes](const char* t) { bytes.insert(bytes.end(), t, t + 4); };

    tag("RIFF");
    u32(0);  // patched below
    tag("WAVE");
    if (extraChunk) {
        tag("LIST");
        u32(5);  // odd size: needs a padding byte
        for (int i = 0; i < 6; ++i) bytes.push_back('x');
    }
    tag("fmt ");
    u32(extensible ? 40 : 16);
    u16(extensible ? 0xFFFE : format);
    u16(static_cast<uint32_t>(channels));
    u32(static_cast<uint32_t>(rate));
    u32(static_cast<uint32_t>(rate * channels * bits / 8));
    u16(static_cast<uint32_t>(channels * bits / 8));
    u16(static_cast<uint32_t>(bits));
    if (extensible) {
        u16(22);
        u16(static_cast<uint32_t>(bits));
        u32(3);
        u16(format);  // sub-format GUID starts with the real format tag
        for (int i = 0; i < 14; ++i) bytes.push_back(0);
    }
    tag("data");
    u32(static_cast<uint32_t>(data.size()));
    bytes.insert(bytes.end(), data.begin(), data.end());
    const uint32_t riffSize = static_cast<uint32_t>(bytes.size() - 8);
    bytes[4] = static_cast<uint8_t>(riffSize & 0xFF);
    bytes[5] = static_cast<uint8_t>((riffSize >> 8) & 0xFF);
    bytes[6] = static_cast<uint8_t>((riffSize >> 16) & 0xFF);
    bytes[7] = static_cast<uint8_t>((riffSize >> 24) & 0xFF);
    return bytes;
}

void testWavFormats() {
    Sample sample;

    // 8-bit unsigned mono: 0 is -1, 128 is silence, 255 is almost +1
    auto bytes = buildWav(1, 1, 22050, 8, {0, 128, 255});
    CHECK(siu::parseWav(bytes.data(), bytes.size(), sample));
    CHECK_EQ(sample.frames(), 3);
    CHECK(std::fabs(sample.data[0] + 1.0f) < 1e-6f);
    CHECK(std::fabs(sample.data[1]) < 1e-6f);
    CHECK(sample.data[2] > 0.99f);

    // 24-bit signed stereo behind an odd-sized LIST chunk
    bytes = buildWav(1, 2, 48000, 24, {0x00, 0x00, 0x40, 0x00, 0x00, 0xC0}, false, true);
    CHECK(siu::parseWav(bytes.data(), bytes.size(), sample));
    CHECK_EQ(sample.channels, 2);
    CHECK_EQ(sample.frames(), 1);
    CHECK(std::fabs(sample.data[0] - 0.5f) < 1e-6f);
    CHECK(std::fabs(sample.data[1] + 0.5f) < 1e-6f);

    // 32-bit float in a WAVE_FORMAT_EXTENSIBLE header
    const float values[2] = {0.25f, -0.75f};
    std::vector<uint8_t> raw(sizeof values);
    std::memcpy(raw.data(), values, sizeof values);
    bytes = buildWav(3, 1, 96000, 32, raw, true);
    CHECK(siu::parseWav(bytes.data(), bytes.size(), sample));
    CHECK_EQ(sample.rate, 96000);
    CHECK_EQ(sample.frames(), 2);
    CHECK(std::fabs(sample.data[0] - 0.25f) < 1e-6f);
    CHECK(std::fabs(sample.data[1] + 0.75f) < 1e-6f);

    // Six channels: only the first two are kept
    bytes = buildWav(1, 6, 48000, 16, std::vector<uint8_t>(24, 0x10));
    CHECK(siu::parseWav(bytes.data(), bytes.size(), sample));
    CHECK_EQ(sample.channels, 2);
    CHECK_EQ(sample.frames(), 2);

    // The length limit truncates long files
    siu::WavLimits limits;
    limits.maxSeconds = 0.5;
    bytes = buildWav(1, 1, 8000, 8, std::vector<uint8_t>(8000, 128));
    CHECK(siu::parseWav(bytes.data(), bytes.size(), sample, nullptr, limits));
    CHECK_EQ(sample.frames(), 4000);
}

void testWavRejectsBadInput() {
    Sample sample;
    std::string error;
    const uint8_t junk[] = "this is not a wav file at all, just text";
    CHECK(!siu::parseWav(junk, sizeof junk, sample, &error));
    CHECK(!error.empty());
    CHECK(!siu::parseWav(nullptr, 0, sample));

    // Unsupported encodings (4 is not PCM or float, 12 bits is not a size we read)
    auto bytes = buildWav(2, 1, 44100, 4, {1, 2, 3, 4});
    CHECK(!siu::parseWav(bytes.data(), bytes.size(), sample));
    bytes = buildWav(1, 1, 44100, 12, {1, 2, 3, 4});
    CHECK(!siu::parseWav(bytes.data(), bytes.size(), sample));
    bytes = buildWav(1, 0, 44100, 16, {1, 2, 3, 4});
    CHECK(!siu::parseWav(bytes.data(), bytes.size(), sample));

    // Every truncation of a valid file must fail cleanly or decode fewer frames, never crash
    bytes = buildWav(1, 2, 44100, 16, std::vector<uint8_t>(64, 7), false, true);
    for (size_t length = 0; length < bytes.size(); ++length) {
        Sample partial;
        siu::parseWav(bytes.data(), length, partial);
    }
    CHECK(true);
}

void checkKit(const siu::Kit& kit) {
    CHECK_EQ(kit.sounds.size(), siu::kPadsPerBank);
    for (const siu::KitSound& sound : kit.sounds) {
        const Sample& sample = sound.sample;
        CHECK(!sample.name.empty());
        CHECK_EQ(sample.rate, siu::kSampleRate);
        CHECK(sample.frames() > 1000);
        CHECK(sample.frames() < siu::kSampleRate * 3);
        float peak = 0.0f;
        bool finite = true;
        for (float v : sample.data) {
            finite = finite && std::isfinite(v);
            peak = std::max(peak, std::fabs(v));
        }
        CHECK(finite);
        CHECK(peak > 0.2f);
        CHECK(peak <= 1.0f);
        // No clicks: every sound starts and ends in silence
        CHECK(std::fabs(sample.data.front()) < 0.01f);
        CHECK(std::fabs(sample.data.back()) < 0.01f);
        if (!finite || peak <= 0.2f) std::printf("    (sound: %s %s)\n", kit.name.c_str(), sample.name.c_str());
    }
}

void testKits() {
    checkKit(siu::buildBlobKit());
    checkKit(siu::buildBoltKit());
}

void testSettings() {
    using siu::Pet;
    siu::Settings settings;
    CHECK(settings.pet == Pet::Unset);

    // Every answer survives a trip through the file format.
    for (Pet pet : {Pet::Unset, Pet::Dog, Pet::Cat, Pet::Boombox}) {
        settings.pet = pet;
        siu::Settings read;
        read.pet = Pet::Cat;
        CHECK(siu::parseSettings(read, siu::serializeSettings(settings)));
        CHECK(read.pet == pet);
    }

    // Lines from a newer version and values nobody knows are skipped.
    CHECK(siu::parseSettings(settings, "switch-it-up settings 2\nvolume 11\npet cat\n"));
    CHECK(settings.pet == Pet::Cat);
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\npet hamster\n"));
    CHECK(settings.pet == Pet::Unset);
    CHECK(!siu::parseSettings(settings, "pet dog\n"));
    CHECK(!siu::parseSettings(settings, ""));
    CHECK(settings.pet == Pet::Unset);

    // The sound buffer a device needed: kept next to the mascot, and only sizes the app would pick itself.
    CHECK(settings.audioBuffer == 0);
    CHECK(siu::serializeSettings(settings).find("audio-buffer") == std::string::npos);
    for (int frames : {256, 512, 1024, 2048, 4096}) {
        settings.pet = Pet::Cat;
        settings.audioBuffer = frames;
        siu::Settings read;
        CHECK(siu::parseSettings(read, siu::serializeSettings(settings)));
        CHECK_EQ(read.audioBuffer, frames);
        CHECK(read.pet == Pet::Cat);
    }
    for (const char* odd : {"0", "-1024", "1000", "128", "8192", "4294968320", "1024x", "loud", ""}) {
        CHECK(
            siu::parseSettings(settings, std::string("switch-it-up settings 1\npet dog\naudio-buffer ") + odd + "\n"));
        CHECK_EQ(settings.audioBuffer, 0);
        CHECK(settings.pet == Pet::Dog);
    }
    settings.audioBuffer = 1000;  // never written: a file must not hold a size the app would refuse
    CHECK(siu::serializeSettings(settings).find("audio-buffer") == std::string::npos);
    settings.audioBuffer = 0;

    // The way sound gets to the console: only a player writes that line, by hand, and only
    // "buffered" changes anything. The app keeps the line when it writes the file again.
    CHECK(!settings.audioBuffered);
    CHECK(siu::serializeSettings(settings).find("audio-output") == std::string::npos);
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\npet cat\naudio-output buffered\naudio-buffer 2048\n"));
    CHECK(settings.audioBuffered);
    CHECK(settings.pet == Pet::Cat);
    CHECK_EQ(settings.audioBuffer, 2048);
    {
        siu::Settings read;
        CHECK(siu::parseSettings(read, siu::serializeSettings(settings)));
        CHECK(read.audioBuffered);
        CHECK(read.pet == Pet::Cat);
        CHECK_EQ(read.audioBuffer, 2048);
    }
    for (const char* other : {"direct", "sdl", "Buffered", "buffered-ish", "1", ""}) {
        CHECK(siu::parseSettings(settings,
                                 std::string("switch-it-up settings 1\npet dog\naudio-output ") + other + "\n"));
        CHECK(!settings.audioBuffered);
        CHECK(settings.pet == Pet::Dog);
    }
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\naudio-output buffered\n"));
    CHECK(siu::parseSettings(settings,
                             "switch-it-up settings 1\npet dog\n"));  // a file without the line: back to the usual
    CHECK(!settings.audioBuffered);
    // The pads that do not wait for the picture: on unless a player writes "quick-pads off", and the
    // app keeps that line too.
    CHECK(settings.quickPads);
    CHECK(siu::serializeSettings(settings).find("quick-pads") == std::string::npos);
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\npet cat\nquick-pads off\n"));
    CHECK(!settings.quickPads);
    CHECK(settings.pet == Pet::Cat);
    {
        siu::Settings read;
        CHECK(siu::parseSettings(read, siu::serializeSettings(settings)));
        CHECK(!read.quickPads);
        CHECK(read.pet == Pet::Cat);
    }
    for (const char* other : {"on", "Off", "no", "0", ""}) {
        CHECK(siu::parseSettings(settings, std::string("switch-it-up settings 1\nquick-pads ") + other + "\n"));
        CHECK(settings.quickPads);
    }
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\nquick-pads off\n"));
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\npet dog\n"));
    CHECK(settings.quickPads);
    // How the motion sensors are used, and whether a note can be felt: only written when it is not the usual.
    using siu::MotionMode;
    CHECK(settings.motion == MotionMode::On);
    CHECK(settings.rumble);
    CHECK(siu::serializeSettings(settings).find("motion") == std::string::npos);
    CHECK(siu::serializeSettings(settings).find("rumble") == std::string::npos);
    for (MotionMode mode :
         {MotionMode::Off, MotionMode::On, MotionMode::FlipLean, MotionMode::FlipRaise, MotionMode::FlipBoth}) {
        settings.motion = mode;
        settings.rumble = mode != MotionMode::FlipLean;
        siu::Settings read;
        CHECK(siu::parseSettings(read, siu::serializeSettings(settings)));
        CHECK(read.motion == mode);
        CHECK(read.rumble == settings.rumble);
    }
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\nmotion sideways\nrumble maybe\n"));
    CHECK(settings.motion == MotionMode::On);
    CHECK(settings.rumble);
    CHECK(siu::parseSettings(settings, "switch-it-up settings 1\nmotion off\nrumble off\nmotion\n"));
    CHECK(settings.motion == MotionMode::Off);
    CHECK(!settings.rumble);

    const std::string path = "siu-test-settings.txt";
    settings.pet = Pet::Dog;
    settings.audioBuffer = 2048;
    settings.audioBuffered = true;
    settings.motion = MotionMode::FlipBoth;
    CHECK(siu::saveSettings(settings, path));
    siu::Settings loaded;
    CHECK(siu::loadSettings(loaded, path));
    CHECK(loaded.pet == Pet::Dog);
    CHECK_EQ(loaded.audioBuffer, 2048);
    CHECK(loaded.audioBuffered);
    CHECK(loaded.motion == MotionMode::FlipBoth);
    std::remove(path.c_str());
    CHECK(!siu::loadSettings(loaded, path));
    CHECK(loaded.pet == Pet::Unset);
    CHECK_EQ(loaded.audioBuffer, 0);
    CHECK(!loaded.audioBuffered);
    CHECK(loaded.motion == MotionMode::On);
}

// A sound card for AudioHealth: it asks for `buffer` frames at a time and takes `share` of real
// time, while the app looks 60 times a second, as it does once per frame. `jitter` moves every
// request by up to that many seconds, the way a busy device does.
struct CardModel {
    double clock = 0.0;        // the app's time
    double nextRequest = 0.0;  // when the card asks next
    uint64_t asked = 0;        // frames asked for so far
    uint64_t markFrames = 0;   // the latest request: frames asked for before it...
    double markTime = 0.0;     // ...and when it came
    bool any = false;
    uint32_t noise = 12345;

    // Runs for `seconds` and returns how many times the alarm was raised.
    int run(siu::AudioHealth& health, double share, double seconds, int buffer = 1024, double jitter = 0.0) {
        int alarms = 0;
        const double period = buffer / (share * siu::kSampleRate);
        if (nextRequest < clock) nextRequest = clock;
        for (const double end = clock + seconds; clock < end; clock += 1.0 / 60.0) {
            while (nextRequest <= clock) {
                noise = noise * 1664525u + 1013904223u;
                markFrames = asked;
                markTime = nextRequest + jitter * (static_cast<double>(noise >> 8) / 16777216.0);
                any = true;
                asked += static_cast<uint64_t>(buffer);
                nextRequest += period;
            }
            if (any && health.update(markFrames, markTime, clock)) ++alarms;
        }
        return alarms;
    }
};

void testAudioHealth() {
    using siu::AudioHealth;
    CHECK(siu::validAudioBuffer(256) && siu::validAudioBuffer(1024) && siu::validAudioBuffer(4096));
    CHECK(!siu::validAudioBuffer(0) && !siu::validAudioBuffer(128) && !siu::validAudioBuffer(1000) &&
          !siu::validAudioBuffer(8192) && !siu::validAudioBuffer(-1024));

    // A healthy card: an hour without an alarm and a share of 1, whatever the buffer size,
    // also when its requests come up to 5 ms late (the console's renderer ticks every 5 ms).
    for (int buffer : {256, 512, 1024, 2048, 4096}) {
        for (double jitter : {0.0, 0.005}) {
            AudioHealth health;
            CardModel card;
            card.clock = 100.0;
            CHECK_EQ(card.run(health, 1.0, 3600.0, buffer, jitter), 0);
            CHECK(health.windows() > 1500);
            CHECK_EQ(health.shortWindows(), 0);
            CHECK(health.lowestShare() > 0.995 && health.latestShare() < 1.005);
        }
    }
    // A card whose clock is a little off is still healthy.
    for (double share : {0.995, 1.005}) {
        AudioHealth health;
        CardModel card;
        CHECK_EQ(card.run(health, share, 600.0, 1024, 0.005), 0);
    }

    // What 512 frames do on the console, by the model of its driver: 85% of real time.
    // The alarm comes after the first window, which is not judged, and three short ones.
    {
        AudioHealth health;
        CardModel card;
        card.clock = 5.0;
        card.asked = 12345;
        CHECK_EQ(card.run(health, 0.853, 7.9, 512), 0);
        CHECK_EQ(card.run(health, 0.853, 0.3, 512), 1);
        CHECK(health.latestShare() > 0.84 && health.latestShare() < 0.87);
        CHECK(health.lowestShare() < 0.87);
        CHECK_EQ(health.shortWindows(), 3);
        // It keeps saying so for as long as it lasts, once for every three windows.
        CHECK_EQ(card.run(health, 0.853, 12.2, 512), 2);
        // After the card was opened again with a larger buffer everything starts over.
        health.reset();
        CHECK_EQ(health.windows(), 0);
        CHECK(health.lowestShare() == 1.0);
        CHECK_EQ(card.run(health, 1.0, 60.0, 1024), 0);
        CHECK_EQ(health.shortWindows(), 0);
    }

    // A few late buffers a second are enough: 2% short, also with the largest buffer.
    for (int buffer : {512, 4096}) {
        AudioHealth health;
        CardModel card;
        CHECK_EQ(card.run(health, 0.98, 8.5, buffer), 1);
    }

    // One bad moment is not a reason to change anything: a second and a half at half speed
    // touches two windows at most, and then all is fine again.
    {
        AudioHealth health;
        CardModel card;
        CHECK_EQ(card.run(health, 1.0, 10.0), 0);
        for (int moment = 0; moment < 5; ++moment) {
            CHECK_EQ(card.run(health, 0.5, 1.5), 0);
            CHECK_EQ(card.run(health, 1.0, 10.0 + moment * 0.37), 0);
        }
        CHECK(health.shortWindows() >= 5 && health.shortWindows() <= 10);
        CHECK(health.lowestShare() < 0.9);
    }

    // The console sleeps, or the app stands still while it loads a file: the clock runs on,
    // the card asks for nothing, and none of that is the card's fault.
    {
        AudioHealth health;
        CardModel card;
        CHECK_EQ(card.run(health, 1.0, 5.0), 0);
        for (int nap = 0; nap < 10; ++nap) {
            card.clock += 1.0 + nap * 3.0;  // from a second to half a minute
            CHECK_EQ(card.run(health, 1.0, 1.7), 0);
        }
        CHECK_EQ(health.shortWindows(), 0);
        CHECK_EQ(card.run(health, 1.0, 30.0), 0);
        CHECK_EQ(health.shortWindows(), 0);
    }

    // A counter or a clock that starts again is no alarm either.
    {
        AudioHealth health;
        CardModel card;
        card.clock = 50.0;
        card.asked = 1000000;
        CHECK_EQ(card.run(health, 1.0, 5.0), 0);
        card.asked = 0;
        CHECK_EQ(card.run(health, 1.0, 5.0), 0);
        card.clock = 1.0;
        card.nextRequest = 1.0;
        CHECK_EQ(card.run(health, 1.0, 9.0), 0);
        CHECK_EQ(health.shortWindows(), 0);
    }
}

// The clock that counts the console's ticks. `Wakes` plays a console and a thread: the
// console ticks every `tickLength`, and the thread wakes up for a tick `lateness()` after
// it, when ticks may already have gone by. It counts the wake-ups at which the clock
// said something else than what happened.
struct Wakes {
    siu::TickClock clock;
    double tickLength = 5000000.0;  // nanoseconds, and not quite what the clock was told
    double start = 123456789.0;
    long long tick = 0;      // the tick that wakes the thread next
    long long reached = -1;  // the latest tick there had been at the latest wake-up
    long long wrong = 0;
    long long late = 0;  // wake-ups that found more than one tick gone

    template <typename Lateness>
    void run(long long wakeUps, Lateness lateness) {
        for (long long i = 0; i < wakeUps; ++i) {
            const double at = start + static_cast<double>(tick) * tickLength + lateness();
            const int said = clock.wake(static_cast<uint64_t>(at));
            const long long now = static_cast<long long>(std::floor((at - start) / tickLength));
            const long long gone = reached < 0 ? 1 : now - reached;
            if (said != gone) ++wrong;
            if (gone > 1) ++late;
            reached = now;
            tick = now + 1;  // the thread sleeps until the first tick after this wake-up
        }
    }
};

void testTickClock() {
    const double ms = 1000000.0;
    uint32_t noise = 2024;
    const auto random = [&noise] {  // 0 to 1
        noise = noise * 1664525u + 1013904223u;
        return static_cast<double>(noise >> 8) / 16777216.0;
    };

    // A thread that is woken a moment after every tick: one tick per wake-up, for hours.
    {
        Wakes wakes;
        wakes.run(2000000, [&] { return 0.02 * ms + 0.1 * ms * random(); });
        CHECK_EQ(wakes.wrong, 0);
        CHECK_EQ(wakes.late, 0);
        CHECK_EQ(wakes.tick, 2000000);
    }
    // The console's clock and the device's are never quite the same: 200 parts in a million
    // either way add up to a whole tick within half a minute, and must not be counted as one.
    for (double off : {-0.0002, 0.0002}) {
        Wakes wakes;
        wakes.tickLength *= 1.0 + off;
        wakes.run(2000000, [&] { return 0.02 * ms + 0.1 * ms * random(); });
        CHECK_EQ(wakes.wrong, 0);
        CHECK_EQ(wakes.late, 0);
    }
    // A wake-up that is late, but still before the next tick, is one tick. One that comes
    // after the next tick or the ones after that is two or more, and is counted as that.
    // (In the last eighth of a tick the clock takes the next tick as gone already. Sound
    // handed over that late would hardly be in time for it.)
    for (double off : {-0.0002, 0.0, 0.0002}) {
        Wakes wakes;
        wakes.tickLength *= 1.0 + off;
        wakes.run(1000000, [&] {
            const double dice = random();
            if (dice < 0.90) return 0.02 * ms + 0.2 * ms * random();
            const double within = 0.02 * ms + 0.8 * wakes.tickLength * random();
            if (dice < 0.95) return within;                                         // late, within its tick
            return within + (1.0 + std::floor(3.0 * random())) * wakes.tickLength;  // one to three ticks late
        });
        CHECK_EQ(wakes.wrong, 0);
        CHECK(wakes.late > 40000);
    }
    // After a pause every tick of it is counted, and the count is right again at once.
    {
        siu::TickClock clock;
        uint64_t now = 50 * 1000000000ull;
        CHECK_EQ(clock.wake(now), 1);  // the first: nothing to compare with
        for (int i = 0; i < 100; ++i) CHECK_EQ(clock.wake(now += 5000000), 1);
        CHECK_EQ(clock.wake(now += 3 * 1000000000ull), 600);
        for (int i = 0; i < 100; ++i) CHECK_EQ(clock.wake(now += 5000000), 1);
        CHECK_EQ(clock.wake(now += 15000000), 3);
        CHECK_EQ(clock.wake(now += 5000000), 1);
        // A day of sleep does not overflow anything.
        CHECK_EQ(clock.wake(now += 86400ull * 1000000000ull), 86400 * 200);
        CHECK_EQ(clock.wake(now += 5000000), 1);
        // A clock that runs backwards starts the count again.
        CHECK_EQ(clock.wake(now -= 1000000000ull), 1);
        CHECK_EQ(clock.wake(now += 5000000), 1);
        CHECK_EQ(clock.wake(now += 10000000), 2);
        clock.reset();
        CHECK_EQ(clock.wake(now += 700000000ull), 1);
    }
    // Another length of tick. And how far into the ticks after a wake-up a later moment is:
    // the thread asks that when it has handed its sound over, to know whether it was in time.
    {
        siu::TickClock clock(1000);
        CHECK_EQ(clock.passed(5000), 0);  // no wake-up yet
        CHECK_EQ(clock.wake(10), 1);
        CHECK_EQ(clock.passed(10), 0);
        CHECK_EQ(clock.passed(900), 0);
        CHECK_EQ(clock.passed(1009), 0);
        CHECK_EQ(clock.passed(1010), 1);
        CHECK_EQ(clock.passed(3500), 3);
        CHECK_EQ(clock.passed(5), 0);  // before the wake-up
        CHECK_EQ(clock.wake(1010), 1);
        CHECK_EQ(clock.wake(4015), 3);
        CHECK_EQ(clock.passed(4500), 0);
        CHECK_EQ(clock.passed(5100), 1);
        CHECK_EQ(clock.wake(5012), 1);
    }
}

// The audio thread for AudioFeed, with the pretend console in the place of the real one. At
// every tick the console wakes the thread, which fetches the news, asks the feed and hands
// over what the feed says: unless it is held up, and sleeps through the tick.
struct FeedThread {
    siu::PretendRenderer console;
    siu::AudioFeed feed;
    int room = 8;        // pieces the driver has free
    int held = 0;        // ticks the thread will still sleep through
    int missed = 0;      // ticks it slept through since its latest wake-up
    int lastHanded = 0;  // pieces handed over at the latest wake-up
    int mostAtOnce = 0;
    long long wakeUps = 0;
    // Wake-ups at which the feed's count of the ticks without sound was not the console's.
    long long countsDiffer = 0;
    int mostWaiting = 0;

    explicit FeedThread(int staleness = 0, siu::PretendRenderer::Fault fault = siu::PretendRenderer::Fault::None)
        : console(staleness, fault) {}

    void wake(int ticksGone) {
        lastHanded = feed.step(console.news(), ticksGone, room);
        mostAtOnce = std::max(mostAtOnce, lastHanded);
        if (feed.gaveUp() == siu::AudioFeed::GaveUp::No && feed.emptyTicks() != console.emptyTicks()) ++countsDiffer;
        ++wakeUps;
    }
    void handOver() {
        console.handOver(lastHanded);
        console.countEmptyTicks(feed.measured());
        mostWaiting = std::max(mostWaiting, console.waiting());
    }

    // Runs for `ticks` ticks. `holdUp()` is asked at every wake-up. When it says n, the thread
    // sleeps through the n ticks that follow. When it says -n, the thread is held up in the
    // middle of its work: n ticks go by before the pieces of this wake-up reach the console,
    // and the wake-up for those ticks is waiting for the thread when it is done.
    template <typename HoldUp>
    void run(long long ticks, HoldUp holdUp) {
        for (long long i = 0; i < ticks; ++i) {
            console.tick();
            if (held > 0) {
                --held;
                ++missed;
                continue;
            }
            wake(missed + 1);
            missed = 0;
            int hold = holdUp();
            while (hold < 0) {
                for (int tick = 0; tick < -hold; ++tick) console.tick();
                i += -hold;
                handOver();
                feed.lateHandOver(-hold);
                wake(-hold);
                hold = holdUp();
            }
            handOver();
            held = hold;
        }
    }
    void run(long long ticks) {
        run(ticks, [] { return 0; });
    }
    // A wake-up on time, and then one that comes `late` ticks late.
    void lateWake(int late) {
        bool first = true;
        run(late + 2, [&] {
            const int hold = first ? late : 0;
            first = false;
            return hold;
        });
    }
    // A wake-up on time whose pieces reach the console `late` ticks late, and the wake-up that follows at once.
    void slowTurn(int late) {
        bool first = true;
        run(1, [&] {
            const int hold = first ? -late : 0;
            first = false;
            return hold;
        });
    }
};

void testAudioFeedMeasures() {
    using siu::AudioFeed;
    using Fault = siu::PretendRenderer::Fault;

    // The console as the model has it: a piece is reported two ticks after it was handed
    // over. The feed finds that out with four pieces of its own, one at a time, and then
    // puts three on the way: the two the news hides, and one to spare.
    {
        FeedThread thread;
        CHECK(!thread.feed.measured());
        CHECK_EQ(thread.feed.ahead(), 0);
        thread.run(8);
        CHECK(!thread.feed.measured());
        CHECK_EQ(thread.feed.handed(), 4);
        CHECK_EQ(thread.mostAtOnce, 1);
        thread.run(1);
        CHECK(thread.feed.measured());
        CHECK_EQ(thread.feed.newsDelay(), 2);
        CHECK_EQ(thread.feed.shortestNewsDelay(), 2);
        CHECK_EQ(thread.feed.ahead(), 3);
        CHECK_EQ(thread.lastHanded, 3);
        CHECK_EQ(thread.feed.handed(), 7);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
    }
    // News that is a tick older takes a piece more. That is as many as the console holds.
    {
        FeedThread thread(1);
        thread.run(12);
        CHECK(!thread.feed.measured());
        thread.run(1);
        CHECK(thread.feed.measured());
        CHECK_EQ(thread.feed.newsDelay(), 3);
        CHECK_EQ(thread.feed.ahead(), 4);
        CHECK_EQ(thread.lastHanded, 4);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
    }
    // Older still, and no number of pieces the console holds has one to spare: not this way.
    {
        FeedThread thread(2);
        thread.run(100);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::TooLate);
        CHECK_EQ(thread.feed.newsDelay(), 4);
        CHECK_EQ(thread.feed.handed(), 4);
        CHECK_EQ(thread.feed.ahead(), 0);
        CHECK_EQ(thread.feed.step(thread.console.news(), 1, 8), 0);
    }

    // A probe that a late wake-up got in the way of says nothing, and is sent again.
    {
        FeedThread thread;
        thread.run(3);  // the first probe is done and the second is out
        thread.lateWake(1);
        for (int i = 0; i < 100 && !thread.feed.measured(); ++i) thread.run(1);
        CHECK(thread.feed.measured());
        CHECK_EQ(thread.feed.newsDelay(), 2);
        CHECK_EQ(thread.feed.shortestNewsDelay(), 2);
        CHECK_EQ(thread.feed.ahead(), 3);
        CHECK_EQ(thread.feed.handed(), 5 + 3);  // five probes for four measurements
    }
    // A thread that is late every single time cannot measure anything.
    {
        FeedThread thread;
        thread.run(200, [] { return 1; });
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::Unsteady);
        CHECK_EQ(thread.feed.handed(), AudioFeed::kProbeTries);
        CHECK(!thread.feed.measured());
    }
    // A console that never plays the probe.
    {
        FeedThread thread(0, Fault::Deaf);
        thread.run(AudioFeed::kProbeLimit);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        thread.run(1);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::NoAnswer);
        CHECK_EQ(thread.feed.handed(), 1);
    }
    // No room in the driver: the probe waits for it.
    {
        FeedThread thread;
        thread.room = 0;
        thread.run(50);
        CHECK_EQ(thread.feed.handed(), 0);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        thread.room = 8;
        thread.run(9);
        CHECK(thread.feed.measured());
        CHECK_EQ(thread.feed.newsDelay(), 2);
    }
    // The console may have counted before the feed came along, and its count may wrap.
    for (uint32_t before : {5u, 0xFFFFFFFCu, 0xFFFFFFFFu}) {
        FeedThread thread;
        thread.console = siu::PretendRenderer(0, Fault::None, before);
        thread.feed.reset(before);
        thread.run(100000);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        CHECK_EQ(thread.feed.ahead(), 3);
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        // Four probes, three pieces at once, a tick for the news of those to arrive, and one per tick since.
        CHECK_EQ(static_cast<uint32_t>(thread.feed.handed() - before), 4 + 3 + 100000 - 10);
    }
}

void testAudioFeedKeepsOneToSpare() {
    using siu::AudioFeed;

    for (int staleness : {0, 1}) {
        FeedThread thread(staleness);
        thread.run(40);
        CHECK(thread.feed.measured());
        const uint32_t handedBefore = thread.feed.handed();
        thread.console.forgetWaits();

        // All is well: one piece per tick, no tick without one, and every piece is played two
        // ticks after it was handed over. That is the 10 ms this way of playing costs.
        thread.run(200000);
        CHECK_EQ(thread.feed.handed() - handedBefore, 200000);
        CHECK_EQ(thread.mostAtOnce, thread.feed.ahead());  // only at the start
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        CHECK_EQ(thread.feed.lateWakes(), 0);
        CHECK_EQ(thread.console.shortestWait(), 2);
        CHECK_EQ(thread.console.longestWait(), 2);
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);

        // A wake-up that is one tick late is what the spare piece is for: nothing is heard,
        // however often it happens. The feed hands over two pieces the next time.
        uint32_t noise = 7;
        long long holdUps = 0;
        thread.run(200000, [&] {
            noise = noise * 1664525u + 1013904223u;
            const int hold = (noise >> 8) % 20 == 0 ? 1 : 0;
            holdUps += hold;
            return hold;
        });
        thread.run(10);
        CHECK(holdUps > 5000);
        CHECK_EQ(thread.feed.lateWakes(), holdUps);
        CHECK_EQ(thread.feed.latestWake(), 1);
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        CHECK_EQ(thread.feed.ahead(), 3 + staleness);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        // Even a thread that only ever wakes up for every other tick keeps the sound whole.
        thread.run(20000, [] { return 1; });
        thread.run(10);
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        CHECK_EQ(thread.countsDiffer, 0);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
        CHECK_EQ(thread.feed.pauses(), 0);
        CHECK_EQ(thread.feed.raised(), 0);
    }
}

void testAudioFeedCountsHoles() {
    using siu::AudioFeed;

    // Two ticks late is one tick without sound. The feed cannot prevent it, but it knows:
    // its count is the console's own. Far apart, such holes change nothing.
    {
        FeedThread thread;
        thread.run(40);
        for (int i = 1; i <= 8; ++i) {
            thread.lateWake(2);
            CHECK_EQ(thread.console.emptyTicks(), i);
            CHECK_EQ(thread.feed.emptyTicks(), i);
            CHECK_EQ(thread.feed.holes(), i);
            thread.run(AudioFeed::kTroubleWindow / 2);  // three holes take longer than the window
        }
        CHECK_EQ(thread.feed.lateWakes(), 8);
        CHECK_EQ(thread.feed.latestWake(), 2);
        CHECK_EQ(thread.feed.ahead(), 3);
        CHECK_EQ(thread.feed.raised(), 0);
        CHECK_EQ(thread.countsDiffer, 0);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
        // A longer hold-up is a longer hole, and still one hole.
        thread.lateWake(7);
        CHECK_EQ(thread.console.emptyTicks(), 8 + 6);
        CHECK_EQ(thread.feed.emptyTicks(), 8 + 6);
        CHECK_EQ(thread.feed.holes(), 9);
        CHECK_EQ(thread.feed.latestWake(), 7);
        CHECK_EQ(thread.countsDiffer, 0);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
    }

    // Three holes within ten seconds: the feed puts one more piece on the way, and what
    // made the holes no longer does.
    {
        FeedThread thread;
        thread.run(40);
        thread.lateWake(2);
        thread.run(500);
        thread.lateWake(2);
        thread.run(500);
        CHECK_EQ(thread.feed.ahead(), 3);
        thread.lateWake(2);
        CHECK_EQ(thread.feed.holes(), 3);
        CHECK_EQ(thread.feed.ahead(), 4);
        CHECK_EQ(thread.feed.raised(), 1);
        thread.run(20);
        thread.console.forgetWaits();
        for (int i = 0; i < 50; ++i) {
            thread.lateWake(2);
            thread.run(30);
        }
        CHECK_EQ(thread.console.emptyTicks(), 3);
        CHECK_EQ(thread.feed.emptyTicks(), 3);
        CHECK_EQ(thread.feed.holes(), 3);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        CHECK_EQ(thread.countsDiffer, 0);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
        // The price: every piece is on its way a tick longer.
        thread.console.forgetWaits();
        thread.run(1000);
        CHECK_EQ(thread.console.shortestWait(), 3);
        CHECK_EQ(thread.console.longestWait(), 3);

        // Holes all the same, with as many pieces on the way as the console holds: give up.
        thread.lateWake(3);
        thread.run(500);
        thread.lateWake(3);
        thread.run(500);
        CHECK_EQ(thread.feed.holes(), 5);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        thread.lateWake(3);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::Holes);
        CHECK_EQ(thread.feed.holes(), 6);
        CHECK_EQ(thread.feed.ahead(), 4);
        const uint32_t handed = thread.feed.handed();
        thread.run(100);
        CHECK_EQ(thread.feed.handed(), handed);
    }

    // The thread held up in the middle of its work, so that the pieces reach the console
    // late. One tick late is what the spare piece is for. Two ticks late is a tick without
    // sound, three are two.
    for (int staleness : {0, 1}) {
        FeedThread thread(staleness);
        thread.run(40);
        for (int i = 0; i < 20; ++i) {
            thread.slowTurn(1);
            thread.run(AudioFeed::kTroubleWindow);
        }
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        thread.slowTurn(2);
        thread.run(AudioFeed::kTroubleWindow);
        CHECK_EQ(thread.console.emptyTicks(), 1);
        CHECK_EQ(thread.feed.emptyTicks(), 1);
        CHECK_EQ(thread.feed.holes(), 1);
        thread.slowTurn(3);
        thread.run(AudioFeed::kTroubleWindow);
        CHECK_EQ(thread.console.emptyTicks(), 3);
        CHECK_EQ(thread.feed.emptyTicks(), 3);
        CHECK_EQ(thread.feed.holes(), 2);
        CHECK_EQ(thread.feed.ahead(), 3 + staleness);
        CHECK_EQ(thread.countsDiffer, 0);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
    }
    // A probe that left late says nothing either.
    {
        FeedThread thread;
        thread.slowTurn(1);
        for (int i = 0; i < 100 && !thread.feed.measured(); ++i) thread.run(1);
        CHECK(thread.feed.measured());
        CHECK_EQ(thread.feed.newsDelay(), 2);
        CHECK_EQ(thread.feed.shortestNewsDelay(), 2);
        CHECK_EQ(thread.feed.handed(), 5 + 3);
    }

    // Hold-ups of every kind, for a long time, and the feed's count of the ticks without
    // sound is the console's at every single wake-up: it never hears about them, it works
    // them out. That holds for both ages of the news, until the feed gives up.
    for (int staleness : {0, 1}) {
        for (uint32_t seed : {1u, 2u, 3u, 4u, 5u, 6u}) {
            FeedThread thread(staleness);
            uint32_t noise = seed;
            // Rare enough that the feed does not give up for a while, and now and then a burst.
            const auto holdUps = [&](uint32_t one) {
                noise = noise * 1664525u + 1013904223u;
                const uint32_t dice = (noise >> 8) % (one * 40);
                return dice < 20   ? 1
                       : dice < 24 ? 2
                       : dice < 26 ? 3
                       : dice < 27 ? 6
                       : dice < 37 ? -1
                       : dice < 40 ? -2
                       : dice < 41 ? -3
                                   : 0;
            };
            thread.run(100000, [&] { return holdUps(1500); });
            CHECK(thread.feed.measured());
            CHECK(thread.feed.lateWakes() > 0);
            thread.run(20000, [&] { return holdUps(1); });
            CHECK(thread.feed.holes() > 0);
            CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::Holes);
            CHECK_EQ(thread.countsDiffer, 0);
            CHECK_EQ(thread.feed.behind(), 0);
            CHECK_EQ(thread.feed.early(), 0);
            CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
            CHECK(thread.mostAtOnce <= AudioFeed::kMostAhead);
            CHECK(thread.wakeUps > 50000);
        }
    }

    // The app in the background, the console asleep: when the thread comes back after half
    // a second or a day, that was a pause and not a hole. It goes on where it was.
    {
        FeedThread thread;
        thread.run(40);
        for (int away : {AudioFeed::kPause, 2000, 17280000}) {
            const uint32_t handed = thread.feed.handed();
            thread.lateWake(away - 1);
            CHECK_EQ(thread.lastHanded, 3);                  // all at once: nothing is left on the way
            CHECK_EQ(thread.feed.handed() - handed, 1 + 3);  // and the one before the pause
            thread.run(1);
            CHECK_EQ(thread.lastHanded, 0);  // the news of the three is not in yet
            thread.run(50);
            CHECK_EQ(thread.feed.handed() - handed, 1 + 3 + 50);
        }
        CHECK_EQ(thread.feed.pauses(), 3);
        CHECK_EQ(thread.feed.holes(), 0);
        CHECK_EQ(thread.feed.emptyTicks(), 0);
        CHECK_EQ(thread.feed.lateWakes(), 0);
        CHECK_EQ(thread.feed.ahead(), 3);
        const uint32_t empty = thread.console.emptyTicks();
        thread.run(5000);
        CHECK_EQ(thread.console.emptyTicks(), empty);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        // The console's count is what the books expect, before and after.
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
        // Just short of a pause it is a hole, a long one.
        thread.lateWake(AudioFeed::kPause - 2);
        CHECK_EQ(thread.feed.holes(), 1);
        CHECK_EQ(thread.feed.emptyTicks(), AudioFeed::kPause - 1 - 2);
        thread.run(5000);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
    }
}

// The feed's books say how many pieces the console has left. The console's own count says
// it too, a little later. Everywhere else in these tests the two agree at every wake-up,
// because the pretend console works the way the books assume. Here it does not.
void testAudioFeedChecksItsBooks() {
    using siu::AudioFeed;
    using Fault = siu::PretendRenderer::Fault;
    const int every = siu::PretendRenderer::kSkipsEvery;

    // A console that plays nothing on a tick now and then, although it has pieces. No book
    // sees that coming, but its count gives it away at the next wake-up: it has a piece more
    // than it should. The first time is let go. Every time after that is a tick without
    // sound, and a hole. More pieces on the way do not help against this, so in the end the
    // feed gives up.
    {
        FeedThread thread(0, Fault::Skips);
        thread.run(every + 5);  // it has skipped once
        CHECK_EQ(thread.console.emptyTicks(), 1);
        CHECK_EQ(thread.feed.behind(), 1);
        CHECK_EQ(thread.feed.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        thread.run(every);  // twice
        CHECK_EQ(thread.console.emptyTicks(), 2);
        CHECK_EQ(thread.feed.behind(), 2);
        CHECK_EQ(thread.feed.emptyTicks(), 1);
        CHECK_EQ(thread.feed.holes(), 1);
        CHECK_EQ(thread.feed.ahead(), 3);
        thread.run(2 * every);  // four times: the third hole
        CHECK_EQ(thread.feed.emptyTicks(), 3);
        CHECK_EQ(thread.feed.holes(), 3);
        CHECK_EQ(thread.feed.ahead(), 4);
        CHECK_EQ(thread.feed.raised(), 1);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        thread.run(3 * every);  // seven times
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::Holes);
        CHECK_EQ(thread.feed.emptyTicks(), 6);
        CHECK_EQ(thread.feed.holes(), 6);
        CHECK_EQ(thread.feed.behind(), 7);
        CHECK_EQ(thread.feed.early(), 0);
        CHECK_EQ(thread.feed.lateWakes(), 0);
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
    }
    // Far enough apart, such ticks are counted and nothing else happens. Here it is the whole
    // console that stands still for a tick, its news included: what a wake-up that the
    // thread took for a tick, and that was none, looks like as well.
    {
        FeedThread thread;
        thread.run(100);
        for (uint32_t i = 1; i <= 10; ++i) {
            thread.wake(1);
            thread.handOver();
            thread.run(AudioFeed::kTroubleWindow);
            CHECK_EQ(thread.feed.behind(), i);
            CHECK_EQ(thread.feed.emptyTicks(), i - 1);
            CHECK_EQ(thread.feed.holes(), i - 1);
        }
        CHECK_EQ(thread.feed.early(), 0);
        CHECK_EQ(thread.feed.ahead(), 3);
        CHECK_EQ(thread.feed.raised(), 0);
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
    }
    // After a pause the books start again, and so does the piece that is let go.
    {
        FeedThread thread(0, Fault::Skips);
        thread.run(2 * every + 5);
        CHECK_EQ(thread.feed.holes(), 1);
        bool first = true;
        thread.run(AudioFeed::kPause + 10, [&] {
            const int hold = first ? AudioFeed::kPause : 0;
            first = false;
            return hold;
        });
        CHECK_EQ(thread.feed.pauses(), 1);
        CHECK_EQ(thread.feed.holes(), 1);
        const uint32_t behind = thread.feed.behind();
        thread.run(every);  // once more
        CHECK_EQ(thread.feed.behind(), behind + 1);
        CHECK_EQ(thread.feed.holes(), 1);
        thread.run(every);  // and again
        CHECK_EQ(thread.feed.behind(), behind + 2);
        CHECK_EQ(thread.feed.holes(), 2);
    }

    // News that is a tick older at some wake-ups and not at others. To the books that looks
    // like a piece that was not played, and at the next wake-up like one that was played too
    // soon. Nothing is wrong with the sound, and the feed must not find anything wrong either:
    // that is what the piece it lets go is for. The spare piece keeps the console fed.
    bool sawTwo = false;
    bool sawThree = false;
    for (uint32_t chance = 1; chance <= 60; ++chance) {
        FeedThread thread;
        thread.console = siu::PretendRenderer(0, Fault::Wavers, 0, chance);
        thread.run(30000);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        CHECK_EQ(thread.feed.emptyTicks(), 0);
        CHECK(thread.feed.behind() > 1000);  // it does see the news waver
        CHECK(thread.feed.early() > 1000);
        CHECK(thread.feed.behind() >= thread.feed.early() - 1);
        CHECK(thread.feed.behind() <= thread.feed.early() + 1);
        CHECK(thread.feed.newsDelay() == 2 || thread.feed.newsDelay() == 3);
        CHECK_EQ(thread.feed.ahead(), thread.feed.newsDelay() + 1);  // the oldest news it measured decides
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
        sawTwo = sawTwo || thread.feed.newsDelay() == 2;
        sawThree = sawThree || thread.feed.newsDelay() == 3;
    }
    CHECK(sawTwo);  // four probes that all met fresh news: the harder case, with a piece less
    CHECK(sawThree);
    // The same with a thread that is late now and then. Now there are real holes, and no
    // telling how many the feed can know of. But it never has more on the way than the
    // console holds, and it never takes the console's count for nonsense.
    for (uint32_t chance = 1; chance <= 20; ++chance) {
        FeedThread thread;
        thread.console = siu::PretendRenderer(0, Fault::Wavers, 0, chance);
        uint32_t dice = chance * 2654435761u;
        thread.run(30000, [&] {
            dice = dice * 1664525u + 1013904223u;
            return (dice >> 16) % 300 == 0 ? 1 + static_cast<int>((dice >> 8) % 3) : 0;
        });
        const AudioFeed::GaveUp gaveUp = thread.feed.gaveUp();
        CHECK(gaveUp == AudioFeed::GaveUp::No || gaveUp == AudioFeed::GaveUp::Holes);
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
        CHECK(thread.feed.emptyTicks() <= thread.console.emptyTicks() + 2);
    }
}

void testAudioFeedGivesUp() {
    using siu::AudioFeed;
    using Fault = siu::PretendRenderer::Fault;

    // A console that stops playing: the feed waits two seconds for it, with its pieces
    // where they are, and does not pile up more. The console's own count tells it that
    // nothing is played in the meantime. That is one hole, however long it lasts, and no
    // reason to put more pieces on the way.
    {
        FeedThread thread(0, Fault::Stops);
        thread.run(siu::PretendRenderer::kStopsAfter + AudioFeed::kStallLimit - 5);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        CHECK_EQ(thread.console.waiting(), 3);
        CHECK_EQ(thread.feed.holes(), 1);
        thread.run(10);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::Stalled);
        CHECK_EQ(thread.feed.holes(), 1);
        CHECK_EQ(thread.feed.raised(), 0);
        // Every wake-up it waited, but the first: one piece behind is let go.
        CHECK_EQ(thread.feed.emptyTicks(), AudioFeed::kStallLimit - 1);
        CHECK_EQ(thread.feed.behind(), AudioFeed::kStallLimit);
        CHECK_EQ(thread.feed.early(), 0);
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
    }
    // A console that stops for a second and carries on is no reason to give up.
    {
        FeedThread thread;
        thread.run(1000);
        const uint32_t handed = thread.feed.handed();
        const uint32_t news = thread.console.news();
        for (int i = 0; i < AudioFeed::kStallLimit - 1; ++i) CHECK_EQ(thread.feed.step(news, 1, 8), 0);
        CHECK_EQ(thread.feed.handed(), handed);
        thread.run(1000);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        CHECK_EQ(thread.feed.handed(), handed + 1000);
    }
    // A console that takes every piece at once is not playing them. The feed must not go
    // on rendering sound at one and a half times the speed for nobody to hear.
    {
        FeedThread thread(0, Fault::Swallows);
        thread.run(9);
        CHECK(thread.feed.measured());
        thread.run(2 * AudioFeed::kRateWindow);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::TooFast);
        CHECK_EQ(thread.feed.holes(), 0);
    }
    // A count of played pieces that cannot be about this feed's pieces.
    {
        AudioFeed feed;
        CHECK_EQ(feed.step(1, 1, 8), 0);  // one played, none handed over
        CHECK(feed.gaveUp() == AudioFeed::GaveUp::Unexpected);
        FeedThread thread;
        thread.run(1000);
        CHECK_EQ(thread.feed.step(thread.console.news() - 50, 1, 8), 0);  // the count went back
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::Unexpected);
    }
    // What only the caller can notice. The first reason is the one that stays.
    {
        FeedThread thread;
        thread.run(100);
        thread.feed.giveUp(AudioFeed::GaveUp::NoTicks);
        thread.feed.giveUp(AudioFeed::GaveUp::Refused);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::NoTicks);
        const uint32_t handed = thread.feed.handed();
        thread.run(100);
        CHECK_EQ(thread.feed.handed(), handed);
        thread.feed.reset();
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        CHECK(!thread.feed.measured());
        CHECK_EQ(thread.feed.handed(), 0);
    }
    // No more than the driver has room for, ever. The feed catches up when there is room.
    {
        FeedThread thread;
        thread.room = 1;
        thread.run(2000);
        CHECK_EQ(thread.mostAtOnce, 1);
        CHECK_EQ(thread.feed.ahead(), 3);
        CHECK(thread.feed.gaveUp() == AudioFeed::GaveUp::No);
        const uint32_t empty = thread.console.emptyTicks();
        thread.run(2000);
        CHECK_EQ(thread.console.emptyTicks(), empty);
    }
    {
        // One wake-up without room is like one that came a tick late: the spare piece covers it.
        FeedThread thread;
        thread.run(1000);
        thread.room = 0;
        thread.run(1);
        CHECK_EQ(thread.lastHanded, 0);
        thread.room = 8;
        thread.run(1);
        CHECK_EQ(thread.lastHanded, 2);
        thread.run(100);
        CHECK_EQ(thread.console.emptyTicks(), 0);
        CHECK_EQ(thread.feed.holes(), 0);
        // Two in a row are a hole, and the feed knows it.
        thread.room = 0;
        thread.run(2);
        thread.room = 8;
        thread.run(1);
        CHECK_EQ(thread.lastHanded, 3);
        thread.run(100);
        CHECK_EQ(thread.console.emptyTicks(), 1);
        CHECK_EQ(thread.feed.emptyTicks(), 1);
        CHECK_EQ(thread.feed.holes(), 1);
        CHECK_EQ(thread.countsDiffer, 0);
        CHECK_EQ(thread.feed.behind(), 0);
        CHECK_EQ(thread.feed.early(), 0);
        CHECK(thread.mostWaiting <= AudioFeed::kMostAhead);
    }
    // Every reason has words for the log, and no two share them.
    {
        const AudioFeed::GaveUp reasons[] = {
            AudioFeed::GaveUp::NoAnswer,   AudioFeed::GaveUp::Unsteady, AudioFeed::GaveUp::TooLate,
            AudioFeed::GaveUp::Stalled,    AudioFeed::GaveUp::Holes,    AudioFeed::GaveUp::TooFast,
            AudioFeed::GaveUp::Unexpected, AudioFeed::GaveUp::NoTicks,  AudioFeed::GaveUp::Refused,
        };
        CHECK(std::string(siu::describe(AudioFeed::GaveUp::No)).empty());
        for (AudioFeed::GaveUp reason : reasons) {
            CHECK(std::strlen(siu::describe(reason)) > 10);
            for (AudioFeed::GaveUp other : reasons) {
                if (other != reason) CHECK(std::strcmp(siu::describe(reason), siu::describe(other)) != 0);
            }
        }
    }
}

// The mascots are drawn as rows of letters: a row that is too short or a
// letter without a colour would show up as a hole or a wrong pixel.
void testPetSprites() {
    const std::string letters = ".obghepnwtcdkursA";
    for (const siu::sprites::Piece& piece : siu::sprites::kPieces) {
        const size_t width = std::strlen(piece.rows[0]);
        bool sameWidth = width > 0;
        bool knownLetters = true;
        for (int row = 0; row < piece.height; ++row) {
            if (std::strlen(piece.rows[row]) != width) sameWidth = false;
            for (const char* letter = piece.rows[row]; *letter != '\0'; ++letter) {
                if (letters.find(*letter) == std::string::npos) knownLetters = false;
            }
        }
        if (!sameWidth || !knownLetters) std::printf("  piece %s\n", piece.name);
        CHECK(sameWidth);
        CHECK(knownLetters);
        CHECK(width <= 22 && piece.height <= 20);
    }
}

void testEngineIdleIsSilent() {
    auto engine = std::make_unique<Engine>();
    std::vector<float> out(512 * 2, 1.0f);
    engine->render(out.data(), 512);
    for (float v : out) CHECK(v == 0.0f);
    CHECK(!engine->playing());
    CHECK_EQ(engine->currentStep(), -1);
}

void testPadPlaysSample() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(100, 0.5f);
    engine->setPadSample(3, &tone);
    engine->triggerPad(3, 1.0f);
    const int frames = kLate + 200;
    std::vector<float> out(static_cast<size_t>(frames) * 2);
    engine->render(out.data(), frames);
    CHECK(out[2 * (kLate - 1)] == 0.0f);  // nothing comes out early
    CHECK(out[2 * kLate] > 0.1f);         // the pad sounds from its first frame
    CHECK(out[2 * (kLate + 50)] > 0.1f);
    CHECK(out[2 * (kLate + 150)] == 0.0f);                                        // and stops when the sample ends
    CHECK(std::fabs(out[2 * (kLate + 50)] - out[2 * (kLate + 50) + 1]) < 1e-6f);  // centred by default
    CHECK_EQ(engine->padTriggerCount(3), 1);
    CHECK_EQ(engine->activeVoices(), 0);

    // An empty pad makes no sound and does not count as a trigger
    engine->triggerPad(4, 1.0f);
    engine->render(out.data(), frames);
    bool silent = true;
    for (float v : out) silent = silent && v == 0.0f;
    CHECK(silent);
    CHECK_EQ(engine->padTriggerCount(4), 0);
}

void testVelocityPanAndPitch() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(1000, 0.5f);
    engine->setPadSample(0, &tone);
    const int frames = kLate + 64;
    const size_t at = static_cast<size_t>(kLate + 32) * 2;  // 32 frames into the sound
    std::vector<float> out(static_cast<size_t>(frames) * 2);

    engine->triggerPad(0, 1.0f);
    engine->render(out.data(), frames);
    const float loud = out[at];
    renderFrames(*engine, 2000);
    engine->triggerPad(0, 0.5f);
    engine->render(out.data(), frames);
    const float soft = out[at];
    CHECK(soft > 0.0f && soft < loud * 0.5f);
    renderFrames(*engine, 2000);

    engine->setPadPan(0, -1.0f);
    engine->triggerPad(0, 1.0f);
    engine->render(out.data(), frames);
    CHECK(out[at] > 0.1f);
    CHECK(std::fabs(out[at + 1]) < 1e-4f);
    renderFrames(*engine, 2000);
    engine->setPadPan(0, 0.0f);

    // One octave up plays the sample in half the time
    engine->setPadPitch(0, 12.0f);
    engine->triggerPad(0, 1.0f);
    std::vector<float> longer(800 * 2);
    engine->render(longer.data(), 800);
    CHECK(longer[2 * (kLate + 400)] > 0.1f);
    CHECK(longer[2 * (kLate + 600)] == 0.0f);

    // A 24 kHz sample is stretched to twice as many output frames
    Sample half = makeTone(100, 0.5f);
    half.rate = 24000;
    engine->setPadSample(1, &half);
    engine->triggerPad(1, 1.0f);
    engine->render(longer.data(), 800);
    CHECK(longer[2 * (kLate + 150)] > 0.1f);
    CHECK(longer[2 * (kLate + 250)] == 0.0f);
}

void testStereoSample() {
    auto engine = std::make_unique<Engine>();
    Sample stereo;
    stereo.channels = 2;
    for (int i = 0; i < 100; ++i) {
        stereo.data.push_back(0.5f);    // left
        stereo.data.push_back(-0.25f);  // right
    }
    engine->setPadSample(0, &stereo);
    engine->triggerPad(0, 1.0f);
    const int frames = kLate + 64;
    const size_t at = static_cast<size_t>(kLate + 10) * 2;
    std::vector<float> out(static_cast<size_t>(frames) * 2);
    engine->render(out.data(), frames);
    CHECK(out[at] > 0.0f);
    CHECK(out[at + 1] < 0.0f);
    CHECK(std::fabs(out[at] + 2.0f * out[at + 1]) < 1e-5f);
}

void testSequencerTiming() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(10);
    engine->setPadSample(0, &tone);
    engine->setTempo(120.0f);  // 6000 frames per step
    engine->setSwing(0.5f);
    for (int index : {0, 4, 8, 12, 15}) engine->setStep(0, 0, index, hit());

    engine->play();
    const std::vector<int> frames = triggerFrames(*engine, 0, 2 * 96000);
    const std::vector<int> expected = {0, 24000, 48000, 72000, 90000, 96000, 120000, 144000, 168000, 186000};
    CHECK_EQ(frames.size(), expected.size());
    for (size_t i = 0; i < frames.size() && i < expected.size(); ++i) CHECK_EQ(frames[i], expected[i]);
    CHECK(engine->playing());

    engine->stop();
    renderFrames(*engine, 16);
    CHECK(!engine->playing());
    CHECK_EQ(engine->currentStep(), -1);
    CHECK(triggerFrames(*engine, 0, 30000).empty());

    // Playing again starts from the top of the bar
    engine->play();
    const std::vector<int> again = triggerFrames(*engine, 0, 30000);
    CHECK_EQ(again.size(), 2);
    if (again.size() == 2) {
        CHECK_EQ(again[0], 0);
        CHECK_EQ(again[1], 24000);
    }
}

void testBlockSizeDoesNotChangeTiming() {
    // The same pattern rendered in odd block sizes must produce the same audio.
    const Sample tone = makeTone(50, 0.5f);
    std::vector<float> reference;
    for (int block : {1, 7, 64, 480, 4096}) {
        auto engine = std::make_unique<Engine>();
        engine->setPadSample(0, &tone);
        engine->setTempo(133.0f);
        engine->setSwing(0.6f);
        for (int index = 0; index < siu::kNumSteps; index += 3) engine->setStep(0, 0, index, hit());
        engine->play();
        std::vector<float> audio(48000 * 2);
        int done = 0;
        while (done < 48000) {
            const int count = std::min(block, 48000 - done);
            engine->render(audio.data() + done * 2, count);
            done += count;
        }
        if (reference.empty()) {
            reference = audio;
        } else {
            bool same = true;
            for (size_t i = 0; i < audio.size(); ++i) same = same && std::fabs(audio[i] - reference[i]) < 1e-6f;
            CHECK(same);
        }
    }
}

void testSwing() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(10);
    engine->setPadSample(0, &tone);
    engine->setTempo(120.0f);
    engine->setSwing(0.625f);  // off-beat 16ths move from frame 6000 to 7500 of each pair
    for (int index = 0; index < 4; ++index) engine->setStep(0, 0, index, hit());
    engine->play();
    const std::vector<int> frames = triggerFrames(*engine, 0, 24000);
    const std::vector<int> expected = {0, 7500, 12000, 19500};
    CHECK_EQ(frames.size(), expected.size());
    for (size_t i = 0; i < frames.size() && i < expected.size(); ++i) CHECK_EQ(frames[i], expected[i]);
}

void testTempoChangeWhilePlaying() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(10);
    engine->setPadSample(0, &tone);
    engine->setTempo(120.0f);
    for (int index = 0; index < siu::kNumSteps; ++index) engine->setStep(0, 0, index, hit());
    engine->play();
    std::vector<int> frames = triggerFrames(*engine, 0, 9000);  // steps 0 and 1, halfway to step 2
    CHECK_EQ(frames.size(), 2);
    engine->setTempo(240.0f);  // the remaining half step now takes 1500 frames
    frames = triggerFrames(*engine, 0, 6000, 9000);
    CHECK_EQ(frames.size(), 2);
    if (frames.size() == 2) {
        CHECK_EQ(frames[0], 10500);
        CHECK_EQ(frames[1], 13500);
    }
}

void testPatternSwitchWaitsForBarLine() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(10);
    engine->setPadSample(0, &tone);
    engine->setPadSample(1, &tone);
    engine->setTempo(120.0f);
    engine->setStep(0, 0, 0, hit());
    engine->setStep(0, 0, 8, hit());
    engine->setStep(1, 1, 0, hit());

    // Stopped: the change is immediate
    engine->requestPattern(1);
    renderFrames(*engine, 16);
    CHECK_EQ(engine->currentPattern(), 1);
    engine->requestPattern(0);
    renderFrames(*engine, 16);
    CHECK_EQ(engine->currentPattern(), 0);

    engine->play();
    renderFrames(*engine, 30000);
    engine->requestPattern(1);
    CHECK_EQ(engine->queuedPattern(), 1);
    const std::vector<int> oldPattern = triggerFrames(*engine, 0, 66000, 30000);  // up to the bar line
    CHECK_EQ(oldPattern.size(), 1);                                               // step 8 of pattern 1 still plays
    CHECK_EQ(engine->currentPattern(), 0);
    const std::vector<int> newPattern = triggerFrames(*engine, 1, 1000, 96000);
    CHECK_EQ(newPattern.size(), 1);
    if (!newPattern.empty()) CHECK_EQ(newPattern[0], 96000);
    CHECK_EQ(engine->currentPattern(), 1);
    CHECK_EQ(engine->queuedPattern(), -1);
}

void testLiveRecording() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(10);
    engine->setPadSample(0, &tone);
    engine->setPadSample(1, &tone);
    engine->setTempo(120.0f);
    engine->setRecording(true);
    engine->play();

    // A hit just after step 2 snaps back to step 2
    renderFrames(*engine, 14400);  // 2.4 steps in
    engine->triggerPad(0, 0.8f);
    renderFrames(*engine, 1);
    CHECK(engine->step(0, 0, 2).on());
    CHECK(!engine->step(0, 0, 3).on());
    CHECK_EQ(engine->padTriggerCount(0), 1);

    // A hit just before step 4 snaps forward and is not played twice
    renderFrames(*engine, 21600 - 14401);  // 3.6 steps in
    engine->triggerPad(1, 1.0f);
    renderFrames(*engine, 1);
    CHECK(engine->step(0, 1, 4).on());
    CHECK_EQ(engine->step(0, 1, 4).velocity, 127);
    CHECK_EQ(engine->padTriggerCount(1), 1);
    renderFrames(*engine, 6000);  // step 4 passes
    CHECK_EQ(engine->padTriggerCount(1), 1);

    // On the next lap both recorded steps play back
    renderFrames(*engine, 96000);
    CHECK_EQ(engine->padTriggerCount(0), 2);
    CHECK_EQ(engine->padTriggerCount(1), 2);

    // A hit late in the bar lands on step 1 of the next lap
    engine->setRecording(false);
    engine->clearPattern(0);
    engine->stop();
    renderFrames(*engine, 64);
    engine->setRecording(true);
    engine->play();
    renderFrames(*engine, 95000);
    engine->triggerPad(0, 0.5f);
    renderFrames(*engine, 1);
    CHECK(engine->step(0, 0, 0).on());
    CHECK(!engine->step(0, 0, 15).on());

    // Without record armed nothing is written
    engine->setRecording(false);
    engine->clearPattern(0);
    engine->triggerPad(0, 0.5f);
    renderFrames(*engine, 64);
    CHECK(!engine->patternHasSteps(0));
}

void testStepPitchAndVelocity() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(1000, 0.5f);
    engine->setPadSample(0, &tone);
    engine->setTempo(120.0f);
    engine->setStep(0, 0, 0, hit(127, 12));
    engine->play();
    std::vector<float> out(800 * 2);
    engine->render(out.data(), 800);
    CHECK(out[2 * (kLate + 400)] > 0.1f);
    CHECK(out[2 * (kLate + 600)] == 0.0f);  // an octave up: over after 500 frames
    CHECK(std::fabs(engine->padTriggerVelocity(0) - 1.0f) < 1e-6f);

    // Values are clamped to what the engine supports
    engine->setStep(0, 0, 1, hit(100, 100));
    CHECK_EQ(engine->step(0, 0, 1).pitch, siu::kMaxStepPitch);
    engine->setStep(0, 0, 1, hit(100, -100));
    CHECK_EQ(engine->step(0, 0, 1).pitch, -siu::kMaxStepPitch);
    engine->setStep(99, 0, 0, hit());  // out of range: ignored
    engine->setStep(0, 999, 0, hit());
    engine->setStep(0, 0, 99, hit());
    CHECK(!engine->step(99, 0, 0).on());
}

void testVoiceLimitAndChoke() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(48000, 0.2f);
    for (int pad = 0; pad < 24; ++pad) engine->setPadSample(pad, &tone);
    for (int pad = 0; pad < 24; ++pad) engine->triggerPad(pad, 1.0f);
    renderFrames(*engine, 512);
    CHECK_EQ(engine->activeVoices(), siu::kMaxVoices);

    // A pad cuts its own previous hit
    auto second = std::make_unique<Engine>();
    second->setPadSample(0, &tone);
    second->triggerPad(0, 1.0f);
    renderFrames(*second, 100);
    second->triggerPad(0, 1.0f);
    renderFrames(*second, 512);
    CHECK_EQ(second->activeVoices(), 1);

    // Pads in one choke group cut each other, other pads keep ringing
    second->setPadSample(1, &tone);
    second->setPadSample(2, &tone);
    second->setPadChokeGroup(0, 1);
    second->setPadChokeGroup(1, 1);
    second->triggerPad(0, 1.0f);  // an open hat, say
    second->triggerPad(2, 1.0f);  // something unrelated
    renderFrames(*second, 512);
    CHECK_EQ(second->activeVoices(), 2);
    second->triggerPad(1, 1.0f);  // the closed hat cuts the open one
    renderFrames(*second, 512);
    CHECK_EQ(second->activeVoices(), 2);
}

void testLimiter() {
    auto engine = std::make_unique<Engine>();
    const Sample loud = makeTone(4800, 1.0f);
    for (int pad = 0; pad < 16; ++pad) {
        engine->setPadSample(pad, &loud);
        engine->triggerPad(pad, 1.0f);
    }
    std::vector<float> out(4800 * 2);
    engine->render(out.data(), 4800);
    float peak = 0.0f;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    CHECK(peak > 0.9f);  // sixteen pads at once are as loud as it gets
    CHECK(peak <= Limiter::kCeiling);
    CHECK(engine->peakLevel() <= Limiter::kCeiling);
}

// A bass note that is too loud must come out as the same note, only quieter.
// A limiter that turns each frame down as it arrives flattens the top of every
// wave instead: about 1.5% of what you then hear was never in the sound.
void testLoudBassKeepsItsShape() {
    auto engine = std::make_unique<Engine>();
    const Sample bass = makeSine(siu::kSampleRate, 55.0f, 1.0f);
    engine->setPadSample(0, &bass);
    engine->setPadLevel(0, siu::kMaxMixLevel);
    engine->setBusLevel(siu::Bus::Main, siu::kMaxMixLevel);
    renderFrames(*engine, siu::kSampleRate / 2);  // the faders glide to where they were put
    engine->triggerPad(0, 1.0f);
    const int frames = siu::kSampleRate;
    std::vector<float> out(static_cast<size_t>(frames) * 2);
    engine->render(out.data(), frames);

    // From a tenth of a second in, to a tenth before the end: the note at rest.
    const int from = siu::kSampleRate / 10, to = frames - siu::kSampleRate / 10;
    double outTimesIn = 0.0, inTimesIn = 0.0;
    float peak = 0.0f;
    for (int i = from; i < to; ++i) {
        const double in = bass.data[static_cast<size_t>(i - kLate)];
        outTimesIn += out[static_cast<size_t>(i) * 2] * in;
        inTimesIn += in * in;
        peak = std::max(peak, std::fabs(out[static_cast<size_t>(i) * 2]));
    }
    const double gain = outTimesIn / inTimesIn;  // the one volume that fits best
    double error = 0.0;
    for (int i = from; i < to; ++i) {
        const double in = bass.data[static_cast<size_t>(i - kLate)];
        const double d = out[static_cast<size_t>(i) * 2] - gain * in;
        error += d * d;
    }
    const double bent = std::sqrt(error / (gain * gain * inTimesIn));
    if (bent >= 1e-4) std::printf("  the note is bent by %.4f%%\n", bent * 100.0);
    CHECK(bent < 1e-4);                                 // less than a hundredth of a percent is not the note
    CHECK(peak > 0.919f && peak <= Limiter::kCeiling);  // and it is as loud as the ceiling allows
}

// ---- The limiter on its own --------------------------------------------------------

// A stream through the limiter one frame at a time, so the gain of every
// frame can be looked at as well.
struct Limited {
    std::vector<float> out;
    std::vector<float> gain;
};

Limited limitFrames(Limiter& limiter, const std::vector<float>& in) {
    Limited limited;
    limited.out = in;
    limited.gain.resize(in.size() / 2);
    for (size_t frame = 0; frame < limited.gain.size(); ++frame) {
        limiter.process(&limited.out[frame * 2], 1);
        limited.gain[frame] = limiter.gain();
    }
    return limited;
}

// What must hold for every stream, however loud:
//  * no frame comes out above the ceiling,
//  * the gain is down before a loud frame is played, not after it,
//  * what comes out is what went in kLookahead frames earlier times that gain:
//    the limiter turns the volume, it never cuts the top off a wave,
//  * and the gain never jumps: from 1 to 0 it would need half the lookahead.
struct LimiterFaults {
    int tooLoud = 0;
    int late = 0;
    int bent = 0;
    int jumps = 0;
    float lowestGain = 1.0f;
};

LimiterFaults examine(const std::vector<float>& in, const Limited& limited) {
    LimiterFaults faults;
    const size_t delay = static_cast<size_t>(Limiter::kLookahead);
    const float fastest = 2.0f / Limiter::kLookahead + 1e-6f;
    for (size_t frame = 0; frame < limited.gain.size(); ++frame) {
        const float gain = limited.gain[frame];
        faults.lowestGain = std::min(faults.lowestGain, gain);
        if (!(gain > 0.0f && gain <= 1.0f)) ++faults.jumps;
        if (frame > 0 && std::fabs(gain - limited.gain[frame - 1]) > fastest) ++faults.jumps;
        for (size_t channel = 0; channel < 2; ++channel) {
            const float out = limited.out[frame * 2 + channel];
            const float went = frame >= delay ? in[(frame - delay) * 2 + channel] : 0.0f;
            if (!(std::fabs(out) <= Limiter::kCeiling)) ++faults.tooLoud;
            if (std::fabs(went) * gain > Limiter::kCeiling * (1.0f + 1e-6f)) ++faults.late;
            if (std::fabs(out - went * gain) > 1e-6f) ++faults.bent;
        }
    }
    return faults;
}

// A stream made to trouble a limiter: silence, noise, sudden steps, single
// spikes and swelling notes, from a whisper to two thousand times too loud.
// The same stream every time.
std::vector<float> troublesomeStream(int frames) {
    std::vector<float> stream(static_cast<size_t>(frames) * 2, 0.0f);
    uint32_t seed = 20261206u;
    auto random = [&seed]() {  // 0 up to, not including, 1
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    int at = 0;
    while (at < frames) {
        const int kind = static_cast<int>(random() * 6.0f);
        const int length = 1 + static_cast<int>(random() * random() * 4000.0f);
        float level = random() * 2.0f;  // mostly around the ceiling
        if (random() < 0.2f) level *= 20.0f;
        if (random() < 0.05f) level *= 50.0f;
        const float hertz = 20.0f * std::pow(1000.0f, random());  // 20 Hz to 20 kHz
        const float side = random();                              // how much of it the right channel gets, upside down
        for (int i = 0; i < length && at < frames; ++i, ++at) {
            const float wave = std::sin(6.2831853f * hertz * static_cast<float>(i) / siu::kSampleRate);
            float value = 0.0f;
            switch (kind) {
                case 0: break;                                            // silence
                case 1: value = level * (random() * 2.0f - 1.0f); break;  // noise
                case 2: value = level; break;                             // a step up and, at its end, down
                case 3: value = i == 0 ? level : 0.0f; break;             // one spike
                case 4: value = level * wave; break;                      // a note
                default: value = level * wave * static_cast<float>(i) / length; break;  // a swelling note
            }
            stream[static_cast<size_t>(at) * 2] = value;
            stream[static_cast<size_t>(at) * 2 + 1] = -value * side;
        }
    }
    return stream;
}

void testLimiterLeavesQuietSoundAlone() {
    Limiter limiter;
    const int frames = 20000;
    std::vector<float> in(static_cast<size_t>(frames) * 2);
    uint32_t seed = 7u;
    for (float& v : in) {
        seed = seed * 1664525u + 1013904223u;
        v = Limiter::kCeiling * (static_cast<float>(seed >> 8) / 8388608.0f - 1.0f);  // noise right up to the ceiling
    }
    in[2 * 5000] = Limiter::kCeiling;  // and a few frames exactly on it
    in[2 * 5001 + 1] = -Limiter::kCeiling;
    const Limited limited = limitFrames(limiter, in);
    bool same = true, unity = true;
    for (size_t frame = 0; frame < static_cast<size_t>(frames); ++frame) {
        unity = unity && limited.gain[frame] == 1.0f;
        for (size_t channel = 0; channel < 2; ++channel) {
            const float went = frame >= static_cast<size_t>(kLate) ? in[(frame - kLate) * 2 + channel] : 0.0f;
            same = same && limited.out[frame * 2 + channel] == went;
        }
    }
    CHECK(unity);  // the gain never moved
    CHECK(same);   // and every frame came out as it went in, kLookahead frames later
    CHECK_EQ(Engine::kLatencyFrames, Limiter::kLookahead);
}

void testLimiterHoldsEveryStream() {
    Limiter limiter;
    const int frames = 20 * siu::kSampleRate;
    std::vector<float> in = troublesomeStream(frames);
    const Limited limited = limitFrames(limiter, in);
    const LimiterFaults faults = examine(in, limited);
    if (faults.tooLoud + faults.late + faults.bent + faults.jumps > 0) {
        std::printf("  %d frames too loud, %d turned down too late, %d bent, %d jumps of the gain\n", faults.tooLoud,
                    faults.late, faults.bent, faults.jumps);
    }
    CHECK_EQ(faults.tooLoud, 0);
    CHECK_EQ(faults.late, 0);
    CHECK_EQ(faults.bent, 0);
    CHECK_EQ(faults.jumps, 0);
    CHECK(faults.lowestGain < 0.001f);  // the stream did ask a lot

    // The same stream in blocks of any size comes out the same, bit for bit
    Limiter inBlocks;
    std::vector<float> blocks = in;
    const int sizes[] = {1, 7, 64, 512, 333, 4096, 2};
    int done = 0;
    for (int turn = 0; done < frames; ++turn) {
        const int block = std::min(sizes[turn % 7], frames - done);
        inBlocks.process(&blocks[static_cast<size_t>(done) * 2], block);
        done += block;
    }
    CHECK(blocks == limited.out);

    // After twenty seconds of that, quiet sound passes untouched again: nothing has built up inside
    std::vector<float> quiet(static_cast<size_t>(3 * siu::kSampleRate) * 2);
    for (size_t i = 0; i < quiet.size(); ++i) quiet[i] = 0.5f * std::sin(0.01f * static_cast<float>(i));
    const Limited after = limitFrames(limiter, quiet);
    bool same = true;
    for (size_t frame = 2 * siu::kSampleRate; frame < after.gain.size(); ++frame) {
        same = same && after.gain[frame] == 1.0f && after.out[frame * 2] == quiet[(frame - kLate) * 2] &&
               after.out[frame * 2 + 1] == quiet[(frame - kLate) * 2 + 1];
    }
    CHECK(same);
}

// A bass note twice as loud as the ceiling allows. Its waves are 9 ms apart:
// the gain must stay where it is from one to the next, or the note is bent.
void testLimiterKeepsBassSteady() {
    Limiter limiter;
    const int frames = siu::kSampleRate;
    const Sample note = makeSine(frames, 55.0f, 2.0f);
    std::vector<float> in(static_cast<size_t>(frames) * 2);
    for (int i = 0; i < frames; ++i)
        in[static_cast<size_t>(i) * 2] = in[static_cast<size_t>(i) * 2 + 1] = note.data[static_cast<size_t>(i)];
    const Limited limited = limitFrames(limiter, in);
    float lowest = 1.0f, highest = 0.0f, peak = 0.0f;
    for (size_t frame = siu::kSampleRate / 10; frame < limited.gain.size(); ++frame) {
        lowest = std::min(lowest, limited.gain[frame]);
        highest = std::max(highest, limited.gain[frame]);
        peak = std::max(peak, std::fabs(limited.out[frame * 2]));
    }
    CHECK(highest - lowest < 1e-5f);                              // the gain stands still
    CHECK(std::fabs(lowest - Limiter::kCeiling / 2.0f) < 1e-4f);  // at half, which is what the note needs
    CHECK(peak > 0.9199f && peak <= Limiter::kCeiling);           // so the note is as loud as it may be
    const LimiterFaults faults = examine(in, limited);
    CHECK_EQ(faults.tooLoud + faults.late + faults.bent + faults.jumps, 0);
}

// One loud hit in a quiet stream: the gain goes down before the hit is
// played, stays down for the hold, and then comes all the way back.
void testLimiterHoldsAndLetsGo() {
    Limiter limiter;
    const int start = 4800, length = 480;  // a hit of 10 ms, a tenth of a second in
    const int frames = start + length + 3 * siu::kSampleRate;
    const Sample quiet = makeSine(frames, 220.0f, 0.25f);
    const Sample loud = makeSine(length, 1000.0f, 3.0f);  // its waves peak every 24 frames, first on frame 12
    std::vector<float> in(static_cast<size_t>(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        const bool hitting = i >= start && i < start + length;
        const float value = hitting ? loud.data[static_cast<size_t>(i - start)] : quiet.data[static_cast<size_t>(i)];
        in[static_cast<size_t>(i) * 2] = in[static_cast<size_t>(i) * 2 + 1] = value;
    }
    const Limited limited = limitFrames(limiter, in);
    const std::vector<float>& gain = limited.gain;
    const float down = Limiter::kCeiling / 3.0f;               // the gain the hit needs
    const size_t played = static_cast<size_t>(start + kLate);  // the frame on which the hit starts to come out
    const size_t lastPeak = played + 468;                      // the frame on which its last wave top comes out
    const size_t free = lastPeak + Limiter::kHold;             // the first frame after the hold

    CHECK(gain[static_cast<size_t>(start)] == 1.0f);  // nothing happens before the hit is heard of
    bool falling = true, steady = true, rising = true;
    for (size_t frame = static_cast<size_t>(start); frame <= played + 12; ++frame)
        falling = falling && gain[frame] <= gain[frame - 1];
    for (size_t frame = played + 12; frame < free; ++frame)
        steady = steady && gain[frame] <= down * 1.0001f && gain[frame] >= down * 0.999f;
    for (size_t frame = free; frame < gain.size(); ++frame) rising = rising && gain[frame] >= gain[frame - 1];
    CHECK(falling);              // down in one smooth move while the hit is on its way out
    CHECK(gain[played] < 1.0f);  // which has begun before its first frame is played
    CHECK(steady);               // there in time for the first wave top, and held until after the last
    CHECK(rising);               // then only up
    CHECK(gain[free + siu::kSampleRate / 10] > 0.7f);  // most of the way after a tenth of a second
    CHECK(gain[free + siu::kSampleRate / 2] > 0.99f);  // as good as back after half a second
    CHECK(gain[free + 2 * siu::kSampleRate] == 1.0f);  // and back for good: not a hair below
    const LimiterFaults faults = examine(in, limited);
    CHECK_EQ(faults.tooLoud + faults.late + faults.bent + faults.jumps, 0);
}

// Numbers that are not numbers, and numbers no sound has: the limiter stays
// under the ceiling, stays finite, and is itself again afterwards.
void testLimiterSurvivesNonsense() {
    Limiter limiter;
    std::vector<float> in = troublesomeStream(siu::kSampleRate);
    const float nonsense[] = {std::numeric_limits<float>::quiet_NaN(),
                              std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::max(),
                              -std::numeric_limits<float>::max(),
                              1e30f,
                              -1e30f,
                              std::numeric_limits<float>::denorm_min(),
                              -0.0f};
    for (size_t i = 0; i < in.size(); i += 997) in[i] = nonsense[(i / 997) % 9];
    std::vector<float> out = in;
    limiter.process(out.data(), static_cast<int>(out.size() / 2));
    bool held = true;
    for (float v : out) held = held && std::isfinite(v) && std::fabs(v) <= Limiter::kCeiling;
    CHECK(held);
    CHECK(std::isfinite(limiter.gain()) && limiter.gain() > 0.0f && limiter.gain() <= 1.0f);

    std::vector<float> quiet(static_cast<size_t>(3 * siu::kSampleRate) * 2, 0.25f);
    const Limited after = limitFrames(limiter, quiet);
    CHECK(after.gain.back() == 1.0f);
    CHECK(after.out[after.out.size() - 1] == 0.25f && after.out[after.out.size() - 2] == 0.25f);

    // reset() forgets what is in the delay as well
    std::vector<float> loud(2 * 2000, 5.0f);
    limiter.process(loud.data(), 2000);
    CHECK(limiter.gain() < 0.2f);
    limiter.reset();
    CHECK(limiter.gain() == 1.0f);
    std::vector<float> silence(2 * 200, 0.0f);
    limiter.process(silence.data(), 200);
    bool silent = true;
    for (float v : silence) silent = silent && v == 0.0f;
    CHECK(silent);
}

void testMetronome() {
    auto engine = std::make_unique<Engine>();
    engine->setTempo(120.0f);
    engine->setMetronome(true);
    engine->play();
    std::vector<float> out(24000 * 2);
    engine->render(out.data(), 24000);
    float early = 0.0f, late = 0.0f;
    for (int i = 0; i < 1000; ++i) early = std::max(early, std::fabs(out[2 * i]));
    for (int i = 12000; i < 13000; ++i) late = std::max(late, std::fabs(out[2 * i]));
    CHECK(early > 0.05f);  // a click on the beat
    CHECK(late == 0.0f);   // silence between beats
}

// Numbers that are not numbers must not reach the clock: they would stall it.
void testOddNumbersAreIgnored() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(100);
    engine->setPadSample(0, &tone);
    const float nan = std::nanf("");
    const float infinity = HUGE_VALF;

    engine->setTempo(nan);
    engine->setTempo(infinity);
    engine->setSwing(nan);
    engine->setSwing(-infinity);
    engine->setPadPan(0, infinity);
    engine->setPadPitch(0, nan);
    engine->setPadDecay(0, nan);
    CHECK_EQ(engine->tempo(), siu::kDefaultTempo);
    CHECK_EQ(engine->swing() * 100.0f, 50);
    CHECK_EQ(engine->padPan(0) * 100.0f, 0);
    CHECK_EQ(engine->padPitch(0), 0);
    CHECK_EQ(engine->padDecay(0) * 100.0f, 100);

    // The same through a project file.
    CHECK(siu::parseProject(*engine, "switch-it-up project 1\ntempo nan\nswing inf\nstep 1 1 1 100 0\n"));
    CHECK_EQ(engine->tempo(), siu::kDefaultTempo);
    CHECK_EQ(engine->swing() * 100.0f, 50);

    // The clock still runs: one bar at 96 bpm is 120000 frames, the step fires once per bar.
    engine->triggerPad(0, nan);
    engine->play();
    const std::vector<int> hits = triggerFrames(*engine, 0, 130000);
    CHECK(hits.size() >= 2);
    float out[2 * 64];
    engine->render(out, 64);
    CHECK(std::isfinite(out[0]) && std::isfinite(out[1]));
}

void testProjectRoundTrip() {
    auto first = std::make_unique<Engine>();
    siu::loadDemoProject(*first);
    first->setStep(7, 63, 15, hit(1, -24));
    first->setTempo(133.5f);
    first->setSwing(0.61f);
    renderFrames(*first, 16);  // let the engine take the demo's pattern request

    const std::string text = siu::serializeProject(*first);
    auto second = std::make_unique<Engine>();
    second->setStep(3, 3, 3, hit());  // must be cleared by loading
    std::string error;
    CHECK(siu::parseProject(*second, text, &error));
    renderFrames(*second, 16);

    bool same = true;
    for (int pattern = 0; pattern < siu::kNumPatterns; ++pattern) {
        for (int pad = 0; pad < siu::kNumPads; ++pad) {
            for (int index = 0; index < siu::kNumSteps; ++index) {
                const Step a = first->step(pattern, pad, index);
                const Step b = second->step(pattern, pad, index);
                same = same && a.velocity == b.velocity && a.pitch == b.pitch;
            }
        }
    }
    CHECK(same);
    CHECK(first->patternHasSteps(0));
    CHECK(std::fabs(second->tempo() - 133.5f) < 0.01f);
    CHECK(std::fabs(second->swing() - 0.61f) < 0.001f);
    CHECK_EQ(second->currentPattern(), first->currentPattern());

    CHECK(!siu::parseProject(*second, "something else\n", &error));
    CHECK(!siu::parseProject(*second, "", &error));
    // Unknown and broken lines are skipped, good ones still apply
    CHECK(siu::parseProject(*second, "switch-it-up project 9\nfuture stuff 1 2 3\nstep 1 1 1 300 0\nstep 2 2 2 64 5\n",
                            &error));
    CHECK(!second->step(0, 0, 0).on());
    CHECK_EQ(second->step(1, 1, 1).velocity, 64);
    CHECK_EQ(second->step(1, 1, 1).pitch, 5);
}

// ---- Drift, the ambient machine ------------------------------------------------

struct Levels {
    float peak = 0.0f;
    double rms = 0.0;
    bool finite = true;
};

// Renders `seconds` of audio in blocks of 512 and measures it.
Levels renderSeconds(Engine& engine, float seconds) {
    Levels levels;
    std::vector<float> out(512 * 2);
    int frames = static_cast<int>(seconds * siu::kSampleRate);
    double sum = 0.0;
    long count = 0;
    while (frames > 0) {
        const int block = frames < 512 ? frames : 512;
        engine.render(out.data(), block);
        for (int i = 0; i < block * 2; ++i) {
            const float v = out[static_cast<size_t>(i)];
            levels.finite = levels.finite && std::isfinite(v);
            levels.peak = std::max(levels.peak, std::fabs(v));
            sum += static_cast<double>(v) * v;
            ++count;
        }
        frames -= block;
    }
    levels.rms = count > 0 ? std::sqrt(sum / static_cast<double>(count)) : 0.0;
    return levels;
}

void testDriftScales() {
    using namespace siu::drift;
    CHECK_EQ(rungCount(0), 15);  // major: two octaves and the top root
    CHECK_EQ(rungCount(6), 11);  // a pentatonic scale has five notes
    CHECK_EQ(droneRoot(0, 0), 48);
    CHECK_EQ(rungNote(0, 0, 0, 0), 60);   // c major starts on middle c
    CHECK_EQ(rungNote(0, 0, 0, 2), 64);   // e
    CHECK_EQ(rungNote(0, 0, 0, 7), 72);   // the octave
    CHECK_EQ(rungNote(0, 0, 0, 14), 84);  // the top root
    CHECK_EQ(rungNote(9, 1, 0, 0), 69);   // a minor: a
    CHECK_EQ(rungNote(9, 1, 0, 2), 72);   // c
    CHECK_EQ(rungNote(9, 1, -1, 0), 57);
    CHECK_EQ(rungNote(0, 0, 0, 99), 84);  // out of range rungs are clamped
    CHECK_EQ(rungNote(0, 0, 0, -3), 60);

    // Every rung of every scale is a note of that scale.
    bool inScale = true;
    for (int scaleIndex = 0; scaleIndex < kNumScales; ++scaleIndex) {
        const Scale& s = scale(scaleIndex);
        for (int key = 0; key < 12; ++key) {
            for (int rung = 0; rung < rungCount(scaleIndex); ++rung) {
                const int pitchClass = ((rungNote(key, scaleIndex, 0, rung) - key) % 12 + 12) % 12;
                bool found = false;
                for (int i = 0; i < s.count; ++i) found = found || s.semitones[i] == pitchClass;
                inScale = inScale && found;
            }
        }
    }
    CHECK(inScale);
    CHECK(std::strcmp(keyName(9), "a") == 0);
    CHECK(std::strcmp(keyName(-1), "b") == 0);
}

void testDriftSettings() {
    auto engine = std::make_unique<Engine>();
    siu::Drift& drift = engine->drift();
    CHECK(!drift.on());  // quiet until asked
    drift.setFireflies(99);
    CHECK_EQ(drift.fireflies(), siu::drift::kMaxFireflies);
    drift.setOctave(-5);
    CHECK_EQ(drift.octave(), siu::drift::kMinOctave);
    drift.setKey(-1);
    CHECK_EQ(drift.key(), 11);
    drift.setKey(14);
    CHECK_EQ(drift.key(), 2);
    drift.setScale(siu::drift::kNumScales);
    CHECK_EQ(drift.scale(), 0);
    drift.setScale(-1);
    CHECK_EQ(drift.scale(), siu::drift::kNumScales - 1);
    drift.setHaze(-3);
    CHECK_EQ(drift.haze(), 0);
    drift.setLevel(42);
    CHECK_EQ(drift.level(), siu::drift::kMaxLevel);

    // Bad notes are ignored instead of reaching the audio thread
    drift.playRung(-1, 1.0f);
    drift.playRung(siu::drift::kMaxRungs, 1.0f);
    drift.playRung(0, std::nanf(""));
    const Levels levels = renderSeconds(*engine, 0.2f);
    CHECK(levels.peak == 0.0f);
}

void testDriftDrone() {
    auto engine = std::make_unique<Engine>();
    siu::Drift& drift = engine->drift();
    drift.setFireflies(0);
    drift.setOn(true);
    renderSeconds(*engine, 0.02f);
    CHECK(drift.droneLevel() < 0.1f);  // fades in, does not jump in

    const Levels rising = renderSeconds(*engine, 4.0f);
    CHECK(rising.finite);
    CHECK(drift.droneLevel() > 0.9f);
    const Levels steady = renderSeconds(*engine, 1.0f);
    CHECK(steady.finite);
    CHECK(steady.rms > 0.02);
    CHECK(steady.peak <= 0.92f + 1e-4f);  // the master limiter still holds

    // A change of key or scale keeps it running and clean
    drift.setKey(7);
    drift.setScale(6);
    drift.setTone(10);
    drift.setMotion(10);
    drift.setHaze(10);
    const Levels moved = renderSeconds(*engine, 2.0f);
    CHECK(moved.finite);
    CHECK(moved.rms > 0.02);

    // Off fades out, the haze rings out, then it is silent
    drift.setOn(false);
    renderSeconds(*engine, 20.0f);
    const Levels after = renderSeconds(*engine, 0.5f);
    CHECK(after.peak < 1e-4f);
    CHECK(drift.droneLevel() < 1e-3f);
}

void testDriftFirefliesAndNotes() {
    auto engine = std::make_unique<Engine>();
    siu::Drift& drift = engine->drift();

    // A note by hand rings with the drone off
    drift.playRung(3, 1.0f);
    const Levels bell = renderSeconds(*engine, 0.3f);
    CHECK(bell.peak > 0.05f);
    CHECK_EQ(drift.rungTriggerCount(3), 1);

    // Fireflies only fly while the drone is on, and ring rungs of the ladder
    renderSeconds(*engine, 2.0f);
    CHECK(!drift.firefly(0).visible);
    drift.setScale(6);  // pentatonic: 11 rungs
    drift.setFireflies(6);
    drift.setWander(10);
    drift.setOn(true);
    const Levels flying = renderSeconds(*engine, 40.0f);
    CHECK(flying.finite);
    CHECK(drift.firefly(0).visible);
    CHECK(drift.firefly(5).visible);
    uint32_t rang = 0, outside = 0;
    for (int rung = 0; rung < siu::drift::kMaxRungs; ++rung) {
        const uint32_t count = drift.rungTriggerCount(rung) - (rung == 3 ? 1 : 0);
        rang += count;
        if (rung >= siu::drift::rungCount(6)) outside += count;
    }
    CHECK(rang >= 20);  // six busy fireflies for 40 seconds
    CHECK_EQ(outside, 0);
    for (int i = 0; i < siu::drift::kMaxFireflies; ++i) {
        const siu::Drift::FireflyView fly = drift.firefly(i);
        CHECK(fly.x >= 0.0f && fly.x <= 1.0f && fly.y >= 0.0f && fly.y <= 1.0f);
    }

    // Fewer fireflies: the others fade away
    drift.setFireflies(2);
    renderSeconds(*engine, 4.0f);
    CHECK(drift.firefly(1).visible);
    CHECK(!drift.firefly(2).visible);
}

// Renders `seconds` of audio and keeps it, left and right interleaved.
std::vector<float> captureSeconds(Engine& engine, float seconds) {
    const int frames = static_cast<int>(seconds * siu::kSampleRate);
    std::vector<float> out(static_cast<size_t>(frames) * 2);
    for (int done = 0; done < frames; done += 512) {
        engine.render(out.data() + static_cast<size_t>(done) * 2, std::min(512, frames - done));
    }
    return out;
}

double rmsOf(const std::vector<float>& audio) {
    double sum = 0.0;
    for (float v : audio) sum += static_cast<double>(v) * v;
    return audio.empty() ? 0.0 : std::sqrt(sum / static_cast<double>(audio.size()));
}

// How different two recordings of the same length are: the level of what is left when one is taken from the other.
double differenceOf(const std::vector<float>& a, const std::vector<float>& b) {
    std::vector<float> rest(a.size());
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) rest[i] = a[i] - b[i];
    return rmsOf(rest);
}

// The biggest jump from one frame to the next, on either side. A click is a big one.
float largestStep(const std::vector<float>& audio) {
    float largest = 0.0f;
    for (size_t i = 2; i < audio.size(); ++i) largest = std::max(largest, std::fabs(audio[i] - audio[i - 2]));
    return largest;
}

void testDriftSounds() {
    using namespace siu::drift;

    // The settings go round in a circle, and every sound has a name of its own.
    auto engine = std::make_unique<Engine>();
    siu::Drift& drift = engine->drift();
    CHECK_EQ(drift.droneSound(), 0);
    CHECK_EQ(drift.bellSound(), 0);
    drift.setDroneSound(-1);
    CHECK_EQ(drift.droneSound(), kNumDroneSounds - 1);
    drift.setDroneSound(kNumDroneSounds);
    CHECK_EQ(drift.droneSound(), 0);
    drift.setBellSound(-1);
    CHECK_EQ(drift.bellSound(), kNumBellSounds - 1);
    drift.setBellSound(kNumBellSounds);
    CHECK_EQ(drift.bellSound(), 0);
    for (int a = 0; a < kNumDroneSounds; ++a) {
        CHECK(std::strlen(droneSoundName(a)) > 0);
        for (int b = a + 1; b < kNumDroneSounds; ++b) CHECK(std::strcmp(droneSoundName(a), droneSoundName(b)) != 0);
    }
    for (int a = 0; a < kNumBellSounds; ++a) {
        CHECK(std::strlen(bellSoundName(a)) > 0);
        for (int b = a + 1; b < kNumBellSounds; ++b) CHECK(std::strcmp(bellSoundName(a), bellSoundName(b)) != 0);
    }
    CHECK(std::strcmp(droneSoundName(99), droneSoundName(kNumDroneSounds - 1)) == 0);  // clamped, never out of bounds
    CHECK(std::strcmp(bellSoundName(-5), bellSoundName(0)) == 0);

    // Every drone sound plays, stays under the limiter, is about as loud as
    // the first one and is not the first one under another name. Bright and
    // dark, high and low: none of them may run away.
    std::vector<float> firstDrone;
    double firstLevel = 0.0;
    for (int sound = 0; sound < kNumDroneSounds; ++sound) {
        auto player = std::make_unique<Engine>();
        siu::Drift& machine = player->drift();
        machine.setFireflies(0);
        machine.setHaze(0);
        machine.setDroneSound(sound);
        machine.setOn(true);
        CHECK_EQ(machine.droneSound(), sound);
        renderSeconds(*player, 6.0f);
        const std::vector<float> steady = captureSeconds(*player, 2.0f);
        const double level = rmsOf(steady);
        bool finite = true;
        for (float v : steady) finite = finite && std::isfinite(v);
        CHECK(finite);
        CHECK(level > 0.02);
        if (sound == 0) {
            firstDrone = steady;
            firstLevel = level;
        } else {
            CHECK(level > 0.7 * firstLevel && level < 1.4 * firstLevel);  // within 3 dB
            CHECK(differenceOf(steady, firstDrone) > 0.2 * firstLevel);
        }

        for (int tone : {0, kMaxLevel}) {
            for (int octave : {kMinOctave, kMaxOctave}) {
                machine.setTone(tone);
                machine.setOctave(octave);
                machine.setMotion(kMaxLevel);
                machine.setLevel(kMaxLevel);
                const Levels pushed = renderSeconds(*player, 1.5f);
                CHECK(pushed.finite);
                CHECK(pushed.rms > 0.01);
                CHECK(pushed.peak <= 0.92f + 1e-4f);
            }
        }
    }

    // Another sound while the drone plays: it dips for a moment and comes
    // back as the new one, without a click.
    for (int sound = 1; sound < kNumDroneSounds; ++sound) {
        auto player = std::make_unique<Engine>();
        siu::Drift& machine = player->drift();
        machine.setFireflies(0);
        machine.setHaze(0);
        machine.setOn(true);
        renderSeconds(*player, 6.0f);
        const std::vector<float> before = captureSeconds(*player, 0.25f);
        machine.setDroneSound(sound);
        const std::vector<float> during = captureSeconds(*player, 0.25f);
        const std::vector<float> after = captureSeconds(*player, 0.25f);
        CHECK(largestStep(during) <= 1.25f * std::max(largestStep(before), largestStep(after)));
        // The quietest three milliseconds of the change are close to silence.
        double quietest = 1.0;
        for (size_t start = 0; start + 288 <= during.size(); start += 96) {
            quietest = std::min(quietest, rmsOf(std::vector<float>(during.begin() + static_cast<long>(start),
                                                                   during.begin() + static_cast<long>(start) + 288)));
        }
        CHECK(quietest < 0.1 * rmsOf(before));
        CHECK(rmsOf(after) > 0.5 * rmsOf(before));  // and it came back
    }

    // A sound picked while the drone is silent is the one it starts with: no
    // trace of the old one, not even in the first moments of the fade-in.
    {
        auto early = std::make_unique<Engine>();
        auto late = std::make_unique<Engine>();
        for (Engine* player : {early.get(), late.get()}) {
            player->drift().setFireflies(0);
            player->drift().setHaze(0);
        }
        early->drift().setDroneSound(2);
        renderSeconds(*early, 1.0f);
        renderSeconds(*late, 1.0f);
        late->drift().setDroneSound(2);
        early->drift().setOn(true);
        late->drift().setOn(true);
        const std::vector<float> first = captureSeconds(*early, 0.5f);
        CHECK(rmsOf(first) > 0.0);
        CHECK(differenceOf(first, captureSeconds(*late, 0.5f)) == 0.0);
    }

    // Every bell sound rings, is about as loud as the first one, is not the
    // first one under another name, and dies away.
    std::vector<float> firstBell;
    for (int sound = 0; sound < kNumBellSounds; ++sound) {
        auto player = std::make_unique<Engine>();
        siu::Drift& machine = player->drift();
        machine.setHaze(0);
        machine.setBellSound(sound);
        machine.playRung(4, 0.9f);
        const std::vector<float> ring = captureSeconds(*player, 0.3f);
        float peak = 0.0f;
        bool finite = true;
        for (float v : ring) {
            finite = finite && std::isfinite(v);
            peak = std::max(peak, std::fabs(v));
        }
        CHECK(finite);
        CHECK(peak > 0.05f);
        CHECK(peak < 0.6f);
        if (sound == 0) {
            firstBell = ring;
        } else {
            CHECK(rmsOf(ring) > 0.5 * rmsOf(firstBell) && rmsOf(ring) < 2.0 * rmsOf(firstBell));
            CHECK(differenceOf(ring, firstBell) > 0.2 * rmsOf(firstBell));
        }
        // The highest and the lowest note of the ladder, as loud as they get
        machine.setOctave(kMaxOctave);
        machine.playRung(kMaxRungs - 1, 1.0f);
        machine.setKey(0);
        const Levels high = renderSeconds(*player, 0.5f);
        machine.setOctave(kMinOctave);
        machine.playRung(0, 1.0f);
        const Levels low = renderSeconds(*player, 0.5f);
        CHECK(high.finite && low.finite);
        CHECK(high.peak > 0.05f && low.peak > 0.05f);
        CHECK(high.peak <= 0.92f + 1e-4f && low.peak <= 0.92f + 1e-4f);
        renderSeconds(*player, 8.0f);
        CHECK(renderSeconds(*player, 0.2f).peak < 1e-4f);
    }

    // A note that already rings keeps the sound it was struck with.
    {
        auto kept = std::make_unique<Engine>();
        auto changed = std::make_unique<Engine>();
        kept->drift().playRung(2, 0.8f);
        changed->drift().playRung(2, 0.8f);
        captureSeconds(*kept, 0.05f);
        captureSeconds(*changed, 0.05f);
        changed->drift().setBellSound(3);
        CHECK(differenceOf(captureSeconds(*kept, 0.5f), captureSeconds(*changed, 0.5f)) == 0.0);
        // The next note is the new sound.
        kept->drift().playRung(2, 0.8f);
        changed->drift().playRung(2, 0.8f);
        CHECK(differenceOf(captureSeconds(*kept, 0.5f), captureSeconds(*changed, 0.5f)) > 0.001);
    }

    // The sounds are saved with the project.
    drift.setDroneSound(3);
    drift.setBellSound(4);
    auto second = std::make_unique<Engine>();
    std::string error;
    CHECK(siu::parseProject(*second, siu::serializeProject(*engine), &error));
    CHECK_EQ(second->drift().droneSound(), 3);
    CHECK_EQ(second->drift().bellSound(), 4);
    // A project from before the sounds keeps the first ones, and so does one
    // that names a sound this build does not have.
    auto third = std::make_unique<Engine>();
    CHECK(siu::parseProject(*third, "switch-it-up project 1\ndrift tone 3\n", &error));
    CHECK_EQ(third->drift().droneSound(), 0);
    CHECK_EQ(third->drift().bellSound(), 0);
    CHECK(siu::parseProject(*third, "switch-it-up project 1\ndrift sound 99\ndrift bell -2\n", &error));
    CHECK_EQ(third->drift().droneSound(), 0);
    CHECK_EQ(third->drift().bellSound(), 0);
    CHECK(siu::parseProject(*third, "switch-it-up project 1\ndrift sound 2\ndrift bell 1\n", &error));
    CHECK_EQ(third->drift().droneSound(), 2);
    CHECK_EQ(third->drift().bellSound(), 1);
}

void testDriftPlaysUnderTheBeat() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(4800, 0.5f);
    engine->setPadSample(0, &tone);
    for (int index = 0; index < siu::kNumSteps; index += 4) engine->setStep(0, 0, index, hit(127));
    engine->drift().setOn(true);
    renderSeconds(*engine, 3.0f);
    engine->play();
    const uint32_t before = engine->padTriggerCount(0);
    const Levels both = renderSeconds(*engine, 2.0f);
    CHECK(both.finite);
    CHECK(engine->padTriggerCount(0) - before >= 3);  // the sequencer keeps its beat: quarters at 96 bpm
    CHECK(both.peak <= 0.92f + 1e-4f);
    CHECK(engine->drift().droneLevel() > 0.9f);
}

void testDriftInProject() {
    auto first = std::make_unique<Engine>();
    siu::Drift& drift = first->drift();
    drift.setOn(true);
    drift.setKey(9);
    drift.setScale(7);
    drift.setOctave(-1);
    drift.setLevel(3);
    drift.setTone(8);
    drift.setMotion(2);
    drift.setFireflies(5);
    drift.setWander(9);
    drift.setSparkle(1);
    drift.setHaze(10);

    auto second = std::make_unique<Engine>();
    std::string error;
    CHECK(siu::parseProject(*second, siu::serializeProject(*first), &error));
    const siu::Drift& loaded = second->drift();
    CHECK(loaded.on());
    CHECK_EQ(loaded.key(), 9);
    CHECK_EQ(loaded.scale(), 7);
    CHECK_EQ(loaded.octave(), -1);
    CHECK_EQ(loaded.level(), 3);
    CHECK_EQ(loaded.tone(), 8);
    CHECK_EQ(loaded.motion(), 2);
    CHECK_EQ(loaded.fireflies(), 5);
    CHECK_EQ(loaded.wander(), 9);
    CHECK_EQ(loaded.sparkle(), 1);
    CHECK_EQ(loaded.haze(), 10);

    // A project from before drift keeps the defaults, odd values are clamped
    auto third = std::make_unique<Engine>();
    CHECK(siu::parseProject(*third, "switch-it-up project 1\ntempo 100\n", &error));
    CHECK(!third->drift().on());
    CHECK(siu::parseProject(*third, "switch-it-up project 1\ndrift fireflies 77\ndrift octave -9\ndrift bogus 3\n",
                            &error));
    CHECK_EQ(third->drift().fireflies(), siu::drift::kMaxFireflies);
    CHECK_EQ(third->drift().octave(), siu::drift::kMinOctave);
}

// ---- Sway: chords and reeds ------------------------------------------------------------

bool chordIs(const siu::sway::Chord& chord, const char* name) { return std::strcmp(chord.name, name) == 0; }

void testSwayChords() {
    using namespace siu::sway;
    // c major: the four main chords, then a shade of each
    const char* const major[kNumChords] = {"c", "f", "am", "g", "csus2", "dm", "em", "bdim"};
    for (int slot = 0; slot < kNumChords; ++slot) CHECK(chordIs(chord(0, 0, 0, slot), major[slot]));
    const Chord c = chord(0, 0, 0, 0);
    CHECK_EQ(c.count, 3);
    CHECK_EQ(c.tones[0], 0);
    CHECK_EQ(c.tones[1], 4);
    CHECK_EQ(c.tones[2], 7);
    // rich chords have a seventh, all eight of them, and open chords have no third
    const char* const rich[kNumChords] = {"cmaj7", "fmaj7", "am7", "g7", "cmaj7sus2", "dm7", "em7", "bm7b5"};
    for (int slot = 0; slot < kNumChords; ++slot) CHECK(chordIs(chord(0, 0, 1, slot), rich[slot]));
    CHECK_EQ(chord(0, 0, 1, 3).count, 4);
    CHECK(chordIs(chord(9, 1, 1, 4), "a7sus2"));
    CHECK(chordIs(chord(0, 6, 1, 4), "c6sus2"));  // five notes have no seventh: the sixth takes its place
    CHECK(chordIs(chord(0, 7, 1, 4), "c7sus4"));
    const char* const open[kNumChords] = {"csus2", "fsus2", "asus2", "gsus2", "c", "dsus2", "esus4", "b7sus4"};
    for (int slot = 0; slot < kNumChords; ++slot) CHECK(chordIs(chord(0, 0, 2, slot), open[slot]));
    // a minor, and a key with a sharp in its name
    const char* const minor[kNumChords] = {"am", "f", "c", "g", "asus2", "dm", "em", "bdim"};
    for (int slot = 0; slot < kNumChords; ++slot) CHECK(chordIs(chord(9, 1, 0, slot), minor[slot]));
    CHECK(chordIs(chord(6, 0, 1, 7), "fm7b5"));  // f# major: the chord on e#, which this app spells f
    CHECK(chordIs(chord(6, 0, 0, 1), "b"));
    CHECK(chordIs(chord(1, 2, 0, 0), "c#m"));  // c# dorian
    // five notes are not enough for a chord on every note: some have no third, one is c with e under it
    const char* const penta[kNumChords] = {"c", "dsus2", "am", "gsus2", "csus2", "dsus4", "c/e", "gsus4"};
    for (int slot = 0; slot < kNumChords; ++slot) CHECK(chordIs(chord(0, 6, 0, slot), penta[slot]));
    CHECK(chordIs(chord(0, 6, 1, 6), "cadd9/e"));
    CHECK(chordIs(chord(0, 6, 1, 0), "c6"));
    const char* const pentaMinor[kNumChords] = {"am", "dsus2", "c", "gsus2", "asus4", "dsus4", "c/e", "gsus4"};
    for (int slot = 0; slot < kNumChords; ++slot) CHECK(chordIs(chord(9, 7, 0, slot), pentaMinor[slot]));

    // In every key, scale and shape: only notes of the scale, three or four
    // different ones, a name for each chord and no name twice.
    bool inScale = true, counts = true, named = true, distinct = true, different = true;
    for (int scaleIndex = 0; scaleIndex < siu::drift::kNumScales; ++scaleIndex) {
        const siu::drift::Scale& s = siu::drift::scale(scaleIndex);
        for (int key = 0; key < 12; ++key) {
            for (int shape = 0; shape < kNumShapes; ++shape) {
                Chord chords[kNumChords];
                for (int slot = 0; slot < kNumChords; ++slot) {
                    const Chord now = chord(key, scaleIndex, shape, slot);
                    chords[slot] = now;
                    counts = counts && now.count == (shape == 1 ? 4 : 3);
                    named = named && now.name[0] != '\0' && std::strchr(now.name, '?') == nullptr;
                    for (int i = 0; i < now.count; ++i) {
                        const int pitchClass = ((now.tones[i] - key) % 12 + 12) % 12;
                        bool found = false;
                        for (int n = 0; n < s.count; ++n) found = found || s.semitones[n] == pitchClass;
                        inScale = inScale && found && now.tones[i] >= 0 && now.tones[i] < 12;
                        for (int other = 0; other < i; ++other)
                            different = different && now.tones[other] != now.tones[i];
                    }
                    for (int other = 0; other < slot; ++other) {
                        distinct = distinct && std::strcmp(chords[other].name, now.name) != 0;
                    }
                }
            }
        }
    }
    CHECK(inScale);
    CHECK(counts);
    CHECK(named);
    CHECK(distinct);
    CHECK(different);
    // Odd numbers are clamped instead of read from outside the tables
    CHECK(chordIs(chord(0, 99, 99, 99), chord(0, siu::drift::kNumScales - 1, kNumShapes - 1, kNumChords - 1).name));
    CHECK(chordIs(chord(0, -3, -3, -3), "c"));
    CHECK(std::strcmp(shapeName(1), "rich") == 0);
    CHECK(std::strcmp(chordSoundName(99), "glass") == 0);
    CHECK(std::strcmp(noteSoundName(0), "harp") == 0);
    CHECK(std::strcmp(arpName(3), "bounce") == 0);
    CHECK(std::strcmp(paceName(-1), "4th") == 0);
}

void testSwayStrings() {
    using namespace siu::sway;
    // The reeds are the notes of the chord from the key note upwards
    const Chord c = chord(0, 0, 0, 0);
    const int cNotes[kNumStrings] = {48, 52, 55, 60, 64, 67, 72, 76, 79, 84};
    for (int string = 0; string < kNumStrings; ++string) CHECK_EQ(stringNote(c, 0, 0, string), cNotes[string]);
    const Chord f = chord(0, 0, 0, 1);
    const int fNotes[kNumStrings] = {48, 53, 57, 60, 65, 69, 72, 77, 81, 84};
    for (int string = 0; string < kNumStrings; ++string) CHECK_EQ(stringNote(f, 0, 0, string), fNotes[string]);
    const Chord cmaj7 = chord(0, 0, 1, 0);
    const int richNotes[kNumStrings] = {48, 52, 55, 59, 60, 64, 67, 71, 72, 76};
    for (int string = 0; string < kNumStrings; ++string) CHECK_EQ(stringNote(cmaj7, 0, 0, string), richNotes[string]);
    CHECK_EQ(stringNote(c, 0, -1, 0), 36);
    CHECK_EQ(stringNote(c, 9, 1, 0), 72);   // key of a: c is the lowest note of the chord above the key note
    CHECK_EQ(stringNote(c, 0, 0, -4), 48);  // out of range reeds are clamped
    CHECK_EQ(stringNote(c, 0, 0, 99), 84);
    CHECK(stringIsRoot(c, 0, 0, 0));
    CHECK(!stringIsRoot(c, 0, 0, 1));
    CHECK(stringIsRoot(c, 0, 0, 3));
    CHECK(!stringIsRoot(f, 0, 0, 0));
    CHECK(stringIsRoot(f, 0, 0, 1));

    // A reed stays near where it was when the chord changes: that is what
    // makes a strum over a chord change sound like one instrument. Open
    // chords are wide, so there a reed moves a little further.
    int furthest[kNumShapes] = {};
    bool rising = true;
    for (int scaleIndex = 0; scaleIndex < siu::drift::kNumScales; ++scaleIndex) {
        for (int shape = 0; shape < kNumShapes; ++shape) {
            for (int from = 0; from < kNumChords; ++from) {
                const Chord a = chord(4, scaleIndex, shape, from);
                for (int string = 1; string < kNumStrings; ++string) {
                    rising = rising && stringNote(a, 4, 0, string) > stringNote(a, 4, 0, string - 1);
                }
                for (int to = 0; to < kNumChords; ++to) {
                    const Chord b = chord(4, scaleIndex, shape, to);
                    for (int string = 0; string < kNumStrings; ++string) {
                        furthest[shape] = std::max(furthest[shape],
                                                   std::abs(stringNote(a, 4, 0, string) - stringNote(b, 4, 0, string)));
                    }
                }
            }
        }
    }
    CHECK(rising);
    CHECK(furthest[0] <= 5);
    CHECK(furthest[1] <= 5);
    CHECK(furthest[2] <= 7);

    // The chord itself: a bass note close to the key note, the chord above it
    int notes[kMaxPadNotes] = {};
    CHECK_EQ(padNotes(c, 0, 0, 0, notes), 4);
    CHECK_EQ(notes[0], 48);
    CHECK_EQ(notes[1], 60);
    CHECK_EQ(notes[2], 64);
    CHECK_EQ(notes[3], 55);
    CHECK_EQ(padNotes(chord(0, 0, 0, 3), 0, 0, 0, notes), 4);  // g: the bass goes down, not up
    CHECK_EQ(notes[0], 43);
    // Lifted, the chord climbs through its inversions, a note at a time
    CHECK_EQ(padNotes(c, 0, 0, 2, notes), 4);
    CHECK_EQ(notes[3], 67);
    CHECK_EQ(padNotes(c, 0, 0, 12, notes), 4);
    CHECK_EQ(notes[1], 72);
    CHECK_EQ(padNotes(c, 0, 0, -12, notes), 3);  // at the bottom the root is the bass note itself
    CHECK_EQ(padNotes(cmaj7, 0, 0, 0, notes), 5);
    CHECK_EQ(padNotes(c, 0, 0, 99, notes), 4);  // clamped
    CHECK_EQ(notes[1], 72);
}

// Renders `frames` frames in blocks of 512 and keeps them.
std::vector<float> capture(Engine& engine, int frames) {
    std::vector<float> out(static_cast<size_t>(frames) * 2);
    for (int done = 0; done < frames; done += 512) {
        engine.render(out.data() + static_cast<size_t>(done) * 2, std::min(512, frames - done));
    }
    return out;
}

double midiHertz(int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); }

// How much of one pitch there is in a stretch of stereo audio.
double toneLevel(const std::vector<float>& audio, double hertz) {
    double real = 0.0, imaginary = 0.0;
    const size_t frames = audio.size() / 2;
    for (size_t i = 0; i < frames; ++i) {
        const double phase = 2.0 * 3.14159265358979323846 * hertz * static_cast<double>(i) / siu::kSampleRate;
        const double value = audio[2 * i] + audio[2 * i + 1];
        real += value * std::cos(phase);
        imaginary += value * std::sin(phase);
    }
    return std::sqrt(real * real + imaginary * imaginary) / static_cast<double>(frames);
}

// The same for a note of the chord: its two waves are a little apart in pitch
// and drift in and out of step, so look a little to both sides as well.
double noteLevel(const std::vector<float>& audio, int note) {
    double sum = 0.0;
    for (int offset = -2; offset <= 2; ++offset) {
        const double level = toneLevel(audio, midiHertz(note) * (1.0 + 0.002 * offset));
        sum += level * level;
    }
    return std::sqrt(sum);
}

double energy(const std::vector<float>& audio, int from, int to, int channel) {
    double sum = 0.0;
    for (int i = from; i < to; ++i) {
        const double value = audio[static_cast<size_t>(2 * i + channel)];
        sum += value * value;
    }
    return sum;
}

void testSwaySettings() {
    auto engine = std::make_unique<Engine>();
    siu::Sway& sway = engine->sway();
    CHECK(!sway.chordHeld());  // quiet until asked
    sway.setOctave(7);
    CHECK_EQ(sway.octave(), siu::sway::kMaxOctave);
    sway.setChordLevel(-2);
    CHECK_EQ(sway.chordLevel(), 0);
    sway.setTone(55);
    CHECK_EQ(sway.tone(), siu::sway::kMaxLevel);
    sway.setEcho(-1);
    CHECK_EQ(sway.echo(), 0);
    // The named settings go round in a circle
    sway.setShape(siu::sway::kNumShapes);
    CHECK_EQ(sway.shape(), 0);
    sway.setChordSound(-1);
    CHECK_EQ(sway.chordSound(), siu::sway::kNumChordSounds - 1);
    sway.setNoteSound(siu::sway::kNumNoteSounds + 1);
    CHECK_EQ(sway.noteSound(), 1);
    sway.setArp(-1);
    CHECK_EQ(sway.arp(), siu::sway::kNumArps - 1);
    sway.setPace(siu::sway::kNumPaces);
    CHECK_EQ(sway.pace(), 0);
    sway.setHandStart(99);
    CHECK_EQ(sway.handStart(), siu::sway::kNumStrings - siu::sway::kHandSize);
    sway.setHandStart(-1);
    CHECK_EQ(sway.handStart(), 0);

    // The chord follows drift's key and scale
    engine->drift().setKey(9);
    engine->drift().setScale(1);
    sway.setShape(0);
    sway.holdChord(2);
    CHECK(sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 2);
    CHECK(chordIs(sway.chordNow(), "c"));
    sway.holdChord(-1);  // no such chord: nothing changes
    sway.holdChord(siu::sway::kNumChords);
    CHECK_EQ(sway.chordSlot(), 2);
    sway.releaseChord();
    CHECK(!sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 2);  // the reeds stay tuned to it

    // Bad notes and bad numbers are ignored instead of reaching the audio thread
    sway.pluck(-1, 1.0f);
    sway.pluck(siu::sway::kNumStrings, 1.0f);
    sway.pluck(0, std::nanf(""));
    sway.setBloom(std::nanf(""), std::numeric_limits<float>::infinity());
    sway.setLift(std::nanf(""));
    sway.setShimmer(std::nanf(""));
    const Levels levels = renderSeconds(*engine, 0.2f);
    CHECK(levels.peak == 0.0f);
    CHECK(levels.finite);
}

void testSwayPluck() {
    // Every note sound plays the note of its reed, in tune
    for (int sound = 0; sound < siu::sway::kNumNoteSounds; ++sound) {
        auto engine = std::make_unique<Engine>();
        siu::Sway& sway = engine->sway();
        engine->drift().setKey(0);
        engine->drift().setScale(0);
        sway.setNoteSound(sound);
        sway.setEcho(0);
        CHECK_EQ(sway.stringTriggerCount(6), 0u);
        sway.pluck(6, 0.8f);  // c5 in the chord of c
        const std::vector<float> audio = capture(*engine, siu::kSampleRate / 2);
        CHECK_EQ(sway.stringTriggerCount(6), 1u);
        CHECK(std::fabs(sway.stringTriggerVelocity(6) - 0.8f) < 1e-6f);
        const double note = toneLevel(audio, midiHertz(72));
        CHECK(note > 0.002);
        CHECK(note > 8.0 * toneLevel(audio, midiHertz(71)));
        CHECK(note > 8.0 * toneLevel(audio, midiHertz(73)));
        CHECK(engine->busPeak(siu::Bus::Sway) > 0.0f);
        float peak = 0.0f;
        bool finite = true;
        for (float value : audio) {
            peak = std::max(peak, std::fabs(value));
            finite = finite && std::isfinite(value);
        }
        CHECK(finite);
        CHECK(peak > 0.02f);
        CHECK(peak < 0.7f);
        // It rings out and then the engine is silent again, to the last bit
        renderSeconds(*engine, 20.0f);
        CHECK(renderSeconds(*engine, 0.1f).peak == 0.0f);
    }

    // A harder pluck is louder, and the lowest and highest notes there are stay sane
    auto engine = std::make_unique<Engine>();
    siu::Sway& sway = engine->sway();
    sway.setEcho(0);
    sway.pluck(4, 0.3f);
    const Levels soft = renderSeconds(*engine, 0.3f);
    renderSeconds(*engine, 20.0f);
    sway.pluck(4, 1.0f);
    const Levels hard = renderSeconds(*engine, 0.3f);
    CHECK(hard.rms > 2.0 * soft.rms);
    for (int sound = 0; sound < siu::sway::kNumNoteSounds; ++sound) {
        sway.setNoteSound(sound);
        engine->drift().setKey(0);
        sway.setOctave(siu::sway::kMinOctave);
        sway.pluck(0, 1.0f);
        const Levels low = renderSeconds(*engine, 0.5f);
        engine->drift().setKey(11);
        sway.setOctave(siu::sway::kMaxOctave);
        sway.pluck(siu::sway::kNumStrings - 1, 1.0f);
        const Levels high = renderSeconds(*engine, 0.5f);
        CHECK(low.finite && high.finite);
        CHECK(low.peak > 0.01f && low.peak < 0.92f);
        CHECK(high.peak > 0.005f && high.peak < 0.92f);
    }

    // A strum sends its notes at once and spreads them out itself
    auto strummer = std::make_unique<Engine>();
    strummer->sway().setEcho(0);
    strummer->sway().pluck(2, 0.8f, 0);
    strummer->sway().pluck(3, 0.8f, 960);  // 20 ms later
    renderFrames(*strummer, 480);
    CHECK_EQ(strummer->sway().stringTriggerCount(2), 1u);
    CHECK_EQ(strummer->sway().stringTriggerCount(3), 0u);
    renderFrames(*strummer, 600);
    CHECK_EQ(strummer->sway().stringTriggerCount(3), 1u);
    // More notes at once than there are voices: nothing breaks
    for (int round = 0; round < 6; ++round) {
        for (int string = 0; string < siu::sway::kNumStrings; ++string) strummer->sway().pluck(string, 1.0f);
        const Levels levels = renderSeconds(*strummer, 0.05f);
        CHECK(levels.finite);
        CHECK(levels.peak <= 0.92f + 1e-4f);
    }
}

void testSwayChordPad() {
    for (int sound = 0; sound < siu::sway::kNumChordSounds; ++sound) {
        auto engine = std::make_unique<Engine>();
        siu::Sway& sway = engine->sway();
        engine->drift().setScale(0);  // c major
        sway.setChordSound(sound);
        sway.setEcho(0);
        sway.holdChord(0);
        const std::vector<float> audio = capture(*engine, siu::kSampleRate);
        CHECK(sway.padLevel() > 0.95f);
        CHECK(engine->busPeak(siu::Bus::Sway) > 0.01f);
        // The chord of c: its bass note is there, the note next to it is not
        CHECK(noteLevel(audio, 48) > 5.0 * noteLevel(audio, 49));
        float peak = 0.0f;
        for (float value : audio) peak = std::max(peak, std::fabs(value));
        CHECK(peak > 0.03f);
        CHECK(peak < 0.6f);
        // It starts softly: no click at the first frame
        CHECK(std::fabs(audio[static_cast<size_t>(2 * (kLate + 2))]) < 0.01f);

        // Another chord takes over without a hole and without a jump
        sway.holdChord(1);
        const std::vector<float> change = capture(*engine, siu::kSampleRate / 2);
        float jump = 0.0f, changePeak = 0.0f;
        for (size_t i = 2; i < change.size(); ++i) {
            jump = std::max(jump, std::fabs(change[i] - change[i - 2]));
            changePeak = std::max(changePeak, std::fabs(change[i]));
        }
        CHECK(changePeak > 0.03f);
        CHECK(jump < 0.25f);
        CHECK(noteLevel(change, 53) > 3.0 * noteLevel(change, 54));  // f in the bass now

        // Let go: it fades, and after a while the engine is silent to the last bit
        sway.releaseChord();
        renderSeconds(*engine, 0.5f);
        CHECK(sway.padLevel() < 0.05f);
        renderSeconds(*engine, 3.0f);
        CHECK(renderSeconds(*engine, 0.1f).peak == 0.0f);
        CHECK(sway.padLevel() == 0.0f);
    }

    auto engine = std::make_unique<Engine>();
    siu::Sway& sway = engine->sway();
    engine->drift().setScale(0);
    sway.setEcho(0);
    // Chord level 0 leaves only the reeds
    sway.setChordLevel(0);
    sway.holdChord(0);
    CHECK(renderSeconds(*engine, 0.5f).peak == 0.0f);
    // A louder chord is louder, and the raised hand makes it brighter and louder still
    sway.setChordLevel(3);
    renderSeconds(*engine, 0.5f);
    const Levels quiet = renderSeconds(*engine, 0.5f);
    sway.setChordLevel(9);
    renderSeconds(*engine, 0.5f);
    const Levels loud = renderSeconds(*engine, 0.5f);
    CHECK(loud.rms > 2.0 * quiet.rms);
    sway.setBloom(0.0f, 1.0f);
    renderSeconds(*engine, 0.5f);
    const Levels raised = renderSeconds(*engine, 0.5f);
    sway.setBloom(0.0f, -1.0f);
    renderSeconds(*engine, 0.5f);
    const Levels lowered = renderSeconds(*engine, 0.5f);
    CHECK(raised.rms > 1.3 * loud.rms);
    CHECK(lowered.rms < 0.8 * loud.rms);
    CHECK(raised.finite && lowered.finite);
    // Lifted, other notes sound: the chord has moved up
    sway.setBloom(0.0f, 0.0f);
    sway.setLift(0.0f);
    renderSeconds(*engine, 0.5f);
    const std::vector<float> low = capture(*engine, siu::kSampleRate / 2);
    sway.setLift(1.0f);
    renderSeconds(*engine, 0.5f);
    const std::vector<float> high = capture(*engine, siu::kSampleRate / 2);
    CHECK(noteLevel(low, 55) > 4.0 * noteLevel(high, 55));  // g3 and e4 are in the low chord only
    CHECK(noteLevel(low, 64) > 4.0 * noteLevel(high, 64));
    CHECK(noteLevel(high, 76) > 4.0 * noteLevel(high, 64));  // where the lifted chord has its e
    CHECK(noteLevel(high, 48) > 0.5 * noteLevel(low, 48));   // the bass note stays where it is
    // A change of sound while the chord plays: no click
    sway.setLift(0.0f);
    renderSeconds(*engine, 0.5f);
    sway.setChordSound(2);
    const std::vector<float> swap = capture(*engine, siu::kSampleRate / 4);
    float jump = 0.0f;
    for (size_t i = 2; i < swap.size(); ++i) jump = std::max(jump, std::fabs(swap[i] - swap[i - 2]));
    CHECK(jump < 0.25f);

    // The mixer has a fader for all of it
    engine->setBusLevel(siu::Bus::Sway, 0);
    renderSeconds(*engine, 0.2f);
    const Levels muted = renderSeconds(*engine, 0.2f);
    CHECK(muted.peak < 1e-6f);
    CHECK(engine->busPeak(siu::Bus::Sway) < 1e-6f);
    CHECK(sway.padLevel() > 0.9f);  // still playing behind the closed fader
}

struct Plucked {
    int frame;
    int string;
};

// Renders one frame at a time and returns which reeds rang on which frame.
std::vector<Plucked> pluckFrames(Engine& engine, int frames) {
    std::vector<Plucked> result;
    float out[2];
    uint32_t seen[siu::sway::kNumStrings];
    for (int string = 0; string < siu::sway::kNumStrings; ++string)
        seen[string] = engine.sway().stringTriggerCount(string);
    for (int frame = 0; frame < frames; ++frame) {
        engine.render(out, 1);
        for (int string = 0; string < siu::sway::kNumStrings; ++string) {
            const uint32_t now = engine.sway().stringTriggerCount(string);
            if (now != seen[string]) {
                result.push_back({frame, string});
                seen[string] = now;
            }
        }
    }
    return result;
}

void testSwayArp() {
    const int step = 6000;  // a 16th note at 120 bpm
    {
        // With the sequencer: on its 16th notes, to the sample, up the four reeds under the hand
        auto engine = std::make_unique<Engine>();
        siu::Sway& sway = engine->sway();
        engine->setTempo(120.0f);
        sway.setChordLevel(0);
        sway.setEcho(0);
        sway.setArp(1);
        sway.setPace(2);
        engine->play();
        sway.holdChord(0);
        const std::vector<Plucked> notes = pluckFrames(*engine, 8 * step + 10);
        CHECK_EQ(notes.size(), 9u);
        for (size_t i = 0; i < notes.size(); ++i) {
            CHECK_EQ(notes[i].frame, static_cast<int>(i) * step);
            CHECK_EQ(notes[i].string, 3 + static_cast<int>(i % 4));
        }
        CHECK(std::fabs(sway.stringTriggerVelocity(3) - 0.82f) < 1e-6f);  // the beat is the loudest
        CHECK(sway.stringTriggerVelocity(4) < sway.stringTriggerVelocity(5));

        // The hand moves: the arpeggio moves with it. Slower: every 8th note
        sway.setHandStart(0);
        sway.setPace(1);
        const std::vector<Plucked> eighths = pluckFrames(*engine, 8 * step);
        CHECK_EQ(eighths.size(), 4u);
        for (size_t i = 0; i < eighths.size(); ++i) {
            CHECK_EQ(eighths[i].frame, static_cast<int>(i + 1) * 2 * step - 10);
            CHECK(eighths[i].string >= 0 && eighths[i].string < 4);
        }
        sway.setPace(0);
        CHECK_EQ(pluckFrames(*engine, 16 * step).size(), 4u);  // quarter notes

        // Let go of the chord and the arpeggio stops; arp off, and a held chord plays no notes
        sway.releaseChord();
        CHECK(pluckFrames(*engine, 8 * step).empty());
        sway.setArp(0);
        sway.holdChord(1);
        CHECK(pluckFrames(*engine, 8 * step).empty());
    }
    {
        // Down, bounce and scatter
        const int expected[2][8] = {{6, 5, 4, 3, 6, 5, 4, 3}, {3, 4, 5, 6, 5, 4, 3, 4}};
        for (int mode = 2; mode <= 3; ++mode) {
            auto engine = std::make_unique<Engine>();
            engine->setTempo(120.0f);
            engine->sway().setChordLevel(0);
            engine->sway().setArp(mode);
            engine->sway().setPace(2);
            engine->play();
            engine->sway().holdChord(0);
            const std::vector<Plucked> notes = pluckFrames(*engine, 8 * step - 10);
            CHECK_EQ(notes.size(), 8u);
            for (size_t i = 0; i < notes.size() && i < 8; ++i) CHECK_EQ(notes[i].string, expected[mode - 2][i]);
        }
        auto engine = std::make_unique<Engine>();
        engine->setTempo(120.0f);
        engine->sway().setChordLevel(0);
        engine->sway().setArp(4);
        engine->sway().setPace(2);
        engine->play();
        engine->sway().holdChord(0);
        const std::vector<Plucked> notes = pluckFrames(*engine, 64 * step - 10);
        CHECK_EQ(notes.size(), 64u);
        bool repeats = false, inHand = true;
        bool used[siu::sway::kNumStrings] = {};
        for (size_t i = 0; i < notes.size(); ++i) {
            repeats = repeats || (i > 0 && notes[i].string == notes[i - 1].string);
            inHand = inHand && notes[i].string >= 3 && notes[i].string <= 6;
            used[notes[i].string] = true;
        }
        CHECK(!repeats);
        CHECK(inHand);
        CHECK(used[3] && used[4] && used[5] && used[6]);
    }
    {
        // A chord pressed a moment after a 16th note still gets that note, a little late.
        // Pressed later than that, it waits for the next one.
        auto engine = std::make_unique<Engine>();
        siu::Sway& sway = engine->sway();
        engine->setTempo(120.0f);
        sway.setChordLevel(0);
        sway.setArp(1);
        sway.setPace(2);
        engine->play();
        CHECK(pluckFrames(*engine, 4 * step + 1000).empty());
        sway.holdChord(0);
        const std::vector<Plucked> late = pluckFrames(*engine, 2 * step);
        CHECK_EQ(late.size(), 3u);
        if (late.size() == 3) {
            CHECK_EQ(late[0].frame, 0);
            CHECK_EQ(late[0].string, 3);
            CHECK_EQ(late[1].frame, step - 1000);
            CHECK_EQ(late[1].string, 4);
        }
        sway.releaseChord();
        pluckFrames(*engine, 3000);  // now 2000 frames before a 16th note, 4000 after the last
        sway.holdChord(0);
        const std::vector<Plucked> waited = pluckFrames(*engine, step);
        CHECK_EQ(waited.size(), 1u);
        if (!waited.empty()) {
            CHECK_EQ(waited[0].frame, 2000);
            CHECK_EQ(waited[0].string, 3);  // a new chord starts the pattern over
        }
    }
    {
        // Without the sequencer sway counts 16th notes itself: the first note comes with the chord
        auto engine = std::make_unique<Engine>();
        siu::Sway& sway = engine->sway();
        engine->setTempo(120.0f);
        engine->setSwing(0.6f);
        sway.setChordLevel(0);
        sway.setArp(1);
        sway.setPace(2);
        pluckFrames(*engine, 777);
        sway.holdChord(0);
        // The swing of the sequencer, here too: every second 16th note comes later
        const int swung = static_cast<int>(std::ceil(2.0 * static_cast<double>(engine->swing()) * step - 1e-6));
        CHECK(swung >= 7200 && swung <= 7201);
        const std::vector<Plucked> notes = pluckFrames(*engine, 4 * step);
        CHECK_EQ(notes.size(), 4u);
        if (notes.size() == 4) {
            CHECK_EQ(notes[0].frame, 0);
            CHECK_EQ(notes[1].frame, swung);
            CHECK_EQ(notes[2].frame, 2 * step);
            CHECK_EQ(notes[3].frame, 2 * step + swung);
            CHECK_EQ(notes[3].string, 6);
        }
        // Play is pressed: the sequencer's clock takes over, from its first step
        engine->play();
        const std::vector<Plucked> synced = pluckFrames(*engine, 2 * step);
        CHECK_EQ(synced.size(), 2u);
        if (synced.size() == 2) {
            CHECK_EQ(synced[0].frame, 0);
            CHECK_EQ(synced[1].frame, swung);
        }
    }
}

void testSwayEcho() {
    // A short note: the reed e of the chord c is plucked, then the chord changes to f, where e has no place.
    const auto blip = [](Engine& engine) {
        engine.drift().setScale(0);
        engine.sway().setChordLevel(0);
        engine.sway().setNoteSound(1);
        engine.sway().pluck(1, 1.0f);
        std::vector<float> audio = capture(engine, 2400);
        engine.sway().holdChord(1);
        const std::vector<float> rest = capture(engine, 60000 - 2400);
        audio.insert(audio.end(), rest.begin(), rest.end());
        return audio;
    };
    auto dry = std::make_unique<Engine>();
    dry->setTempo(120.0f);
    dry->sway().setEcho(0);
    const std::vector<float> without = blip(*dry);
    auto wet = std::make_unique<Engine>();
    wet->setTempo(120.0f);
    wet->sway().setEcho(10);
    std::vector<float> with = blip(*wet);
    for (size_t i = 0; i < with.size(); ++i) with[i] -= without[i];  // what is left is the echo alone

    // Three 16th notes at 120 bpm are 18000 frames: nothing before that, then left, then right
    const int delay = 18000;
    CHECK(energy(with, 0, delay + kLate - 64, 0) + energy(with, 0, delay + kLate - 64, 1) < 1e-9);
    const double firstLeft = energy(with, delay, 2 * delay, 0), firstRight = energy(with, delay, 2 * delay, 1);
    const double secondLeft = energy(with, 2 * delay, 3 * delay, 0),
                 secondRight = energy(with, 2 * delay, 3 * delay, 1);
    CHECK(firstLeft > 1e-3);
    CHECK(firstLeft > 4.0 * firstRight);
    CHECK(secondRight > 4.0 * secondLeft);
    CHECK(secondRight < firstLeft);  // every repeat is softer
    CHECK(secondRight > 0.05 * firstLeft);

    // Less echo is less echo, and it follows the tempo
    auto some = std::make_unique<Engine>();
    some->setTempo(120.0f);
    some->sway().setEcho(4);
    std::vector<float> little = blip(*some);
    for (size_t i = 0; i < little.size(); ++i) little[i] -= without[i];
    CHECK(energy(little, delay, 2 * delay, 0) < 0.5 * firstLeft);
    CHECK(energy(little, delay, 2 * delay, 0) > 1e-5);
    auto slowDry = std::make_unique<Engine>();
    slowDry->setTempo(60.0f);
    slowDry->sway().setEcho(0);
    const std::vector<float> slowWithout = blip(*slowDry);
    auto slow = std::make_unique<Engine>();
    slow->setTempo(60.0f);
    slow->sway().setEcho(10);
    std::vector<float> slowWith = blip(*slow);
    for (size_t i = 0; i < slowWith.size(); ++i) slowWith[i] -= slowWithout[i];
    CHECK(energy(slowWith, 0, 2 * delay + kLate - 64, 0) < 1e-9);
    CHECK(energy(slowWith, 2 * delay, 3 * delay, 0) > 1e-3);

    // The echo dies away, and then the engine is silent to the last bit
    wet->sway().releaseChord();
    const Levels tail = renderSeconds(*wet, 25.0f);
    CHECK(tail.finite);
    CHECK(renderSeconds(*wet, 0.1f).peak == 0.0f);

    // An echo that has died away leaves nothing behind. After a fast tune, a note at a slow tempo
    // sounds as it does on an instrument that was never played: no old echo comes back in the
    // longer one, and the new one has the length of the new tempo from its first repeat.
    const auto slowNote = [](Engine& engine) {
        engine.setTempo(40.0f);
        engine.sway().setEcho(10);
        engine.sway().pluck(4, 0.05f);
        return capture(engine, 3 * siu::kSampleRate);
    };
    const auto keys = [] {
        auto engine = std::make_unique<Engine>();
        engine->sway().setChordLevel(0);
        engine->sway().setNoteSound(3);  // keys: the same wave every time, no noise in it
        return engine;
    };
    auto played = keys();
    played->setTempo(240.0f);
    played->sway().setEcho(2);
    for (int reed = 0; reed < 8; ++reed) {
        played->sway().pluck(reed, 1.0f);
        renderSeconds(*played, 0.1f);
    }
    renderSeconds(*played, 30.0f);
    CHECK(renderSeconds(*played, 0.1f).peak == 0.0f);
    auto fresh = keys();
    const std::vector<float> after = slowNote(*played), clean = slowNote(*fresh);
    float apart = 0.0f, loudest = 0.0f;
    for (size_t i = 0; i < after.size(); ++i) {
        apart = std::max(apart, std::fabs(after[i] - clean[i]));
        loudest = std::max(loudest, std::fabs(clean[i]));
    }
    CHECK(loudest > 1e-3f);
    CHECK(apart < 1e-5f);
}

void testSwayHarmonyStaysClean() {
    // The note c is in the chords c and f: it rings on when the chord changes. The note e is not: it fades.
    const auto ringing = [](int string, bool change) {
        auto engine = std::make_unique<Engine>();
        engine->drift().setScale(0);
        engine->sway().setChordLevel(0);
        engine->sway().setEcho(0);
        engine->sway().pluck(string, 1.0f);
        renderSeconds(*engine, 0.1f);
        if (change) engine->sway().holdChord(1);
        renderSeconds(*engine, 0.5f);
        return renderSeconds(*engine, 0.2f).rms;
    };
    CHECK(ringing(0, true) > 0.5 * ringing(0, false));
    CHECK(ringing(0, false) > 1e-3);
    CHECK(ringing(1, false) > 1e-3);
    CHECK(ringing(1, true) < 0.01 * ringing(1, false));

    // A reed that is plucked again does not pile up on itself
    auto engine = std::make_unique<Engine>();
    engine->sway().setEcho(0);
    for (int i = 0; i < 40; ++i) {
        engine->sway().pluck(5, 1.0f);
        const Levels levels = renderSeconds(*engine, 0.03f);
        CHECK(levels.peak < 0.6f);
    }
}

void testSwayHands() {
    // The raised hand makes the notes brighter, the lowered hand duller: measured as how fast the wave moves
    const auto roughness = [](float bloom, float shimmer) {
        auto engine = std::make_unique<Engine>();
        engine->sway().setEcho(0);
        engine->sway().setBloom(bloom, 0.0f);
        engine->sway().setShimmer(shimmer);
        engine->sway().pluck(3, 0.8f);
        const std::vector<float> audio = capture(*engine, siu::kSampleRate / 2);
        double moved = 0.0, sum = 0.0;
        bool finite = true;
        for (size_t i = 2; i < audio.size(); ++i) {
            moved += std::fabs(audio[i] - audio[i - 2]);
            sum += std::fabs(audio[i]);
            finite = finite && std::isfinite(audio[i]);
        }
        CHECK(finite);
        return moved / sum;
    };
    const double plain = roughness(0.0f, 0.0f);
    CHECK(roughness(1.0f, 0.0f) > 1.2 * plain);
    CHECK(roughness(-1.0f, 0.0f) < 0.75 * plain);

    // Shaking bends the pitch up and down: the note is no longer one thin line
    const auto spread = [](float shimmer) {
        auto engine = std::make_unique<Engine>();
        engine->sway().setEcho(0);
        engine->sway().setNoteSound(4);  // glow: close to a pure tone
        engine->sway().setShimmer(shimmer);
        engine->sway().pluck(6, 0.8f);
        renderSeconds(*engine, 0.3f);
        const std::vector<float> audio = capture(*engine, siu::kSampleRate);
        return toneLevel(audio, midiHertz(72) * 1.012) / toneLevel(audio, midiHertz(72));
    };
    CHECK(spread(1.0f) > 5.0 * spread(0.0f));
    CHECK(spread(0.0f) < 0.15);

    // A shake that ended while notes rang leaves nothing behind either: the next note that
    // starts under a shaking hand swells in from silence, as that sound does.
    auto engine = std::make_unique<Engine>();
    engine->sway().setEcho(0);
    engine->sway().setNoteSound(4);
    engine->sway().setShimmer(1.0f);
    for (int reed = 3; reed <= 6; ++reed) engine->sway().pluck(reed, 1.0f);
    renderSeconds(*engine, 0.05f);
    engine->sway().setShimmer(0.0f);
    renderSeconds(*engine, 30.0f);
    CHECK(renderSeconds(*engine, 0.1f).peak == 0.0f);
    engine->sway().setShimmer(1.0f);
    engine->sway().pluck(4, 1.0f);
    const std::vector<float> start = capture(*engine, kLate + 24);
    float early = 0.0f;
    for (size_t i = static_cast<size_t>(kLate) * 2; i < start.size(); ++i) early = std::max(early, std::fabs(start[i]));
    CHECK(early < 0.01f);
}

void testSwayUnderTheBeat() {
    // Everything at once: the beat, the drone, a chord, an arpeggio and a strum. The limiter holds the sum.
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(4800, 0.9f);
    engine->setPadSample(0, &tone);
    for (int index = 0; index < siu::kNumSteps; index += 4) engine->setStep(0, 0, index, hit(127));
    engine->drift().setOn(true);
    engine->sway().setArp(1);
    engine->sway().setPace(2);
    engine->sway().setEcho(10);
    engine->sway().setChordLevel(10);
    engine->play();
    engine->sway().holdChord(0);
    const uint32_t before = engine->padTriggerCount(0);
    Levels all;
    for (int round = 0; round < 20; ++round) {
        for (int string = 0; string < siu::sway::kNumStrings; ++string)
            engine->sway().pluck(string, 1.0f, string * 200);
        engine->sway().holdChord(round % siu::sway::kNumChords);
        engine->sway().setBloom(round % 2 == 0 ? 1.0f : -1.0f, round % 3 == 0 ? 1.0f : -0.5f);
        engine->sway().setLift(round % 4 == 0 ? 1.0f : -1.0f);
        engine->sway().setShimmer(round % 5 == 0 ? 1.0f : 0.0f);
        const Levels levels = renderSeconds(*engine, 0.25f);
        all.finite = all.finite && levels.finite;
        all.peak = std::max(all.peak, levels.peak);
    }
    CHECK(all.finite);
    CHECK(all.peak <= 0.92f + 1e-4f);
    CHECK(all.peak > 0.3f);
    CHECK(engine->padTriggerCount(0) - before >= 8);  // the sequencer keeps its beat: quarters at 96 bpm
}

void testSwayInProject() {
    auto first = std::make_unique<Engine>();
    siu::Sway& sway = first->sway();
    sway.setOctave(-1);
    sway.setShape(2);
    sway.setChordSound(3);
    sway.setChordLevel(2);
    sway.setNoteSound(4);
    sway.setTone(9);
    sway.setEcho(7);
    sway.setArp(3);
    sway.setPace(2);
    sway.holdChord(5);  // what the hands do is not part of a project
    first->setBusLevel(siu::Bus::Sway, 3);
    const std::string text = siu::serializeProject(*first);
    CHECK(text.find("sway echo 7\n") != std::string::npos);
    CHECK(text.find("mix sway 3\n") != std::string::npos);

    auto second = std::make_unique<Engine>();
    std::string error;
    CHECK(siu::parseProject(*second, text, &error));
    const siu::Sway& loaded = second->sway();
    CHECK_EQ(loaded.octave(), -1);
    CHECK_EQ(loaded.shape(), 2);
    CHECK_EQ(loaded.chordSound(), 3);
    CHECK_EQ(loaded.chordLevel(), 2);
    CHECK_EQ(loaded.noteSound(), 4);
    CHECK_EQ(loaded.tone(), 9);
    CHECK_EQ(loaded.echo(), 7);
    CHECK_EQ(loaded.arp(), 3);
    CHECK_EQ(loaded.pace(), 2);
    CHECK(!loaded.chordHeld());
    CHECK_EQ(second->busLevel(siu::Bus::Sway), 3);

    // A project from before sway keeps the defaults; odd values are clamped or skipped
    auto third = std::make_unique<Engine>();
    CHECK(siu::parseProject(*third, "switch-it-up project 1\ntempo 100\nmix drift 4\n", &error));
    CHECK_EQ(third->sway().chordLevel(), 5);
    CHECK_EQ(third->sway().arp(), 0);
    CHECK_EQ(third->busLevel(siu::Bus::Sway), siu::kUnityMixLevel);
    CHECK_EQ(third->busLevel(siu::Bus::Drift), 4);
    CHECK(siu::parseProject(*third,
                            "switch-it-up project 1\nsway octave 9\nsway echo -4\nsway note 77\nsway arp -1\n"
                            "sway chords 3\nsway bogus 3\nsway tone\n",
                            &error));
    CHECK_EQ(third->sway().octave(), siu::sway::kMaxOctave);
    CHECK_EQ(third->sway().echo(), 0);
    CHECK_EQ(third->sway().noteSound(), 0);  // a sound this build does not have: the one it had stays
    CHECK_EQ(third->sway().arp(), 0);
    CHECK_EQ(third->sway().shape(), 0);
}

void testSwayDamp() {
    // A hand on the reeds stops what rings
    auto ringing = std::make_unique<Engine>();
    auto stopped = std::make_unique<Engine>();
    for (Engine* engine : {ringing.get(), stopped.get()}) {
        engine->sway().setEcho(0);
        engine->sway().pluck(2, 0.9f);
        engine->sway().pluck(5, 0.9f);
        renderSeconds(*engine, 0.2f);
    }
    CHECK(!stopped->sway().damped());
    stopped->sway().setDamped(true);
    CHECK(stopped->sway().damped());
    const Levels fading = renderSeconds(*stopped, 0.1f);
    CHECK(fading.finite);
    CHECK(largestStep(captureSeconds(*ringing, 0.1f)) < 0.2f);
    const Levels free = renderSeconds(*ringing, 0.1f);
    const Levels damped = renderSeconds(*stopped, 0.1f);
    CHECK(free.rms > 0.005);
    CHECK(damped.rms < 0.01 * free.rms);

    // While it lies there, a note is short and dry
    ringing->sway().pluck(4, 0.9f);
    stopped->sway().pluck(4, 0.9f);
    const Levels freeStart = renderSeconds(*ringing, 0.05f);
    const Levels dampedStart = renderSeconds(*stopped, 0.05f);
    CHECK(dampedStart.rms > 0.3 * freeStart.rms);  // it is a note all right
    renderSeconds(*ringing, 0.25f);
    renderSeconds(*stopped, 0.25f);
    const Levels freeLater = renderSeconds(*ringing, 0.1f);
    const Levels dampedLater = renderSeconds(*stopped, 0.1f);
    CHECK(freeLater.rms > 0.005);
    CHECK(dampedLater.rms < 0.01 * freeLater.rms);

    // The hand comes off again: notes ring as before
    stopped->sway().setDamped(false);
    stopped->sway().pluck(4, 0.9f);
    renderSeconds(*stopped, 0.4f);
    CHECK(renderSeconds(*stopped, 0.1f).rms > 0.005);

    // The chord is not a reed: it sounds on under the hand
    auto chord = std::make_unique<Engine>();
    chord->sway().setEcho(0);
    chord->sway().holdChord(0);
    renderSeconds(*chord, 0.3f);
    chord->sway().setDamped(true);
    renderSeconds(*chord, 0.3f);
    CHECK(renderSeconds(*chord, 0.2f).rms > 0.005);
    CHECK(chord->sway().padLevel() > 0.1f);
}

// ---- Motion: what a hand does with a sensor in it ----------------------------------

// A hand with a motion sensor in it. It reports what the sensor of a console
// would report while the hand moves: the pull of the earth, and how fast the
// hand turns.
struct TestHand {
    float gyro = 1.0f;                // -1: a gyro that counts the other way round, 0: one that says nothing
    float spin = 0.0f;                // turns per second the gyro reports on top, around x, whatever the hand does
    float jolt = 0.0f;                // g: how hard the hand shakes while it moves
    float lean = 0.0f, raise = 0.0f;  // radians: where the hand is now
    double time = 0.0;

    static void downAt(float leanNow, float raiseNow, float* down) {
        down[0] = std::sin(leanNow) * std::cos(raiseNow);
        down[1] = -std::sin(raiseNow);
        down[2] = -std::cos(leanNow) * std::cos(raiseNow);
    }

    // Moves to a new position in `seconds`: 60 frames a second with three readings each.
    void moveTo(siu::Motion& motion, float toLean, float toRaise, float seconds) {
        const int frames = std::max(1, static_cast<int>(std::lround(seconds * 60.0f)));
        const float fromLean = lean, fromRaise = raise;
        const float step = 1.0f / 180.0f;
        int reading = 0;
        for (int frame = 0; frame < frames; ++frame) {
            siu::MotionInput input;
            input.present = true;
            input.count = 3;
            for (int i = 0; i < 3; ++i) {
                ++reading;
                const float along = static_cast<float>(reading) / static_cast<float>(frames * 3);
                float before[3], now[3];
                downAt(lean, raise, before);
                lean = fromLean + (toLean - fromLean) * along;
                raise = fromRaise + (toRaise - fromRaise) * along;
                downAt(lean, raise, now);
                // Seen from the sensor "down" moves by down x turn, so the turn is its change x down.
                const float change[3] = {(now[0] - before[0]) / step, (now[1] - before[1]) / step,
                                         (now[2] - before[2]) / step};
                const float turn[3] = {change[1] * now[2] - change[2] * now[1], change[2] * now[0] - change[0] * now[2],
                                       change[0] * now[1] - change[1] * now[0]};
                time += step;
                siu::MotionSample& sample = input.samples[i];
                for (int axis = 0; axis < 3; ++axis) {
                    sample.accel[axis] = now[axis];
                    sample.gyro[axis] = gyro * turn[axis] / 6.2831853f;
                }
                sample.accel[0] += jolt * static_cast<float>(std::sin(6.2831853 * 9.0 * time));
                sample.gyro[0] += spin;
            }
            motion.update(input, 1.0 / 60.0);
        }
    }

    // Waves the hand about for a few seconds, the way a player does.
    void wave(siu::Motion& motion) {
        for (int round = 0; round < 3; ++round) {
            moveTo(motion, 0.5f, 0.1f, 0.3f);
            moveTo(motion, -0.4f, 0.4f, 0.4f);
            moveTo(motion, 0.2f, -0.4f, 0.3f);
            moveTo(motion, 0.0f, 0.0f, 0.3f);
        }
    }
};

void testMotion() {
    const double dt = 1.0 / 60.0;

    // No sensor: nothing to tell
    siu::Motion nobody;
    siu::MotionInput absent;
    for (int frame = 0; frame < 60; ++frame) nobody.update(absent, dt);
    CHECK(!nobody.present());
    CHECK(nobody.lean() == 0.0f && nobody.raise() == 0.0f && nobody.shake() == 0.0f);
    CHECK(!nobody.agreementKnown());
    nobody.center();  // asking for it early does no harm
    CHECK(!nobody.present());

    // The way the hand holds the sensor at first is the rest position
    siu::Motion motion;
    TestHand hand;
    hand.moveTo(motion, 0.0f, 0.0f, 0.1f);
    CHECK(!motion.present());  // it takes a moment to be sure
    hand.moveTo(motion, 0.0f, 0.0f, 0.3f);
    CHECK(motion.present());
    CHECK(std::fabs(motion.lean()) < 0.01f);
    CHECK(std::fabs(motion.raise()) < 0.01f);
    CHECK(motion.shake() == 0.0f);

    // Lean and raise are followed, each on its own
    hand.moveTo(motion, 0.5f, 0.0f, 0.3f);
    CHECK(std::fabs(motion.lean() - 0.5f) < 0.03f);
    CHECK(std::fabs(motion.raise()) < 0.03f);
    hand.moveTo(motion, 0.5f, 0.4f, 0.3f);
    CHECK(std::fabs(motion.lean() - 0.5f) < 0.04f);
    CHECK(std::fabs(motion.raise() - 0.4f) < 0.03f);
    hand.moveTo(motion, -0.6f, -0.3f, 0.5f);
    CHECK(std::fabs(motion.lean() + 0.6f) < 0.04f);
    CHECK(std::fabs(motion.raise() + 0.3f) < 0.03f);
    // Held still, it stays where it is
    hand.moveTo(motion, -0.6f, -0.3f, 3.0f);
    CHECK(std::fabs(motion.lean() + 0.6f) < 0.01f);
    CHECK(std::fabs(motion.raise() + 0.3f) < 0.01f);
    hand.moveTo(motion, 0.0f, 0.0f, 0.3f);
    CHECK(std::fabs(motion.lean()) < 0.03f);
    CHECK(std::fabs(motion.raise()) < 0.03f);

    // The gyro makes it quick: a flick of the wrist is there at once
    CHECK(motion.agreementKnown());
    CHECK(motion.agreement() > 0.8f && motion.agreement() < 1.2f);
    CHECK_EQ(motion.gyroUse(), 1);
    hand.moveTo(motion, 0.5f, 0.0f, 0.1f);
    CHECK(std::fabs(motion.lean() - 0.5f) < 0.04f);
    hand.moveTo(motion, 0.0f, 0.0f, 0.1f);
    CHECK(std::fabs(motion.lean()) < 0.04f);

    // A shake is felt, does not throw the hand off, and dies away
    hand.moveTo(motion, 0.3f, 0.0f, 0.3f);
    hand.jolt = 2.5f;
    hand.moveTo(motion, 0.3f, 0.0f, 0.5f);
    CHECK(motion.shake() > 0.4f);
    CHECK(motion.shake() <= 1.0f);
    CHECK(std::fabs(motion.lean() - 0.3f) < 0.1f);
    hand.jolt = 0.0f;
    hand.moveTo(motion, 0.3f, 0.0f, 2.5f);
    CHECK(motion.shake() < 0.02f);
    CHECK(std::fabs(motion.lean() - 0.3f) < 0.02f);
    // A gentle wobble is no shake
    hand.jolt = 0.3f;
    hand.moveTo(motion, 0.3f, 0.0f, 0.5f);
    CHECK(motion.shake() < 0.02f);
    // Nor is the buzz of the motor next to the sensor, for as long as the app says it buzzes
    hand.jolt = 2.5f;
    motion.hush(0.3f);
    hand.moveTo(motion, 0.3f, 0.0f, 0.25f);
    CHECK(motion.shake() < 0.02f);
    hand.moveTo(motion, 0.3f, 0.0f, 0.4f);
    CHECK(motion.shake() > 0.4f);  // after that a shake is a shake again
    motion.hush(std::numeric_limits<float>::quiet_NaN());
    motion.hush(1e9f);  // never for long
    hand.moveTo(motion, 0.3f, 0.0f, 2.5f);
    hand.moveTo(motion, 0.3f, 0.0f, 0.4f);
    CHECK(motion.shake() > 0.4f);
    hand.jolt = 0.0f;
    hand.moveTo(motion, 0.3f, 0.0f, 2.5f);

    // A new rest position: angles count from where the hand is now
    motion.center();
    CHECK(motion.lean() == 0.0f && motion.raise() == 0.0f);
    hand.moveTo(motion, 0.5f, 0.0f, 0.3f);
    CHECK(std::fabs(motion.lean() - 0.2f) < 0.03f);
    CHECK(std::fabs(motion.raise()) < 0.03f);

    // Readings that are no numbers are skipped
    siu::MotionInput broken;
    broken.present = true;
    broken.count = 2;
    broken.samples[0].accel[2] = std::numeric_limits<float>::quiet_NaN();
    broken.samples[1].accel[2] = -1.0f;
    broken.samples[1].gyro[1] = std::numeric_limits<float>::infinity();
    for (int frame = 0; frame < 10; ++frame) motion.update(broken, dt);
    CHECK(std::isfinite(motion.lean()) && std::isfinite(motion.raise()) && std::isfinite(motion.shake()));
    CHECK(std::fabs(motion.lean() - 0.2f) < 0.03f);
    // More readings than fit are not read past the end
    siu::MotionInput crowded;
    crowded.present = true;
    crowded.count = 1000;
    for (siu::MotionSample& sample : crowded.samples) sample.accel[2] = -1.0f;
    motion.update(crowded, dt);
    CHECK(std::isfinite(motion.lean()));

    // The sensor goes away: after a moment the hand is gone, and when it
    // comes back it starts from a new rest position
    hand.moveTo(motion, 0.5f, 0.0f, 0.2f);
    for (int frame = 0; frame < 12; ++frame) motion.update(absent, dt);
    CHECK(motion.present());  // a short gap is nothing
    for (int frame = 0; frame < 30; ++frame) motion.update(absent, dt);
    CHECK(!motion.present());
    CHECK(motion.lean() == 0.0f);
    hand.moveTo(motion, 0.5f, 0.0f, 0.4f);
    CHECK(motion.present());
    CHECK(std::fabs(motion.lean()) < 0.02f);
    hand.moveTo(motion, 0.1f, 0.0f, 0.3f);
    CHECK(std::fabs(motion.lean() + 0.4f) < 0.04f);

    // A sensor that is there but has nothing new this frame changes nothing
    siu::MotionInput quiet;
    quiet.present = true;
    const float before = motion.lean();
    for (int frame = 0; frame < 30; ++frame) motion.update(quiet, dt);
    CHECK(motion.present());
    CHECK(motion.lean() == before);

    // Held upright like a torch, it works the same
    siu::Motion upright;
    TestHand torch;
    torch.raise = 1.2f;
    torch.moveTo(upright, 0.0f, 1.2f, 0.4f);
    CHECK(upright.present());
    CHECK(std::fabs(upright.raise()) < 0.01f);
    torch.moveTo(upright, 0.0f, 0.9f, 0.3f);
    CHECK(std::fabs(upright.raise() + 0.3f) < 0.03f);
    CHECK(std::fabs(upright.lean()) < 0.03f);
}

void testMotionWithOddGyro() {
    // A gyro that counts the other way round is found out and turned around
    siu::Motion reversed;
    TestHand hand;
    hand.gyro = -1.0f;
    hand.moveTo(reversed, 0.0f, 0.0f, 0.4f);
    CHECK(!reversed.agreementKnown());  // it has not moved yet
    CHECK_EQ(reversed.gyroUse(), 1);
    hand.wave(reversed);
    CHECK(reversed.agreementKnown());
    CHECK(reversed.agreement() < -0.8f && reversed.agreement() > -1.2f);
    CHECK_EQ(reversed.gyroUse(), -1);
    hand.moveTo(reversed, 0.5f, 0.0f, 0.1f);  // and then it is as quick as a good one
    CHECK(std::fabs(reversed.lean() - 0.5f) < 0.04f);
    hand.moveTo(reversed, 0.5f, 0.3f, 0.1f);
    CHECK(std::fabs(reversed.raise() - 0.3f) < 0.04f);

    // A gyro that says nothing: the pull of the earth alone still gets there, a little later
    siu::Motion silent;
    TestHand mute;
    mute.gyro = 0.0f;
    mute.moveTo(silent, 0.0f, 0.0f, 0.4f);
    mute.wave(silent);
    mute.moveTo(silent, 0.5f, 0.0f, 0.1f);
    CHECK(silent.lean() < 0.4f);  // not there yet
    mute.moveTo(silent, 0.5f, 0.0f, 2.0f);
    CHECK(std::fabs(silent.lean() - 0.5f) < 0.02f);

    // A gyro that tells a story of its own is left out
    siu::Motion confused;
    TestHand liar;
    liar.gyro = 0.0f;
    liar.spin = 0.3f;
    liar.moveTo(confused, 0.0f, 0.0f, 0.4f);
    liar.wave(confused);
    CHECK(confused.agreementKnown());
    CHECK(std::fabs(confused.agreement()) < 0.25f);
    CHECK_EQ(confused.gyroUse(), 0);
    liar.moveTo(confused, 0.5f, 0.2f, 0.3f);
    liar.moveTo(confused, 0.5f, 0.2f, 0.8f);
    CHECK(std::fabs(confused.lean() - 0.5f) < 0.03f);
    CHECK(std::fabs(confused.raise() - 0.2f) < 0.03f);
    // When it comes to its senses, it is used again
    liar.gyro = 1.0f;
    liar.spin = 0.0f;
    for (int round = 0; round < 6; ++round) liar.wave(confused);
    CHECK_EQ(confused.gyroUse(), 1);
}

// ---- Sway: how two hands play it ----------------------------------------------------

// Two hands on the buttons of sway: keeps track of what went down and up
// between two frames, the way app/input.h does.
struct TestHands {
    siu::SwayPlayer player;
    siu::SwayPlayer::Frame frame;

    void step(siu::Sway& sway, uint32_t buttons) {
        frame.pressed = buttons & ~frame.held;
        frame.released = frame.held & ~buttons;
        frame.held = buttons;
        frame.dt = 1.0 / 60.0;
        player.update(sway, frame);
    }
    // Lets a frame's worth of sound pass and returns the reeds that rang, in order.
    std::vector<int> stepAndListen(Engine& engine, uint32_t buttons) {
        step(engine.sway(), buttons);
        std::vector<int> reeds;
        for (const Plucked& plucked : pluckFrames(engine, siu::kSampleRate / 60)) reeds.push_back(plucked.string);
        return reeds;
    }
};

void testHandMotion() {
    // The player's setting: off, or with a direction turned around
    siu::Motion motion;
    TestHand steady;
    steady.moveTo(motion, 0.0f, 0.0f, 0.4f);
    steady.moveTo(motion, 0.3f, 0.2f, 0.4f);
    const siu::HandMotion asItIs = siu::handMotion(motion, siu::MotionMode::On);
    CHECK(asItIs.present);
    // The first few degrees do not count, so that a hand that holds still is still
    const float kPlay = 0.045f;
    CHECK(std::fabs(asItIs.lean - (0.3f - kPlay)) < 0.03f && std::fabs(asItIs.raise - (0.2f - kPlay)) < 0.03f);
    CHECK(!siu::handMotion(motion, siu::MotionMode::Off).present);
    CHECK(siu::handMotion(motion, siu::MotionMode::Off).lean == 0.0f);
    const siu::HandMotion flipLean = siu::handMotion(motion, siu::MotionMode::FlipLean);
    CHECK(flipLean.present && flipLean.lean == -asItIs.lean && flipLean.raise == asItIs.raise);
    const siu::HandMotion flipRaise = siu::handMotion(motion, siu::MotionMode::FlipRaise);
    CHECK(flipRaise.lean == asItIs.lean && flipRaise.raise == -asItIs.raise);
    const siu::HandMotion flipBoth = siu::handMotion(motion, siu::MotionMode::FlipBoth);
    CHECK(flipBoth.lean == -asItIs.lean && flipBoth.raise == -asItIs.raise);
    const siu::HandMotion wide = siu::handMotion(motion, siu::MotionMode::FlipLean, 1.5f);
    CHECK(std::fabs(wide.lean + 1.5f * asItIs.lean) < 1e-6f && std::fabs(wide.raise - 1.5f * asItIs.raise) < 1e-6f);
    CHECK(!siu::handMotion(siu::Motion(), siu::MotionMode::On).present);  // no sensor, no hand
    steady.moveTo(motion, 0.03f, -0.03f, 0.4f);
    const siu::HandMotion resting = siu::handMotion(motion, siu::MotionMode::On, 1.5f);
    CHECK(resting.present && resting.lean == 0.0f && resting.raise == 0.0f);
    steady.moveTo(motion, -0.3f, -0.2f, 0.4f);
    const siu::HandMotion other = siu::handMotion(motion, siu::MotionMode::On);
    CHECK(std::fabs(other.lean + (0.3f - kPlay)) < 0.03f && std::fabs(other.raise + (0.2f - kPlay)) < 0.03f);
}

void testSwayPlayerChords() {
    namespace Button = siu::Button;
    auto engine = std::make_unique<Engine>();
    siu::Sway& sway = engine->sway();
    TestHands hands;
    siu::SwayPlayer& player = hands.player;

    // The d-pad holds a chord for as long as it is down
    CHECK_EQ(player.pressedSlot(), -1);
    CHECK(!player.takeChordPressed());
    hands.step(sway, Button::Down);
    CHECK(sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 0);
    CHECK_EQ(player.pressedSlot(), 0);
    CHECK(player.takeChordPressed());
    CHECK(!player.takeChordPressed());  // told once
    hands.step(sway, Button::Down);
    CHECK(sway.chordHeld());
    CHECK(!player.takeChordPressed());
    hands.step(sway, 0);
    CHECK(!sway.chordHeld());
    CHECK_EQ(player.pressedSlot(), -1);
    const uint32_t kDirections[4] = {Button::Down, Button::Left, Button::Up, Button::Right};
    for (int i = 0; i < 4; ++i) {
        hands.step(sway, kDirections[i]);
        CHECK_EQ(sway.chordSlot(), i);
        hands.step(sway, 0);
    }

    // Rolling the thumb from one to the next: the last one pressed sounds,
    // and letting it go falls back on the one still down
    hands.step(sway, Button::Down);
    hands.step(sway, Button::Down | Button::Right);
    CHECK_EQ(sway.chordSlot(), 3);
    hands.step(sway, Button::Down);
    CHECK(sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 0);
    hands.step(sway, Button::Down | Button::Right);
    hands.step(sway, Button::Right);  // the other way round: the first one lets go
    CHECK_EQ(sway.chordSlot(), 3);
    hands.step(sway, 0);
    CHECK(!sway.chordHeld());
    // One and the same frame can let one go and press the next
    hands.step(sway, Button::Left);
    hands.step(sway, Button::Up);
    CHECK(sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 2);
    hands.step(sway, 0);

    // With L the same four directions play the four other chords
    CHECK(!player.secondLayer());
    hands.step(sway, Button::L);
    CHECK(player.secondLayer());
    CHECK(!sway.chordHeld());
    hands.step(sway, Button::L | Button::Left);
    CHECK_EQ(sway.chordSlot(), 5);
    hands.step(sway, Button::Left);  // L lets go first: the chord stays what it is
    CHECK(!player.secondLayer());
    CHECK_EQ(sway.chordSlot(), 5);
    hands.step(sway, Button::Left | Button::Down);
    CHECK_EQ(sway.chordSlot(), 0);
    hands.step(sway, Button::Left);
    CHECK_EQ(sway.chordSlot(), 5);
    hands.step(sway, 0);
    CHECK(!sway.chordHeld());

    // A finger on a chord card holds it too, next to the buttons
    player.pressChord(sway, 6, 10);
    CHECK_EQ(sway.chordSlot(), 6);
    CHECK_EQ(player.pressedSlot(), 6);
    hands.step(sway, Button::Up);
    CHECK_EQ(sway.chordSlot(), 2);
    player.releaseChord(sway, 10);
    CHECK_EQ(sway.chordSlot(), 2);
    hands.step(sway, 0);
    CHECK(!sway.chordHeld());
    player.releaseChord(sway, 10);    // letting go twice does nothing
    player.pressChord(sway, 99, 11);  // nor does a chord that is not there
    player.pressChord(sway, -1, 11);
    CHECK(!sway.chordHeld());
    // More fingers than anyone has: nothing breaks, the last one sounds
    for (int finger = 0; finger < 20; ++finger) player.pressChord(sway, finger % 8, 20 + finger);
    CHECK_EQ(sway.chordSlot(), 19 % 8);
    for (int finger = 0; finger < 20; ++finger) player.releaseChord(sway, 20 + finger);
    CHECK(!sway.chordHeld());
    player.takeChordPressed();

    // Hold: a press switches a chord on, and it stays until it is pressed
    // again or another one takes over
    CHECK(!player.hold());
    player.setHold(sway, true);
    CHECK(player.hold());
    hands.step(sway, Button::Up);
    hands.step(sway, 0);
    CHECK(sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 2);
    CHECK_EQ(player.pressedSlot(), -1);  // nothing is down, it holds by itself
    hands.step(sway, Button::Left);
    hands.step(sway, 0);
    CHECK_EQ(sway.chordSlot(), 1);
    hands.step(sway, Button::Left);
    CHECK(!sway.chordHeld());  // the same one again: off
    hands.step(sway, 0);
    hands.step(sway, Button::Right);
    hands.step(sway, 0);
    CHECK(sway.chordHeld());
    player.setHold(sway, false);  // hold goes off and nothing holds the chord down: it ends
    CHECK(!sway.chordHeld());
    // Hold goes on while a chord is down: it stays when the button comes up
    hands.step(sway, Button::Down);
    player.setHold(sway, true);
    hands.step(sway, 0);
    CHECK(sway.chordHeld());
    CHECK_EQ(sway.chordSlot(), 0);

    // Another screen takes the buttons: what hold keeps plays on, the rest lets go
    player.rest(sway);
    CHECK(sway.chordHeld());
    player.setHold(sway, false);
    CHECK(!sway.chordHeld());
    hands.step(sway, Button::Down | Button::ZR | Button::L | Button::R);
    CHECK(sway.chordHeld() && sway.damped() && player.secondLayer() && player.strumming());
    player.rest(sway);
    CHECK(!sway.chordHeld());
    CHECK(!sway.damped());
    CHECK(!player.secondLayer());
    CHECK(!player.strumming());
    CHECK_EQ(player.pressedSlot(), -1);

    // A shake ends there too, or it would wobble on with nobody to stop it. The colour the raised hand gave stays.
    hands.frame.right.present = true;
    hands.frame.right.raise = 0.5f * siu::SwayPlayer::kRaiseRange;
    hands.frame.right.shake = 0.8f;
    hands.step(sway, 0);
    CHECK(player.shimmer() > 0.7f && player.noteBloom() > 0.4f);
    player.rest(sway);
    CHECK(player.shimmer() == 0.0f);
    CHECK(player.noteBloom() > 0.4f);
}

void testSwayPlayerNotes() {
    namespace Button = siu::Button;
    const float kLean = siu::SwayPlayer::kLeanRange;
    const float kRaise = siu::SwayPlayer::kRaiseRange;
    const int kLast = siu::sway::kNumStrings - 1;
    auto engine = std::make_unique<Engine>();
    siu::Sway& sway = engine->sway();
    sway.setEcho(0);
    TestHands hands;
    siu::SwayPlayer& player = hands.player;
    using Reeds = std::vector<int>;

    // The four buttons pluck the four reeds under the hand: in the middle at first
    CHECK_EQ(player.handStart(), 3);
    CHECK(!player.takePlucked().any);
    CHECK(hands.stepAndListen(*engine, Button::B) == Reeds({3}));
    CHECK(hands.stepAndListen(*engine, Button::B) == Reeds());  // once for a press
    CHECK(hands.stepAndListen(*engine, Button::Y) == Reeds({4}));
    CHECK(hands.stepAndListen(*engine, Button::X) == Reeds({5}));
    CHECK(hands.stepAndListen(*engine, Button::A) == Reeds({6}));
    const siu::SwayPlayer::Plucked told = player.takePlucked();
    CHECK(told.any && told.velocity > 0.5f);
    CHECK(!player.takePlucked().any);  // told once
    hands.stepAndListen(*engine, 0);
    CHECK(hands.stepAndListen(*engine, Button::B | Button::X) == Reeds({3, 5}));  // two at once
    hands.stepAndListen(*engine, 0);

    // The right hand leans along the reeds, and the buttons go with it
    hands.frame.right.present = true;
    hands.frame.right.lean = -kLean;
    for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    CHECK(player.hand() < 0.01f);
    CHECK_EQ(player.handStart(), 0);
    CHECK(hands.stepAndListen(*engine, Button::B | Button::A) == Reeds({0, 3}));
    hands.stepAndListen(*engine, 0);
    hands.frame.right.lean = 3.0f * kLean;  // further than there are reeds
    for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    CHECK(std::fabs(player.hand() - static_cast<float>(kLast)) < 0.01f);
    CHECK_EQ(player.handStart(), kLast - 3);
    CHECK(hands.stepAndListen(*engine, Button::B | Button::A) == Reeds({kLast - 3, kLast}));
    hands.stepAndListen(*engine, 0);
    CHECK_EQ(sway.handStart(), kLast - 3);  // the arp is told where the hand is

    // The four reeds move on only when the hand is clearly past them
    const auto leanTo = [&](float reed) {
        hands.frame.right.lean = (reed / (0.5f * static_cast<float>(kLast)) - 1.0f) * kLean;
        for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    };
    leanTo(4.5f);
    CHECK_EQ(player.handStart(), 3);
    leanTo(5.0f);
    CHECK_EQ(player.handStart(), 3);
    leanTo(5.2f);
    CHECK_EQ(player.handStart(), 4);
    leanTo(5.0f);
    CHECK_EQ(player.handStart(), 4);
    leanTo(4.8f);
    CHECK_EQ(player.handStart(), 3);

    // The right stick does what the hand does, and the two add up
    hands.frame.right.present = false;
    hands.frame.right.lean = 0.0f;
    hands.frame.rightX = 1.0f;
    for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    CHECK(std::fabs(player.hand() - static_cast<float>(kLast)) < 0.01f);
    hands.frame.rightX = -1.0f;
    for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    CHECK(player.hand() < 0.01f);
    hands.frame.rightX = 0.1f;  // a stick is never quite in the middle
    for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    CHECK(std::fabs(player.hand() - 0.5f * static_cast<float>(kLast)) < 0.01f);
    hands.frame.rightX = std::numeric_limits<float>::quiet_NaN();
    hands.step(sway, 0);
    CHECK(std::isfinite(player.hand()));
    hands.frame.rightX = 1.0f;
    hands.frame.right.present = true;
    hands.frame.right.lean = -kLean;
    for (int frame = 0; frame < 30; ++frame) hands.step(sway, 0);
    CHECK(std::fabs(player.hand() - 0.5f * static_cast<float>(kLast)) < 0.01f);
    hands.frame.rightX = 0.0f;

    // R is a finger on the reeds: it plucks the one it lands on, and then every one the hand passes
    leanTo(0.0f);
    CHECK(!player.strumming());
    CHECK(hands.stepAndListen(*engine, Button::R) == Reeds({0}));
    CHECK(player.strumming());
    Reeds upwards;
    for (int frame = 1; frame <= 30; ++frame) {
        hands.frame.right.lean = (static_cast<float>(frame) / 15.0f - 1.0f) * kLean;
        for (int reed : hands.stepAndListen(*engine, Button::R)) upwards.push_back(reed);
    }
    for (int frame = 0; frame < 10; ++frame) {
        for (int reed : hands.stepAndListen(*engine, Button::R)) upwards.push_back(reed);
    }
    CHECK(upwards == Reeds({1, 2, 3, 4, 5, 6, 7, 8, 9}));  // each one once, in the order they were passed
    const float fast = sway.stringTriggerVelocity(5);
    // Back down, slowly: softer
    Reeds downwards;
    for (int frame = 1; frame <= 180; ++frame) {
        hands.frame.right.lean = (1.0f - static_cast<float>(frame) / 90.0f) * kLean;
        for (int reed : hands.stepAndListen(*engine, Button::R)) downwards.push_back(reed);
    }
    for (int frame = 0; frame < 10; ++frame) {
        for (int reed : hands.stepAndListen(*engine, Button::R)) downwards.push_back(reed);
    }
    CHECK(downwards == Reeds({8, 7, 6, 5, 4, 3, 2, 1, 0}));
    const float slow = sway.stringTriggerVelocity(5);
    CHECK(fast > slow + 0.15f);
    CHECK(slow >= 0.3f && fast <= 1.0f);
    CHECK(player.takePlucked().any);

    // A hand that trembles between two reeds does not pluck them over and over
    hands.stepAndListen(*engine, 0);
    leanTo(3.0f);
    CHECK(hands.stepAndListen(*engine, Button::R) == Reeds({3}));
    Reeds trembling;
    for (int frame = 0; frame < 60; ++frame) {
        hands.frame.right.lean = ((3.5f + (frame % 2 == 0 ? 0.08f : -0.08f)) / 4.5f - 1.0f) * kLean;
        for (int reed : hands.stepAndListen(*engine, Button::R)) trembling.push_back(reed);
    }
    CHECK(trembling.size() <= 1);
    // A whole sweep within one frame plucks every reed on the way, one after the other
    hands.stepAndListen(*engine, 0);
    leanTo(0.0f);
    hands.stepAndListen(*engine, Button::R);
    hands.frame.right.lean = kLean;
    Reeds sweep;
    for (int frame = 0; frame < 20; ++frame) {
        for (int reed : hands.stepAndListen(*engine, Button::R)) sweep.push_back(reed);
    }
    CHECK(sweep == Reeds({1, 2, 3, 4, 5, 6, 7, 8, 9}));
    // Without the finger the hand moves over the reeds in silence
    hands.stepAndListen(*engine, 0);
    CHECK(!player.strumming());
    Reeds silent;
    hands.frame.right.lean = -kLean;
    for (int frame = 0; frame < 30; ++frame) {
        for (int reed : hands.stepAndListen(*engine, 0)) silent.push_back(reed);
    }
    CHECK(silent.empty());

    // ZR lays the hand on the reeds
    CHECK(!sway.damped());
    hands.step(sway, Button::ZR);
    CHECK(sway.damped());
    hands.step(sway, 0);
    CHECK(!sway.damped());

    // A finger on a reed on the screen plays it as well
    player.takePlucked();
    player.pluck(sway, 7, 0.6f);
    player.pluck(sway, 2, 0.9f);
    player.pluck(sway, 4, 0.3f);
    const siu::SwayPlayer::Plucked loudest = player.takePlucked();
    CHECK(loudest.any);
    CHECK_EQ(loudest.string, 2);  // the loudest one is told
    CHECK(std::fabs(loudest.velocity - 0.9f) < 1e-6f);
    renderFrames(*engine, 512);

    // Raising the right hand opens the notes up and plucks harder. With one
    // sensor it opens the chord as well.
    hands.frame.right.lean = 0.0f;
    hands.frame.right.raise = kRaise;
    hands.step(sway, 0);
    CHECK(std::fabs(player.noteBloom() - 1.0f) < 1e-5f);
    CHECK(std::fabs(player.chordBloom() - 1.0f) < 1e-5f);
    hands.stepAndListen(*engine, Button::B);
    const float raised = sway.stringTriggerVelocity(player.handStart());
    hands.stepAndListen(*engine, 0);
    hands.frame.right.raise = -3.0f * kRaise;
    hands.step(sway, 0);
    CHECK(std::fabs(player.noteBloom() + 1.0f) < 1e-5f);
    hands.stepAndListen(*engine, Button::B);
    const float lowered = sway.stringTriggerVelocity(player.handStart());
    hands.stepAndListen(*engine, 0);
    CHECK(raised > lowered + 0.2f);
    CHECK(lowered >= 0.45f && raised <= 0.95f);

    // With a sensor in each hand, the left one has the chord: raised it
    // swells, leaned it climbs
    hands.frame.right.raise = kRaise;
    hands.frame.left.present = true;
    hands.frame.left.raise = -0.5f * kRaise;
    hands.frame.left.lean = 0.5f * kLean;
    hands.step(sway, 0);
    CHECK(std::fabs(player.noteBloom() - 1.0f) < 1e-5f);
    CHECK(std::fabs(player.chordBloom() + 0.5f) < 1e-5f);
    CHECK(std::fabs(player.lift() - 0.5f) < 1e-5f);
    // The left hand does not move over the reeds
    CHECK(std::fabs(player.hand() - 0.5f * static_cast<float>(kLast)) < 0.5f);
    // The sticks do the same: up is brighter
    hands.frame.left = siu::HandMotion();
    hands.frame.right = siu::HandMotion();
    hands.frame.rightY = -1.0f;
    hands.frame.leftY = 1.0f;
    hands.frame.leftX = -1.0f;
    hands.step(sway, 0);
    CHECK(std::fabs(player.noteBloom() - 1.0f) < 1e-5f);
    CHECK(std::fabs(player.chordBloom() + 1.0f) < 1e-5f);
    CHECK(std::fabs(player.lift() + 1.0f) < 1e-5f);
    hands.frame.rightY = hands.frame.leftY = hands.frame.leftX = 0.0f;
    hands.step(sway, 0);
    CHECK(player.noteBloom() == 0.0f && player.chordBloom() == 0.0f && player.lift() == 0.0f);

    // Either hand can shake
    CHECK(player.shimmer() == 0.0f);
    hands.frame.left.present = true;
    hands.frame.left.shake = 0.7f;
    hands.frame.right.present = true;
    hands.frame.right.shake = 0.2f;
    hands.step(sway, 0);
    CHECK(std::fabs(player.shimmer() - 0.7f) < 1e-6f);
    hands.frame.left.shake = 0.0f;
    hands.step(sway, 0);
    CHECK(std::fabs(player.shimmer() - 0.2f) < 1e-6f);

    // A frame that took no time, or a long one, is fine
    hands.frame.dt = 0.0;
    player.update(sway, hands.frame);
    hands.frame.dt = 5.0;
    player.update(sway, hands.frame);
    hands.frame.dt = -1.0;
    player.update(sway, hands.frame);
    CHECK(std::isfinite(player.hand()));
    CHECK(renderSeconds(*engine, 0.2f).finite);
}

// ---- The mixer ---------------------------------------------------------------------

// The output of one full velocity hit on pad 0, measured in the middle of a long tone.
float padOutput(Engine& engine) {
    std::vector<float> out(256 * 2);
    engine.triggerPad(0, 1.0f);
    engine.render(out.data(), 256);
    const float value = out[2 * 128];
    renderFrames(engine, 6000);  // let the tone end
    return value;
}

void testMixGain() {
    CHECK(siu::mixGain(0) == 0.0f);
    CHECK(siu::mixGain(siu::kUnityMixLevel) == 1.0f);
    CHECK(std::fabs(siu::mixGain(4) - 0.25f) < 1e-6f);
    CHECK(siu::mixGain(siu::kMaxMixLevel) > 1.4f);
    CHECK(siu::mixGain(-3) == 0.0f);
    CHECK(siu::mixGain(99) == siu::mixGain(siu::kMaxMixLevel));
    for (int level = 1; level <= siu::kMaxMixLevel; ++level) CHECK(siu::mixGain(level) > siu::mixGain(level - 1));
}

void testMixerLevels() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(4000, 0.25f);
    engine->setPadSample(0, &tone);
    for (int pad = 0; pad < siu::kNumPads; ++pad) CHECK_EQ(engine->padLevel(pad), siu::kUnityMixLevel);
    for (int bus = 0; bus < siu::kNumBuses; ++bus) {
        CHECK_EQ(engine->busLevel(static_cast<siu::Bus>(bus)), siu::kUnityMixLevel);
    }

    const float unity = padOutput(*engine);
    CHECK(unity > 0.05f);

    // A pad's own fader. A new hit starts at the new level right away.
    engine->setPadLevel(0, 4);
    CHECK(std::fabs(padOutput(*engine) - unity * 0.25f) < 1e-4f);
    engine->setPadLevel(0, 0);
    CHECK(padOutput(*engine) == 0.0f);
    engine->setPadLevel(0, siu::kUnityMixLevel);

    // Levels are clamped, odd pads and buses are ignored
    engine->setPadLevel(0, 42);
    CHECK_EQ(engine->padLevel(0), siu::kMaxMixLevel);
    engine->setPadLevel(0, -1);
    CHECK_EQ(engine->padLevel(0), 0);
    engine->setPadLevel(-1, 3);
    engine->setPadLevel(siu::kNumPads, 3);
    CHECK_EQ(engine->padLevel(siu::kNumPads), 0);
    engine->setBusLevel(static_cast<siu::Bus>(9), 3);
    CHECK_EQ(engine->busLevel(static_cast<siu::Bus>(9)), 0);
    engine->resetMix();
    CHECK_EQ(engine->padLevel(0), siu::kUnityMixLevel);

    // The bus faders glide, so let them settle before measuring.
    engine->setBusLevel(siu::Bus::Drums, 4);
    renderFrames(*engine, 4800);
    CHECK(std::fabs(padOutput(*engine) - unity * 0.25f) < 1e-4f);
    renderFrames(*engine, 64);
    CHECK(engine->busPeak(siu::Bus::Drums) == 0.0f);  // the tone is over
    engine->setBusLevel(siu::Bus::Drums, siu::kUnityMixLevel);
    engine->setBusLevel(siu::Bus::Main, 4);
    renderFrames(*engine, 4800);
    CHECK(std::fabs(padOutput(*engine) - unity * 0.25f) < 1e-4f);
    engine->setBusLevel(siu::Bus::Main, siu::kUnityMixLevel);
    renderFrames(*engine, 4800);

    // The drift bus turns the ambient machine down and leaves the drums alone.
    engine->drift().setOn(true);
    renderSeconds(*engine, 4.0f);
    const Levels drone = renderSeconds(*engine, 1.0f);
    CHECK(drone.rms > 0.005);
    CHECK(engine->busPeak(siu::Bus::Drift) > 0.0f);
    engine->setBusLevel(siu::Bus::Drift, 0);
    renderSeconds(*engine, 0.2f);
    const Levels quiet = renderSeconds(*engine, 1.0f);
    CHECK(quiet.peak < 1e-6f);
    CHECK(engine->busPeak(siu::Bus::Drift) < 1e-6f);
    CHECK(std::fabs(padOutput(*engine) - unity) < 1e-4f);
    engine->drift().setOn(false);
    engine->setBusLevel(siu::Bus::Drift, siu::kUnityMixLevel);

    // The click bus turns the metronome down
    auto clicker = std::make_unique<Engine>();
    clicker->setMetronome(true);
    clicker->play();
    std::vector<float> out(1000 * 2);
    clicker->render(out.data(), 1000);
    CHECK(clicker->busPeak(siu::Bus::Click) > 0.05f);
    clicker->stop();
    clicker->render(out.data(), 1000);
    clicker->setBusLevel(siu::Bus::Click, 0);
    renderFrames(*clicker, 4800);
    clicker->play();
    clicker->render(out.data(), 1000);
    float loudest = 0.0f;
    for (float v : out) loudest = std::max(loudest, std::fabs(v));
    CHECK(loudest == 0.0f);
}

// Moving a fader while a sound plays must not click: the level glides.
void testFaderGlides() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(48000, 0.4f);
    engine->setPadSample(0, &tone);
    engine->triggerPad(0, 1.0f);
    std::vector<float> out(2048 * 2);
    engine->render(out.data(), 2048);
    const float unity = out[2 * 2047];

    for (int pass = 0; pass < 2; ++pass) {
        engine->render(out.data(), 2048);
        const float before = out[2 * 2047];
        CHECK(std::fabs(before - unity) < 1e-5f);
        if (pass == 0) engine->setPadLevel(0, 0);
        if (pass == 1) engine->setBusLevel(siu::Bus::Drums, 0);
        engine->render(out.data(), 2048);
        float biggestJump = std::fabs(out[0] - before);
        for (int i = 1; i < 2048; ++i) biggestJump = std::max(biggestJump, std::fabs(out[2 * i] - out[2 * (i - 1)]));
        CHECK(biggestJump < before * 0.01f);
        CHECK(std::fabs(out[2 * 2047]) < before * 0.02f);  // and gets there in about 10 ms
        engine->setPadLevel(0, siu::kUnityMixLevel);
        engine->setBusLevel(siu::Bus::Drums, siu::kUnityMixLevel);
        renderFrames(*engine, 4800);
    }
}

void testMixInProject() {
    auto first = std::make_unique<Engine>();
    first->setPadLevel(0, 3);
    first->setPadLevel(63, 10);
    first->setBusLevel(siu::Bus::Drums, 7);
    first->setBusLevel(siu::Bus::Drift, 2);
    first->setBusLevel(siu::Bus::Click, 0);
    first->setBusLevel(siu::Bus::Main, 9);
    const std::string text = siu::serializeProject(*first);
    CHECK(text.find("mix pad 1 3\n") != std::string::npos);
    CHECK(text.find("mix pad 2 ") == std::string::npos);  // pads at 8 are left out

    auto second = std::make_unique<Engine>();
    second->setPadLevel(5, 1);  // must be reset by loading
    std::string error;
    CHECK(siu::parseProject(*second, text, &error));
    CHECK_EQ(second->padLevel(0), 3);
    CHECK_EQ(second->padLevel(5), siu::kUnityMixLevel);
    CHECK_EQ(second->padLevel(63), 10);
    CHECK_EQ(second->busLevel(siu::Bus::Drums), 7);
    CHECK_EQ(second->busLevel(siu::Bus::Drift), 2);
    CHECK_EQ(second->busLevel(siu::Bus::Click), 0);
    CHECK_EQ(second->busLevel(siu::Bus::Main), 9);

    // A project from before the mixer plays everything as it is, odd values are clamped or skipped
    CHECK(siu::parseProject(*second, "switch-it-up project 1\ntempo 100\n", &error));
    CHECK_EQ(second->padLevel(0), siu::kUnityMixLevel);
    CHECK_EQ(second->busLevel(siu::Bus::Drift), siu::kUnityMixLevel);
    CHECK(siu::parseProject(*second, "switch-it-up project 1\nmix pad 99 3\nmix pad 2 -4\nmix drums 77\nmix bogus 1\n",
                            &error));
    CHECK_EQ(second->padLevel(1), 0);
    CHECK_EQ(second->busLevel(siu::Bus::Drums), siu::kMaxMixLevel);
}

void testFiles() {
    const std::string root = tempDirectory();
    const std::string nested = root + "/a/b";
    CHECK(siu::makeDirectories(nested));
    CHECK(siu::makeDirectories(nested));  // already there is fine

    const std::string path = nested + "/project.txt";
    CHECK(siu::writeTextFile(path, "hello\n"));
    CHECK(siu::writeTextFile(path, "second version\n"));  // overwrite
    std::string text;
    CHECK(siu::readTextFile(path, text));
    CHECK(text == "second version\n");
    CHECK(siu::fileExists(path));
    CHECK(!siu::fileExists(nested + "/missing.txt"));
    CHECK(!siu::fileExists(path + ".tmp"));

    // A leftover temporary file next to a good file is ignored.
    CHECK(siu::writeTextFile(nested + "/other.txt", "newer version\n"));
    CHECK(std::rename((nested + "/other.txt").c_str(), (path + ".tmp").c_str()) == 0);
    siu::recoverTextFile(path);
    CHECK(siu::readTextFile(path, text));
    CHECK(text == "second version\n");

    // With the file itself gone, the save was cut off before its last step: finish it.
    CHECK(std::remove(path.c_str()) == 0);
    siu::recoverTextFile(path);
    CHECK(siu::readTextFile(path, text));
    CHECK(text == "newer version\n");
    CHECK(!siu::fileExists(path + ".tmp"));

    const float audio[4] = {0.0f, 0.5f, -0.5f, 0.0f};
    CHECK(siu::saveWav16(nested + "/Snare.WAV", audio, 4, 1, 48000));
    CHECK(siu::saveWav16(nested + "/kick.wav", audio, 4, 1, 48000));
    CHECK(siu::saveWav16(nested + "/._hidden.wav", audio, 4, 1, 48000));
    const std::vector<std::string> files = siu::listWavFiles(nested);
    CHECK_EQ(files.size(), 2);
    if (files.size() == 2) {
        CHECK(siu::fileStem(files[0]) == "kick");
        CHECK(siu::fileStem(files[1]) == "Snare");
        Sample sample;
        CHECK(siu::loadWav(files[1], sample));
        CHECK(sample.name == "Snare");
        CHECK_EQ(sample.frames(), 4);
    }
    CHECK(siu::listWavFiles(root + "/does-not-exist").empty());
    Sample missing;
    std::string error;
    CHECK(!siu::loadWav(root + "/nope.wav", missing, &error));

    auto engine = std::make_unique<Engine>();
    siu::loadDemoProject(*engine);
    CHECK(siu::saveProject(*engine, nested + "/beat.siu"));
    auto loaded = std::make_unique<Engine>();
    CHECK(siu::loadProject(*loaded, nested + "/beat.siu"));
    CHECK(loaded->step(0, 0, 0).on());
    CHECK(!siu::loadProject(*loaded, nested + "/missing.siu"));
}

// ---------------------------------------------------------------------------
// The sound library
// ---------------------------------------------------------------------------

void testLibraryIndex() {
    using siu::LibrarySound;
    const std::string text =
        "switch-it-up sounds 1\n"
        "# a comment, and a kind of line this version does not know:\n"
        "pack\tdrums\t12\n"
        "sound\tsounds/hats/Zap_01.wav\t100\t10\tnobody\tCC0-1.0\n"  // capital letter: skipped
        "sound\tsounds/loops/long-one.wav\t2835364\t14767\tUwe Zahn (Arovane)\tCC0-1.0\n"
        "sound\tsounds/kicks/808.wav\t53782\t560\tEKVelika\tCC0-1.0\ta field from the future\n"
        "sound\tsounds/zebras/stripe.wav\t4000\t40\tsomeone\tCC-BY-4.0\r\n"  // windows line ending
        "sound\tsounds/kicks/fat_kick-2.wav\t22336\t232\n"                   // no author, no license
        "sound\tsounds/kicks/808.wav\t1\t1\ttwice\tCC0-1.0\n"                // listed twice: first wins
        "sound\t../../etc/passwd\t100\t10\tevil\tCC0-1.0\n"
        "sound\tsounds/kicks/../../x.wav\t100\t10\tevil\tCC0-1.0\n"
        "sound\tsounds/kicks/deep/er.wav\t100\t10\tevil\tCC0-1.0\n"
        "sound\tsounds/kicks/big.wav\t999999999\t10\tgreedy\tCC0-1.0\n"  // over the size limit
        "sound\tsounds/kicks/odd.wav\t-5\t10\tx\tCC0-1.0\n"
        "sound\tsounds/kicks/odd2.wav\tmany\t10\tx\tCC0-1.0\n"
        "sound\tsounds/kicks/short.wav\t100\n"
        "sound\n"
        "\n";
    std::vector<LibrarySound> sounds;
    std::string error;
    CHECK(siu::parseLibraryIndex(text, sounds, &error));
    CHECK_EQ(sounds.size(), 4);
    if (sounds.size() == 4) {
        CHECK(sounds[0].path == "sounds/loops/long-one.wav");
        CHECK(sounds[0].category == "loops");
        CHECK(sounds[0].name == "long one");
        CHECK(sounds[0].author == "Uwe Zahn (Arovane)");
        CHECK_EQ(sounds[0].bytes, 2835364);
        CHECK_EQ(sounds[0].millis, 14767);
        CHECK(sounds[1].name == "808");
        CHECK(sounds[1].author == "EKVelika");
        CHECK(sounds[1].license == "CC0-1.0");
        CHECK_EQ(sounds[1].bytes, 53782);
        CHECK(sounds[2].category == "zebras");
        CHECK(sounds[2].license == "CC-BY-4.0");
        CHECK(sounds[3].name == "fat kick 2");
        CHECK(sounds[3].author.empty());
        CHECK(sounds[3].license.empty());
    }

    // Folders come in the order of a drum kit, unknown ones after.
    const std::vector<std::string> categories = siu::libraryCategories(sounds);
    CHECK_EQ(categories.size(), 3);
    if (categories.size() == 3) {
        CHECK(categories[0] == "kicks");
        CHECK(categories[1] == "loops");
        CHECK(categories[2] == "zebras");
    }
    CHECK(siu::tagForCategory("kicks") == siu::SoundTag::Kick);
    CHECK(siu::tagForCategory("hats") == siu::SoundTag::Hat);
    CHECK(siu::tagForCategory("zebras") == siu::SoundTag::User);

    // Anything that is not a list is refused, and leaves nothing behind.
    CHECK(!siu::parseLibraryIndex("<html>404</html>", sounds, &error));
    CHECK(sounds.empty());
    CHECK(!error.empty());
    CHECK(!siu::parseLibraryIndex("", sounds));
    CHECK(siu::parseLibraryIndex("switch-it-up sounds 1", sounds));  // an empty library is fine
    CHECK(sounds.empty());

    // Only plain names below sounds/ may ever become a file name on the card.
    CHECK(siu::isSafeLibraryPath("sounds/kicks/808.wav"));
    CHECK(siu::isSafeLibraryPath("sounds/hi_hats/closed-01.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/808.WAV"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/808.flac"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds//808.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/808.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/a/b.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/../x/y.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/..wav"));
    CHECK(!siu::isSafeLibraryPath("/sounds/kicks/808.wav"));
    CHECK(!siu::isSafeLibraryPath("sdmc:/sounds/kicks/808.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/8 08.wav"));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/808.wav\n"));
    CHECK(!siu::isSafeLibraryPath("sounds\\kicks\\808.wav"));
    CHECK(!siu::isSafeLibraryPath(""));
    CHECK(!siu::isSafeLibraryPath("sounds/kicks/" + std::string(200, 'a') + ".wav"));

    CHECK(siu::isSafeCardName("Fat Kick 01.wav"));
    CHECK(siu::isSafeCardName("snare.WAV"));
    CHECK(!siu::isSafeCardName("../project.siu"));
    CHECK(siu::isSafeCardName("night bus/kick.wav"));  // a song's own folder
    CHECK(!siu::isSafeCardName("Folder/kick.wav"));
    CHECK(!siu::isSafeCardName("a/b/kick.wav"));
    CHECK(!siu::isSafeCardName("../kick.wav"));
    CHECK(!siu::isSafeCardName("/kick.wav"));
    CHECK(!siu::isSafeCardName("folder\\kick.wav"));
    CHECK(!siu::isSafeCardName("sdmc:kick.wav"));
    CHECK(!siu::isSafeCardName(".hidden.wav"));
    CHECK(!siu::isSafeCardName("kick.txt"));
    CHECK(!siu::isSafeCardName(".wav"));
    CHECK(!siu::isSafeCardName(""));
}

void testPadSources() {
    using siu::PadSourceKind;
    siu::PadSources sources;
    sources[0].kind = PadSourceKind::Library;
    sources[0].path = "sounds/kicks/808.wav";
    sources[17].kind = PadSourceKind::Kit;
    sources[17].kit = 1;
    sources[17].sound = 12;
    sources[40].kind = PadSourceKind::Card;
    sources[40].path = "My Fat Kick 01.wav";

    const std::string text = siu::serializePadSources(sources);
    siu::PadSources loaded;
    loaded[3].kind = PadSourceKind::Kit;  // must not survive loading
    CHECK(siu::parsePadSources(text, loaded));
    for (int pad = 0; pad < siu::kNumPads; ++pad)
        CHECK(loaded[static_cast<size_t>(pad)] == sources[static_cast<size_t>(pad)]);
    CHECK(loaded[40].path == "My Fat Kick 01.wav");

    // Lines that make no sense are skipped, the rest still counts.
    const std::string odd =
        "switch-it-up pad sounds 1\r\n"
        "pad 2 library sounds/snares/dub.wav\r\n"
        "pad 3 library ../../secret.wav\n"
        "pad 4 card ../project.siu\n"
        "pad 5 kit 7 0\n"
        "pad 6 kit 0 99\n"
        "pad 0 kit 0 0\n"
        "pad 65 kit 0 0\n"
        "pad x kit 0 0\n"
        "pad 7 teleport 1\n"
        "pad 8 kit 1 3 and more\n"
        "pad\n"
        "volume 11\n";
    CHECK(siu::parsePadSources(odd, loaded));
    CHECK(loaded[1].kind == PadSourceKind::Library);
    CHECK(loaded[1].path == "sounds/snares/dub.wav");
    CHECK(loaded[7].kind == PadSourceKind::Kit);
    CHECK_EQ(loaded[7].kit, 1);
    CHECK_EQ(loaded[7].sound, 3);
    int chosen = 0;
    for (const siu::PadSource& source : loaded) chosen += source.kind != PadSourceKind::Default ? 1 : 0;
    CHECK_EQ(chosen, 2);

    CHECK(!siu::parsePadSources("switch-it-up project 1\n", loaded));
    CHECK(!siu::parsePadSources("", loaded));
    CHECK(loaded[1].kind == PadSourceKind::Default);  // a file that is refused leaves no choices behind
}

// Waits until the library worker has answered, at most ten seconds.
std::vector<siu::SoundLibrary::Result> waitForResults(siu::SoundLibrary& library, size_t count) {
    std::vector<siu::SoundLibrary::Result> results;
    for (int i = 0; i < 2000 && results.size() < count; ++i) {
        for (siu::SoundLibrary::Result& result : library.poll()) results.push_back(std::move(result));
        if (results.size() < count) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return results;
}

void testSoundLibraryOffline() {
    using siu::PadSource;
    using siu::PadSourceKind;
    const std::string root = tempDirectory() + "/library-test/";
    CHECK(siu::makeDirectories(root + "library/sounds/kicks"));
    CHECK(siu::makeDirectories(root + "samples"));

    std::vector<float> audio(480, 0.25f);
    CHECK(siu::saveWav16(root + "library/sounds/kicks/deep-one.wav", audio.data(), 480, 1, 48000));
    CHECK(siu::saveWav16(root + "library/sounds/kicks/changed.wav", audio.data(), 240, 1, 48000));
    CHECK(siu::saveWav16(root + "samples/My Snare_01.wav", audio.data(), 240, 2, 44100));
    const std::string notAudio(100, 'x');
    CHECK(siu::writeTextFile(root + "library/sounds/kicks/broken.wav", notAudio));
    // The list from the last time the console was online. 44 bytes of header and two per frame.
    CHECK(siu::writeTextFile(root + "library/index.txt",
                             "switch-it-up sounds 1\n"
                             "sound\tsounds/kicks/deep-one.wav\t1004\t10\tme\tCC0-1.0\n"
                             "sound\tsounds/kicks/changed.wav\t9999\t10\tme\tCC0-1.0\n"
                             "sound\tsounds/kicks/broken.wav\t100\t10\tme\tCC0-1.0\n"
                             "sound\tsounds/hats/far-away.wav\t5000\t50\tyou\tCC-BY-4.0\n"));

    siu::SoundLibrary library;
    CHECK(library.indexState() == siu::IndexState::None);
    library.start(root, false);
    CHECK(!library.networkEnabled());
    CHECK(library.indexState() == siu::IndexState::Cached);
    CHECK_EQ(library.sounds().size(), 4);
    library.refreshIndex();  // no network: the old list stays
    CHECK(library.indexState() == siu::IndexState::Cached);
    CHECK(library.find("sounds/hats/far-away.wav") != nullptr);
    CHECK(library.find("sounds/hats/nope.wav") == nullptr);
    CHECK(library.downloaded("sounds/kicks/deep-one.wav", 1004));
    CHECK(!library.downloaded("sounds/kicks/changed.wav", 9999));  // the list promises another size
    CHECK(!library.downloaded("sounds/hats/far-away.wav", 5000));

    const auto librarySound = [](const char* path) {
        PadSource source;
        source.kind = PadSourceKind::Library;
        source.path = path;
        return source;
    };
    PadSource card;
    card.kind = PadSourceKind::Card;
    card.path = "My Snare_01.wav";
    PadSource escape = card;
    escape.path = "../library/index.txt";

    const int onCard = library.request(3, librarySound("sounds/kicks/deep-one.wav"), true);
    const int older = library.request(4, librarySound("sounds/kicks/changed.wav"), true);
    const int missing = library.request(5, librarySound("sounds/hats/far-away.wav"), true);
    const int broken = library.request(6, librarySound("sounds/kicks/broken.wav"), false);
    const int unsafe = library.request(7, librarySound("sounds/../../outside.wav"), false);
    const int fromCard = library.request(8, card, false);
    const int escaping = library.request(9, escape, false);
    const int nothing = library.request(10, PadSource{}, false);

    const std::vector<siu::SoundLibrary::Result> results = waitForResults(library, 8);
    CHECK_EQ(results.size(), 8);
    CHECK(!library.busy());
    const auto find = [&results](int ticket) -> const siu::SoundLibrary::Result* {
        for (const siu::SoundLibrary::Result& result : results) {
            if (result.ticket == ticket) return &result;
        }
        return nullptr;
    };
    const siu::SoundLibrary::Result* result = find(onCard);
    CHECK(result && result->sample && result->pad == 3);
    if (result && result->sample) {
        CHECK(result->sample->name == "deep one");
        CHECK_EQ(result->sample->frames(), 480);
        CHECK(result->source == librarySound("sounds/kicks/deep-one.wav"));
    }
    // Offline, an older copy on the card is better than nothing.
    result = find(older);
    CHECK(result && result->sample);
    if (result && result->sample) CHECK_EQ(result->sample->frames(), 240);
    result = find(missing);
    CHECK(result && !result->sample && result->error == "not downloaded yet");
    result = find(broken);
    CHECK(result && !result->sample && !result->error.empty());
    result = find(unsafe);
    CHECK(result && !result->sample && result->error == "bad file name");
    result = find(fromCard);
    CHECK(result && result->sample);
    if (result && result->sample) {
        CHECK(result->sample->name == "my snare 01");
        CHECK_EQ(result->sample->channels, 2);
        CHECK_EQ(result->sample->rate, 44100);
    }
    result = find(escaping);
    CHECK(result && !result->sample && result->error == "bad file name");
    result = find(nothing);
    CHECK(result && !result->sample);

    // A list handed over directly, as the tour does.
    library.useIndex("switch-it-up sounds 1\nsound\tsounds/toms/lo.wav\t500\t5\tx\tCC0-1.0\n", siu::IndexState::Fresh);
    CHECK(library.indexState() == siu::IndexState::Fresh);
    CHECK_EQ(library.sounds().size(), 1);

    // A library that was never started answers instead of hanging.
    siu::SoundLibrary idle;
    idle.refreshIndex();
    const int ticket = idle.request(0, librarySound("sounds/kicks/deep-one.wav"), false);
    const std::vector<siu::SoundLibrary::Result> answers = waitForResults(idle, 1);
    CHECK_EQ(answers.size(), 1);
    if (answers.size() == 1) CHECK(answers[0].ticket == ticket && !answers[0].sample && !answers[0].error.empty());

    // sound-source.txt picks another library. Anything that is not a web address is ignored.
    CHECK(siu::writeTextFile(root + "sound-source.txt", "  https://example.org/my-sounds/raw/main  \n"));
    siu::SoundLibrary fork;
    fork.start(root, false);
    CHECK(fork.source() == "https://example.org/my-sounds/raw/main/");
    CHECK(siu::writeTextFile(root + "sound-source.txt", "file:///etc/passwd\n"));
    siu::SoundLibrary odd;
    odd.start(root, false);
    CHECK(odd.source() == siu::kDefaultSoundSource);
}

void testInputButtons() {
    siu::Input input;
    siu::RawInput raw;
    const double dt = 1.0 / 60.0;

    raw.buttons = siu::Button::A;
    input.update(raw, dt);
    CHECK(input.pressed(siu::Button::A));
    CHECK(input.held(siu::Button::A));
    CHECK(!input.held(siu::Button::A | siu::Button::ZL));  // a chord needs every button
    CHECK_EQ(input.idleTime() * 1000.0, 0);

    input.update(raw, dt);
    CHECK(!input.pressed(siu::Button::A));  // pressed only on the first frame
    CHECK(input.held(siu::Button::A));

    raw.buttons = 0;
    input.update(raw, dt);
    CHECK(input.released(siu::Button::A));
    CHECK(!input.held(siu::Button::A));
    input.update(raw, dt);
    CHECK(!input.released(siu::Button::A));
    CHECK(input.idleTime() > 0.0);

    // The d-pad steps at once, waits, then repeats.
    raw.buttons = siu::Button::Right;
    input.update(raw, dt);
    CHECK_EQ(input.stepX(), 1);
    int steps = 0;
    for (int frame = 0; frame < 12; ++frame) {
        input.update(raw, dt);
        steps += input.stepX();
    }
    CHECK_EQ(steps, 0);  // 0.2 seconds: still waiting
    for (int frame = 0; frame < 48; ++frame) {
        input.update(raw, dt);
        steps += input.stepX();
    }
    CHECK(steps >= 7 && steps <= 9);  // one second in total
    raw.buttons = 0;
    input.update(raw, dt);
    CHECK_EQ(input.stepX(), 0);

    // The left stick does the same as the d-pad, once it is pushed far enough.
    raw.leftY = 0.3f;
    input.update(raw, dt);
    CHECK_EQ(input.stepY(), 0);
    raw.leftY = 0.9f;
    input.update(raw, dt);
    CHECK_EQ(input.stepY(), 1);
    raw.leftY = 0.0f;
    input.update(raw, dt);

    // The right stick is passed on as it is, and counts as activity.
    for (int frame = 0; frame < 30; ++frame) input.update(raw, dt);
    CHECK(input.idleTime() > 0.4);
    raw.rightX = 0.75f;
    raw.rightY = -1.0f;
    input.update(raw, dt);
    CHECK_EQ(input.rightX() * 100.0f, 75);
    CHECK_EQ(input.rightY() * 100.0f, -100);
    CHECK_EQ(input.idleTime() * 1000.0, 0);

    // So is the left stick, next to the steps it makes, and all buttons can be had at once.
    raw.leftX = -0.5f;
    raw.leftY = 0.25f;
    raw.buttons = siu::Button::L | siu::Button::Down;
    input.update(raw, dt);
    CHECK_EQ(input.leftX() * 100.0f, -50);
    CHECK_EQ(input.leftY() * 100.0f, 25);
    CHECK_EQ(input.heldButtons(), siu::Button::L | siu::Button::Down);
    CHECK_EQ(input.pressedButtons(), siu::Button::L | siu::Button::Down);
    raw.buttons = siu::Button::Down;
    input.update(raw, dt);
    CHECK_EQ(input.releasedButtons(), siu::Button::L);
    CHECK_EQ(input.pressedButtons(), 0u);

    // The motion sensors are passed on as they are.
    CHECK(!input.motion(0).present && !input.motion(1).present);
    raw.motion[1].present = true;
    raw.motion[1].count = 2;
    raw.motion[1].samples[1].accel[2] = -1.0f;
    raw.motion[1].samples[1].gyro[0] = 0.5f;
    input.update(raw, dt);
    CHECK(!input.motion(0).present);
    CHECK(input.motion(1).present);
    CHECK_EQ(input.motion(1).count, 2);
    CHECK(input.motion(1).samples[1].accel[2] == -1.0f && input.motion(1).samples[1].gyro[0] == 0.5f);
    CHECK(input.motion(7).present);  // a sensor that is not there is the last one, not somebody else's memory
}

void testInputTouches() {
    siu::Input input;
    siu::RawInput raw;
    const double dt = 1.0 / 60.0;

    raw.touchCount = 1;
    raw.touches[0].id = 7;
    raw.touches[0].x = 100.0f;
    raw.touches[0].y = 200.0f;
    input.update(raw, dt);
    CHECK_EQ(input.touches().size(), 1);
    CHECK(input.touches()[0].began);
    CHECK(!input.touches()[0].ended);
    input.touches()[0].zone = 5;  // whoever claims a touch keeps notes on it

    // It moves, and a second finger lands.
    raw.touches[0].x = 130.0f;
    raw.touchCount = 2;
    raw.touches[1].id = 9;
    raw.touches[1].x = 640.0f;
    raw.touches[1].y = 360.0f;
    input.update(raw, dt);
    CHECK_EQ(input.touches().size(), 2);
    CHECK(!input.touches()[0].began);
    CHECK_EQ(input.touches()[0].x, 130);
    CHECK_EQ(input.touches()[0].startX, 100);
    CHECK_EQ(input.touches()[0].zone, 5);
    CHECK(input.touches()[0].age > 0.0);
    CHECK(input.touches()[1].began);

    // The first finger lifts: it is reported once more, where it was last seen.
    raw.touches[0] = raw.touches[1];
    raw.touchCount = 1;
    input.update(raw, dt);
    CHECK_EQ(input.touches().size(), 2);
    CHECK(input.touches()[0].ended);
    CHECK_EQ(input.touches()[0].x, 130);
    CHECK(!input.touches()[1].ended);

    input.update(raw, dt);
    CHECK_EQ(input.touches().size(), 1);
    CHECK_EQ(input.touches()[0].id, 9);
    CHECK_EQ(input.idleTime() * 1000.0, 0);  // a finger on the screen is activity

    raw.touchCount = 0;
    input.update(raw, dt);
    input.update(raw, dt);
    CHECK(input.touches().empty());
}

void testLog() {
    const std::string root = tempDirectory();
    CHECK(siu::makeDirectories(root));
    const std::string path = root + "/log.txt";
    siu::logToFile(path);
    siu::logLine("kits built in %d ms", 42);
    siu::logLine("ready");
    std::string text;
    CHECK(siu::readTextFile(path, text));
    CHECK(text.find("kits built in 42 ms\n") != std::string::npos);
    CHECK(text.find("ready\n") != std::string::npos);

    siu::logToFile(path);  // a new run starts a new file
    CHECK(siu::readTextFile(path, text));
    CHECK(text.empty());
    siu::logToFile("");  // back to stderr only for the tests that follow
}

// ---- Songs, MIDI and the song starter ------------------------------------------

void testJson() {
    siu::JsonValue value;
    std::string error;
    CHECK(siu::parseJson(R"( {"a": [1, 2.5, -3e2], "b": {"c": "x\"y\\né😀"}, "t": true, "n": null} )", value, &error));
    CHECK(value.isObject());
    CHECK_EQ(value["a"].size(), 3);
    CHECK_EQ(value["a"][2].asInt(), -300);
    CHECK(std::fabs(value["a"][1].asNumber() - 2.5) < 1e-9);
    CHECK(value["b"]["c"].asString() == "x\"y\\n\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(value["t"].asBool());
    CHECK(value["n"].isNull());
    CHECK(value["missing"]["deeper"].isNull());
    CHECK(value["a"][7].isNull());

    CHECK(!siu::parseJson("{\"a\": 1,}", value, &error));
    CHECK(!siu::parseJson("[1, 2", value, &error));
    CHECK(!siu::parseJson("\"never ends", value, &error));
    CHECK(!siu::parseJson("{} {}", value, &error));
    std::string deep(200, '[');
    CHECK(!siu::parseJson(deep, value, &error));

    const std::string written = siu::jsonString("say \"hi\"\n\ttab \\ \x01");
    CHECK(siu::parseJson(written, value, &error));
    CHECK(value.asString() == "say \"hi\"\n\ttab \\ \x01");
}

void testKeys() {
    siu::Keys keys;
    CHECK(!keys.songStarter());
    CHECK(!siu::parseKeys(keys, "claude-key sk-ant-123\n"));  // no header: not a keys file
    CHECK(siu::parseKeys(keys,
                         "switch-it-up keys 1\r\n# a comment\nclaude-key   sk-ant-123  \r\nunknown thing\n"
                         "splice-token has spaces in it\n"));
    CHECK(keys.claudeKey == "sk-ant-123");
    CHECK(keys.claudeModel == "claude-opus-5-5");
    CHECK(keys.spliceToken.empty());  // a value with spaces is a typo, not a token
    CHECK(keys.songStarter());
    CHECK(!keys.splice());
    CHECK(siu::parseKeys(keys, "switch-it-up keys 1\nsplice-token abc\nclaude-model claude-sonnet-5-5\n"));
    CHECK(keys.splice());
    CHECK(keys.claudeModel == "claude-sonnet-5-5");
}

void testSongNames() {
    CHECK(siu::tidySongName("  Late Night_Jazz!!  DnB ") == "late night jazz dnb");
    CHECK(siu::tidySongName("../../etc/passwd") == "etc passwd");
    CHECK(siu::tidySongName("???").empty());
    CHECK(siu::tidySongName(std::string(80, 'a')).size() == static_cast<size_t>(siu::kMaxSongNameLength));
    CHECK(siu::songPath("songs/", "My Song") == "songs/my song.txt");
}

void testSongRoundTrip() {
    auto first = std::make_unique<Engine>();
    siu::loadDemoProject(*first);
    first->setTempo(172.0f);
    renderFrames(*first, 16);
    siu::PadSources sources{};
    sources[0].kind = siu::PadSourceKind::Library;
    sources[0].path = "sounds/kicks/808.wav";
    sources[20].kind = siu::PadSourceKind::Kit;
    sources[20].kit = 1;
    sources[20].sound = 3;
    siu::SongInfo info;
    info.name = "Jazzy DnB";
    info.prompt = "a jazzy\ndrum and bass track";
    const std::string text = siu::serializeSong(*first, sources, info);
    CHECK(text.rfind("switch-it-up project 1\nsong name jazzy dnb\nsong prompt a jazzy drum and bass track\n", 0) == 0);

    // An older build reads a song as a project.
    auto older = std::make_unique<Engine>();
    CHECK(siu::parseProject(*older, text));
    CHECK(std::fabs(older->tempo() - 172.0f) < 0.01f);

    auto second = std::make_unique<Engine>();
    siu::PadSources loaded{};
    loaded[5].kind = siu::PadSourceKind::Card;  // must be reset by loading
    siu::SongInfo loadedInfo;
    CHECK(siu::parseSong(*second, text, loaded, loadedInfo));
    CHECK(loadedInfo.name == "jazzy dnb");
    CHECK(loadedInfo.prompt == "a jazzy drum and bass track");
    CHECK(loaded == sources);
    CHECK(std::fabs(second->tempo() - 172.0f) < 0.01f);
    CHECK(second->step(0, 0, 0).on());

    siu::PadSources none{};
    CHECK(!siu::parseSong(*second, "not a song", none, loadedInfo));

    const std::string dir = "test-songs-folder/";
    siu::makeDirectories("test-songs-folder");
    CHECK(siu::writeTextFile(siu::songPath(dir, "b song"), text));
    CHECK(siu::writeTextFile(siu::songPath(dir, "a song"), text));
    CHECK(siu::writeTextFile(dir + "Not Ours.txt", "x"));
    const std::vector<std::string> songs = siu::listSongs(dir);
    CHECK_EQ(songs.size(), 2);
    CHECK(songs.size() == 2 && songs[0] == "a song" && songs[1] == "b song");
    std::remove((dir + "a song.txt").c_str());
    std::remove((dir + "b song.txt").c_str());
    std::remove((dir + "Not Ours.txt").c_str());
    std::remove("test-songs-folder");
}

// Reads a variable-length number of a MIDI file.
uint32_t midiVariable(const std::string& data, size_t& pos) {
    uint32_t value = 0;
    while (pos < data.size()) {
        const uint8_t byte = static_cast<uint8_t>(data[pos++]);
        value = (value << 7) | (byte & 0x7F);
        if (!(byte & 0x80)) break;
    }
    return value;
}

void testMidiExport() {
    auto engine = std::make_unique<Engine>();
    engine->setTempo(120.0f);
    engine->setSwing(0.5f);
    engine->setStep(0, 0, 0, hit(100));     // kick on the one
    engine->setStep(2, 0, 4, hit(90));      // pattern 3: the second bar, pattern 2 is empty
    engine->setStep(0, 12, 2, hit(80, 7));  // bass, a fifth up
    siu::MidiPads pads;
    for (int pad = 0; pad < siu::kNumPads; ++pad)
        pads[static_cast<size_t>(pad)] = siu::midiPadFor("", siu::SoundTag::User);
    pads[0] = siu::midiPadFor("kick", siu::SoundTag::Kick);
    pads[12] = siu::midiPadFor("bass", siu::SoundTag::Tone);
    CHECK_EQ(pads[0].channel, 9);
    CHECK_EQ(pads[0].note, 36);
    CHECK_EQ(pads[12].note, 36);
    CHECK_EQ(siu::midiPadFor("my snare", siu::SoundTag::Snare).note, 38);

    const std::string file = siu::buildMidi(*engine, pads, "test");
    CHECK(file.compare(0, 4, "MThd") == 0);
    CHECK_EQ(static_cast<uint8_t>(file[9]), 1);    // type 1
    CHECK_EQ(static_cast<uint8_t>(file[11]), 3);   // conductor, kick, bass
    CHECK_EQ(static_cast<uint8_t>(file[13]), 96);  // ticks per quarter

    // Walk the tracks and collect the note ons: tick, channel, note.
    std::vector<std::array<int, 3>> ons;
    bool tempoFound = false;
    size_t pos = 14;
    int tracks = 0;
    while (pos + 8 <= file.size() && file.compare(pos, 4, "MTrk") == 0) {
        ++tracks;
        const size_t length = (static_cast<uint8_t>(file[pos + 4]) << 24) |
                              (static_cast<uint8_t>(file[pos + 5]) << 16) | (static_cast<uint8_t>(file[pos + 6]) << 8) |
                              static_cast<uint8_t>(file[pos + 7]);
        size_t at = pos + 8;
        const size_t end = at + length;
        uint32_t tick = 0;
        while (at < end) {
            tick += midiVariable(file, at);
            const uint8_t status = static_cast<uint8_t>(file[at++]);
            if (status == 0xFF) {
                const uint8_t type = static_cast<uint8_t>(file[at++]);
                const uint32_t size = midiVariable(file, at);
                if (type == 0x51) {
                    const uint32_t micros = (static_cast<uint8_t>(file[at]) << 16) |
                                            (static_cast<uint8_t>(file[at + 1]) << 8) |
                                            static_cast<uint8_t>(file[at + 2]);
                    tempoFound = micros == 500000;
                }
                at += size;
            } else {
                const int note = static_cast<uint8_t>(file[at++]);
                ++at;  // velocity
                if ((status & 0xF0) == 0x90) ons.push_back({static_cast<int>(tick), status & 0x0F, note});
            }
        }
        CHECK_EQ(at, end);
        pos = end;
    }
    CHECK_EQ(pos, file.size());
    CHECK_EQ(tracks, 3);
    CHECK(tempoFound);
    CHECK_EQ(ons.size(), 3);
    if (ons.size() == 3) {
        CHECK(ons[0] == (std::array<int, 3>{0, 9, 36}));
        CHECK(ons[1] == (std::array<int, 3>{384 + 96, 9, 36}));  // second bar, beat 2
        CHECK(ons[2] == (std::array<int, 3>{48, 0, 43}));        // bass track: g, on step 3
    }
}

std::string starterAnswer(const std::string& plan, const char* stop = "end_turn") {
    return std::string(R"({"id":"msg_1","type":"message","role":"assistant","content":[)") +
           R"({"type":"mcp_tool_use","id":"x","name":"search","server_name":"splice","input":{}},)" +
           R"({"type":"text","text":)" + siu::jsonString(plan) + R"(}],"stop_reason":")" + stop + R"("})";
}

void testSongStarterRequest() {
    siu::StarterRequest request;
    request.prompt = "a \"jazzy\" drum and bass track";
    request.model = "claude-opus-5-5";
    siu::LibrarySound kick;
    kick.path = "sounds/kicks/808.wav";
    kick.category = "kicks";
    siu::LibrarySound loop;
    loop.path = "sounds/loops/amen.wav";
    loop.category = "loops";
    request.library = {kick, loop};

    siu::JsonValue body;
    std::string error;
    CHECK(siu::parseJson(siu::starterRequestBody(request), body, &error));
    CHECK(body["model"].asString() == "claude-opus-5-5");
    CHECK(body["fallbacks"].asString() == "default");
    CHECK(body["output_config"]["format"]["type"].asString() == "json_schema");
    CHECK(body["output_config"]["format"]["schema"]["properties"]["parts"].isObject());
    const std::string& user = body["messages"][0]["content"].asString();
    CHECK(user.find("a \"jazzy\" drum and bass track") != std::string::npos);
    CHECK(user.find("sounds/kicks/808.wav") != std::string::npos);
    CHECK(user.find("amen") == std::string::npos);  // only drum sounds are offered
    CHECK(!body.has("mcp_servers"));
    CHECK(!body.has("tools"));

    request.spliceToken = "token";
    request.model = "claude-haiku-5-5";
    CHECK(siu::parseJson(siu::starterRequestBody(request), body, &error));
    CHECK(body["mcp_servers"][0]["url"].asString() == siu::kSpliceMcpUrl);
    CHECK(body["mcp_servers"][0]["authorization_token"].asString() == "token");
    CHECK(body["tools"][0]["mcp_server_name"].asString() == "splice");
    CHECK(!body.has("fallbacks"));  // only for models that take it

    const std::vector<std::string> headers = siu::starterHeaders("sk-ant-1", true);
    CHECK(std::find(headers.begin(), headers.end(), "x-api-key: sk-ant-1") != headers.end());
    CHECK(std::find(headers.begin(), headers.end(),
                    "anthropic-beta: server-side-fallback-2026-07-01,mcp-client-2025-11-20") != headers.end());
}

void testSongStarterAnswer() {
    const std::string plan = R"({"name":"night bus","summary":"a rolling beat.","tempo":172,"swing":54,"key":"f",
        "scale":"dorian","drone":true,
        "parts":[{"part":"kick","pattern":1,"hits":[{"step":1,"velocity":120,"note":0},{"step":11,"velocity":110,"note":0}]},
                 {"part":"bass","pattern":1,"hits":[{"step":1,"velocity":100,"note":29},{"step":99,"velocity":100,"note":29}]},
                 {"part":"chord high","pattern":2,"hits":[{"step":5,"velocity":300,"note":91}]},
                 {"part":"cowbell","pattern":1,"hits":[{"step":2,"velocity":100,"note":0}]}],
        "sounds":[{"part":"kick","library_path":"sounds/kicks/808.wav"},{"part":"snare","library_path":"../evil.wav"},
                  {"part":"bass","library_path":"sounds/bass/x.wav"}],
        "splice":[{"part":"bass","name":"reese bass","url":"https://splice.com/x"}]})";
    siu::StarterPlan result;
    std::string error;
    CHECK(siu::parseStarterResponse(starterAnswer(plan), 200, result, error));
    CHECK(result.name == "night bus");
    CHECK(std::fabs(result.tempo - 172.0f) < 0.01f);
    CHECK(std::fabs(result.swing - 0.54f) < 0.001f);
    CHECK_EQ(result.key, 5);
    CHECK_EQ(result.scale, 2);
    CHECK(result.drone);
    CHECK_EQ(result.hits.size(), 4);  // the step out of range and the unknown part are left out
    if (result.hits.size() == 4) {
        CHECK_EQ(result.hits[2].pad, 12);
        CHECK_EQ(result.hits[2].value.pitch, -7);  // f1 on a bass tuned to c2
        CHECK_EQ(result.hits[3].pad, 30);
        CHECK_EQ(result.hits[3].pattern, 1);
        CHECK_EQ(result.hits[3].value.velocity, 127);
        CHECK_EQ(result.hits[3].value.pitch, 24);  // g6 brought down an octave to fit
    }
    CHECK_EQ(result.sounds.size(), 1);  // unsafe paths and tonal parts are left out
    CHECK_EQ(result.splice.size(), 1);

    auto engine = std::make_unique<Engine>();
    engine->setStep(5, 3, 3, hit());
    siu::applyStarterPlan(*engine, result);
    renderFrames(*engine, 16);
    CHECK(!engine->step(5, 3, 3).on());
    CHECK(engine->step(0, 0, 10).on());
    CHECK(engine->step(1, 30, 4).on());
    CHECK(std::fabs(engine->tempo() - 172.0f) < 0.01f);
    CHECK_EQ(engine->drift().key(), 5);
    CHECK(engine->drift().on());

    CHECK(!siu::parseStarterResponse(starterAnswer(plan, "refusal"), 200, result, error));
    CHECK(error.find("would not") != std::string::npos);
    CHECK(!siu::parseStarterResponse(starterAnswer(plan, "max_tokens"), 200, result, error));
    CHECK(!siu::parseStarterResponse(R"({"type":"error","error":{"type":"x","message":"model not found"}})", 404,
                                     result, error));
    CHECK(error == "claude: model not found");
    CHECK(!siu::parseStarterResponse("{}", 401, result, error));
    CHECK(error.find("key") != std::string::npos);
    CHECK(!siu::parseStarterResponse(starterAnswer("not json"), 200, result, error));
    CHECK(!siu::parseStarterResponse(starterAnswer(R"({"parts":[]})"), 200, result, error));
}

void testPartSamples() {
    CHECK(siu::partForSampleFile("kick.wav") == "kick");
    CHECK(siu::partForSampleFile("Open_Hat.WAV") == "open hat");
    CHECK(siu::partForSampleFile("openhat.wav") == "open hat");
    CHECK(siu::partForSampleFile("Chords.wav") == "chord");
    CHECK(siu::partForSampleFile("snares.wav") == "snare");
    CHECK(siu::partForSampleFile("chord low.wav").empty());  // the voices come from chord.wav together
    CHECK(siu::partForSampleFile("kick.mp3").empty());
    CHECK(siu::partForSampleFile("my kick.wav").empty());

    const std::vector<siu::PartSample> matches = siu::matchPartSamples({"bass.wav", "chord.wav", "fx.wav", "Kick.wav"});
    CHECK_EQ(matches.size(), 5);
    if (matches.size() == 5) {
        CHECK_EQ(matches[0].pad, 12);
        CHECK_EQ(matches[0].transpose, 0);
        CHECK_EQ(matches[1].pad, 28);
        CHECK_EQ(matches[2].pad, 29);
        CHECK_EQ(matches[2].transpose, 3);  // the eb pad, on a sample rooted on c
        CHECK_EQ(matches[3].transpose, 7);
        CHECK(matches[4].file == "Kick.wav");
    }

    auto engine = std::make_unique<Engine>();
    for (int pattern = 0; pattern < siu::kNumPatterns; ++pattern) engine->clearPattern(pattern);
    engine->setStep(0, 0, 0, hit());
    engine->setStep(1, 29, 3, hit());
    engine->setStep(1, 30, 3, hit());
    engine->setStep(0, 12, 2, hit());
    const std::vector<std::string> parts = siu::partsInUse(*engine);
    CHECK((parts == std::vector<std::string>{"kick", "bass", "chord"}));

    engine->setTempo(172.0f);
    engine->drift().setKey(5);
    engine->drift().setScale(2);
    const std::string brief = siu::sampleBrief(*engine, "night bus", "a jazzy drum and bass track",
                                               "/switch/switch-it-up/samples/night bus/");
    CHECK(brief.find("/switch/switch-it-up/samples/night bus/") != std::string::npos);
    CHECK(brief.find(siu::samplePrompt(*engine, "night bus", "a jazzy drum and bass track")) != std::string::npos);
    CHECK(brief.rfind("# Sample brief: night bus\n", 0) == 0);
    CHECK(brief.find("172 BPM in F dorian") != std::string::npos);
    CHECK(brief.find("a jazzy drum and bass track") != std::string::npos);
    CHECK(brief.find("kick.wav, bass.wav, chord.wav") != std::string::npos);
    CHECK(brief.find("rooted on C") != std::string::npos);
}

// ---------------------------------------------------------------------------
// Pads that do not wait for the picture (app/quick_pads.h)
// ---------------------------------------------------------------------------

void testPadGrid() {
    namespace grid = siu::padgrid;
    // Sixteen pads, the first one bottom left, and every finger on one of them finds it.
    for (int i = 0; i < siu::kPadsPerBank; ++i) {
        const siu::Rect pad = grid::rect(i);
        CHECK_EQ(grid::at(pad.centerX(), pad.centerY()), i);
        CHECK_EQ(grid::at(pad.x + 1.0f, pad.y + 1.0f), i);
        CHECK_EQ(grid::at(pad.right() - 1.0f, pad.bottom() - 1.0f), i);
    }
    CHECK(grid::rect(0).x < grid::rect(1).x);
    CHECK(grid::rect(0).y > grid::rect(4).y);
    // The gaps belong to the nearest pad, and what is around the grid to none.
    const siu::Rect first = grid::rect(0), second = grid::rect(1), above = grid::rect(4);
    CHECK_EQ(grid::at(first.right() + 2.0f, first.centerY()), 0);
    CHECK_EQ(grid::at(second.x - 2.0f, first.centerY()), 1);
    CHECK_EQ(grid::at(first.centerX(), first.y - 2.0f), 0);
    CHECK_EQ(grid::at(first.centerX(), above.bottom() + 2.0f), 4);
    CHECK_EQ(grid::at(first.x - grid::kGap, first.centerY()), -1);
    CHECK_EQ(grid::at(first.centerX(), first.bottom() + grid::kGap), -1);
    CHECK_EQ(grid::at(-5.0f, -5.0f), -1);
    // No finger on a pad is on the bar above the pads as well: whoever answers a finger on a pad
    // without asking the bar relies on that. (The bar takes nothing below kContentTop.)
    CHECK(grid::kTop - grid::kGap * 0.5f > siu::theme::kContentTop);
    for (float x = 0.0f; x < siu::theme::kScreenWidth; x += 7.0f) {
        CHECK_EQ(grid::at(x, siu::theme::kContentTop), -1);
    }
    // Loud in the middle, soft at the edge.
    const siu::Rect pad = grid::rect(6);
    CHECK_EQ(grid::velocityAt(6, pad.centerX(), pad.centerY()) * 100.0f, 100);
    CHECK_EQ(std::lround(grid::velocityAt(6, pad.x, pad.centerY()) * 100.0f), 45);
    CHECK(grid::velocityAt(6, pad.centerX() + pad.w * 0.25f, pad.centerY()) > 0.8f);
    CHECK_EQ(std::lround(grid::velocityAt(6, pad.x - 400.0f, pad.y - 400.0f) * 100.0f), 45);
    // Eight buttons, each its own.
    uint32_t all = 0;
    for (uint32_t button : grid::kButtons) {
        CHECK((all & button) == 0);
        all |= button;
    }
    CHECK((all & (siu::Button::ZL | siu::Button::ZR)) == 0);
}

void testEnginePlaysAtOnce() {
    // A hit that the audio thread finds itself sounds like one that came through the queue.
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(10);
    engine->setPadSample(0, &tone);
    engine->setPadSample(1, &tone);
    engine->playPad(0, 1.0f, false);
    CHECK_EQ(engine->padTriggerCount(0), 1);  // at once, not at the next render()
    float out[2 * 256];
    engine->render(out, 256);
    CHECK(out[2 * kLate] != 0.0f);
    CHECK(out[2 * (kLate - 1)] == 0.0f);
    engine->playPad(-1, 1.0f, false);
    engine->playPad(siu::kNumPads, 1.0f, false);
    engine->playPad(1, 7.0f, false);  // as loud as it gets, no louder
    CHECK_EQ(engine->padTriggerVelocity(1) * 100.0f, 100);
    CHECK_EQ(engine->padTriggerCount(1), 1);

    // Whether it goes into the pattern is the caller's word, not the engine's switch.
    engine->setTempo(120.0f);
    engine->play();
    renderFrames(*engine, 14400);  // 2.4 steps in
    engine->playPad(0, 0.8f, true);
    CHECK(engine->step(0, 0, 2).on());
    CHECK_EQ(engine->step(0, 0, 2).velocity, 102);
    engine->setRecording(true);
    engine->playPad(1, 0.8f, false);
    CHECK(!engine->trackHasSteps(0, 1));
    engine->setRecording(false);

    // A hit just before a step is that step's hit: it is written there and not played twice.
    renderFrames(*engine, 21600 - 14400);  // 3.6 steps in
    const uint32_t before = engine->padTriggerCount(1);
    engine->playPad(1, 1.0f, true);
    CHECK(engine->step(0, 1, 4).on());
    renderFrames(*engine, 6000);
    CHECK_EQ(engine->padTriggerCount(1), before + 1);

    // What the UI asked for before the hit comes first: a beat that was just started runs, and takes the hit.
    engine->stop();
    renderFrames(*engine, 64);
    engine->clearPattern(0);
    engine->play();
    engine->playPad(0, 0.5f, true);
    CHECK(engine->playing());
    CHECK(engine->step(0, 0, 0).on());
    engine->stop();
    engine->playPad(1, 0.5f, true);  // and one that was just stopped does not
    CHECK(!engine->playing());
    CHECK(!engine->trackHasSteps(0, 1));
}

void testInputAnsweredPresses() {
    // A press that was answered before the frame saw it is held, and nobody's to answer again.
    siu::Input input;
    siu::RawInput raw;
    const double dt = 1.0 / 60.0;
    raw.buttons = siu::Button::A | siu::Button::Down;
    raw.answeredButtons = siu::Button::A;
    input.update(raw, dt);
    CHECK(!input.pressed(siu::Button::A));
    CHECK(input.held(siu::Button::A));
    CHECK(input.pressed(siu::Button::Down));
    CHECK_EQ(input.pressedButtons(), siu::Button::Down);
    input.update(raw, dt);
    CHECK_EQ(input.pressedButtons(), 0u);
    raw.buttons = 0;
    raw.answeredButtons = 0;
    input.update(raw, dt);
    CHECK_EQ(input.releasedButtons(), siu::Button::A | siu::Button::Down);
    // A mark on a button that is not new changes nothing, and one that is gone leaves no press behind.
    raw.buttons = siu::Button::B;
    input.update(raw, dt);
    CHECK(input.pressed(siu::Button::B));
    raw.answeredButtons = siu::Button::B;
    input.update(raw, dt);
    CHECK(!input.pressed(siu::Button::B));
    raw.answeredButtons = 0;
    input.update(raw, dt);
    CHECK(!input.pressed(siu::Button::B));
    CHECK(input.held(siu::Button::B));

    // A finger takes along what it was answered with when it landed, and keeps it.
    raw = siu::RawInput();
    raw.touchCount = 2;
    raw.touches[0].id = 3;
    raw.touches[0].quickPad = 21;
    raw.touches[1].id = 4;
    input.update(raw, dt);
    CHECK_EQ(input.touches().size(), 2);
    CHECK_EQ(input.touches()[0].quickPad, 21);
    CHECK_EQ(input.touches()[1].quickPad, -1);
    raw.touches[0].quickPad = -1;
    raw.touches[1].quickPad = 5;  // too late: this finger was seen before
    input.update(raw, dt);
    CHECK_EQ(input.touches()[0].quickPad, 21);
    CHECK_EQ(input.touches()[1].quickPad, -1);
    CHECK_EQ(siu::Touch().quickPad, -1);
    CHECK_EQ(siu::RawInput().answeredButtons, 0u);
}

// The two threads of app/quick_pads.h in one, so that a test can say who does what when.
struct QuickRig {
    siu::QuickPads pads;
    siu::QuickSample device;                // what the buttons and the screen show right now
    uint64_t time = 5000000000ull;          // nanoseconds
    bool recording = false;                 // what the UI has told the engine
    bool showing = false;                   // what the UI says a hit means: do the pads show,
    int bank = 0;                           // which bank,
    bool latch = false;                     // and is record latched on
    std::vector<siu::QuickPads::Hit> hits;  // everything the feeding thread started

    // One of those hits, or one on no pad at all where there is none with that number.
    siu::QuickPads::Hit hit(size_t index) const {
        siu::QuickPads::Hit none;
        none.pad = -1;
        return index < hits.size() ? hits[index] : none;
    }

    void wait(double milliseconds) { time += static_cast<uint64_t>(milliseconds * 1000000.0); }

    // One turn of the feeding thread. False when the reading was not its own.
    bool turn() {
        if (!pads.beginTurn()) return false;
        siu::QuickPads::Hit found[siu::QuickPads::kMaxHits];
        const int count = pads.turn(device, time, recording, found);
        hits.insert(hits.end(), found, found + count);
        return true;
    }

    // A frame of the UI thread up to where it has its input: what the frame goes by.
    siu::RawInput read(bool wanted = true) {
        pads.beforeRead(time, wanted);
        siu::RawInput raw;
        raw.buttons = device.buttons;
        raw.touchCount = std::max(0, std::min(device.touchCount, siu::kMaxTouches));  // as the platforms read it
        for (int i = 0; i < raw.touchCount; ++i) raw.touches[i] = device.touches[i];
        pads.afterRead(raw);
        return raw;
    }
    // The rest of it: the UI has done what that input asked for, and says what a hit means now.
    void done() { pads.caughtUp(showing, bank, latch); }
    // A whole frame.
    siu::RawInput frame(bool wanted = true) {
        const siu::RawInput raw = read(wanted);
        done();
        return raw;
    }
    // The UI makes up its mind about what a hit means, with nothing pressed to make it do so.
    void map(bool nowShowing, int nowBank, bool nowLatch) {
        showing = nowShowing;
        bank = nowBank;
        latch = nowLatch;
        done();
    }

    // Frames and turns until the feeding thread reads.
    void handOver() {
        frame();
        turn();
        frame();
    }
    // Frames without a turn until the UI has taken the reading back.
    void standStill() {
        wait(25);
        frame();
        wait(25);
        frame();
    }
    // True when the reading is offered again this long after it was taken back, and not 20 ms before.
    bool comesBackAfter(uint64_t nanoseconds) {
        time += nanoseconds - 20000000ull;
        frame();
        const bool early = turn();
        time += 20000000ull;
        frame();
        const bool onTime = turn();
        frame();
        return !early && onTime && pads.reading();
    }

    void land(int id, float x, float y) {
        siu::RawInput::Point& point = device.touches[device.touchCount++];
        point.id = id;
        point.x = x;
        point.y = y;
    }
    void lift(int id) {
        for (int i = 0; i < device.touchCount; ++i) {
            if (device.touches[i].id != id) continue;
            device.touches[i] = device.touches[--device.touchCount];
            return;
        }
    }
};

void testQuickPadsWhoReads() {
    using siu::Button::A;
    using siu::Button::Down;
    using siu::Button::Minus;
    // As long as no feeding thread comes by, the UI reads for itself, and nothing is marked.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        CHECK(!rig.turn());  // nothing offered: the buttons are not the feeding thread's
        for (int i = 0; i < 5; ++i) {
            rig.device.buttons = i % 2 ? Down : 0u;
            const siu::RawInput raw = rig.frame();
            CHECK_EQ(raw.buttons, rig.device.buttons);
            CHECK_EQ(raw.answeredButtons, 0u);
            CHECK(!rig.pads.reading());
            rig.wait(16.7);
        }
        CHECK(rig.hits.empty());
        // And where the feeding thread is not wanted, nothing is even offered.
        rig.frame(false);
        rig.frame(false);
        CHECK(!rig.turn());
        CHECK_EQ(rig.pads.stats().terms, 0u);
    }
    // It takes the offer at its next turn, and from then on the frames go by what it saw.
    {
        QuickRig rig;
        rig.map(false, 0, false);
        rig.frame();
        CHECK(rig.turn());
        rig.device.buttons = Minus;
        siu::RawInput raw = rig.frame();
        CHECK(rig.pads.reading());
        CHECK_EQ(rig.pads.stats().terms, 1u);
        CHECK_EQ(raw.buttons, 0u);  // what the feeding thread saw at its turn, not what the device shows by now
        rig.wait(5);
        CHECK(rig.turn());
        rig.land(1, 300.0f, 400.0f);
        raw = rig.frame();
        CHECK_EQ(raw.buttons, Minus);
        CHECK_EQ(raw.answeredButtons, 0u);  // the pads are not showing: nothing is answered
        CHECK_EQ(raw.touchCount, 0);
        rig.wait(5);
        rig.turn();
        raw = rig.frame();
        CHECK_EQ(raw.touchCount, 1);
        CHECK_EQ(raw.touches[0].id, 1);
        CHECK_EQ(raw.touches[0].x, 300);
        CHECK_EQ(raw.touches[0].y, 400);
        CHECK_EQ(raw.touches[0].quickPad, -1);
        CHECK(rig.hits.empty());
        CHECK_EQ(rig.pads.answerCount(), 0);
    }
    // What was down when the UI offered is not a new press for the feeding thread: the UI has seen it.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.device.buttons = A;
        const siu::Rect pad = siu::padgrid::rect(3);
        rig.land(4, pad.centerX(), pad.centerY());
        siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.buttons, A);
        rig.device.buttons = A | Down;  // this one comes after the offer...
        CHECK(rig.turn());
        CHECK_EQ(rig.hits.size(), 1);  // ...and is the feeding thread's
        CHECK_EQ(rig.hit(0).pad, 0);
        raw = rig.frame();
        CHECK_EQ(raw.buttons, A | Down);
        CHECK_EQ(raw.answeredButtons, Down);
        CHECK_EQ(raw.touches[0].quickPad, -1);
    }
    // An offer that is taken in the very moment the UI asks for it back: the UI may not read for itself
    // any more, and has no report yet. For one frame nothing changes.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.device.buttons = Minus;
        rig.frame();
        CHECK(rig.pads.beginTurn());
        rig.device.buttons = Minus | Down;
        siu::RawInput raw = rig.frame();
        CHECK(rig.pads.reading());
        CHECK_EQ(raw.buttons, Minus);
        siu::QuickPads::Hit found[siu::QuickPads::kMaxHits];
        CHECK_EQ(rig.pads.turn(rig.device, rig.time, false, found), 1);
        raw = rig.frame();
        CHECK_EQ(raw.buttons, Minus | Down);
        CHECK_EQ(raw.answeredButtons, Down);
        CHECK_EQ(rig.pads.answerCount(), 1);
    }
    // A feeding thread that stands still loses the reading, and gets it offered again later and later.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        CHECK(rig.pads.reading());
        for (int i = 0; i < 7; ++i) {  // 35 ms without a turn are not standing still yet
            rig.wait(5);
            rig.frame();
        }
        CHECK(rig.pads.reading());
        rig.wait(6);
        rig.device.buttons = Down;
        siu::RawInput raw = rig.frame();
        CHECK(!rig.pads.reading());
        CHECK_EQ(rig.pads.stats().takenBack, 1u);
        CHECK_EQ(raw.buttons, Down);        // read by the UI itself...
        CHECK_EQ(raw.answeredButtons, 0u);  // ...and its own to answer
        CHECK(!rig.turn());                 // it comes back to find that the buttons are not its own any more
        CHECK(rig.hits.empty());
        uint64_t backoff = siu::QuickPads::kFirstBackoffNanoseconds;
        for (uint32_t round = 2; round < 10; ++round) {
            // No offer until the time is up, then there is one. It is taken...
            CHECK(rig.comesBackAfter(backoff));
            CHECK_EQ(rig.pads.stats().terms, round);
            // ...and the thread stands still again. One frame without news does not say so yet, however
            // long it took: two do.
            rig.wait(60);
            rig.frame();
            CHECK(rig.pads.reading());
            rig.wait(1);
            rig.frame();
            CHECK(!rig.pads.reading());
            CHECK_EQ(rig.pads.stats().takenBack, round);
            backoff = std::min(backoff * 2, siu::QuickPads::kLongestBackoffNanoseconds);
        }
        CHECK_EQ(backoff, siu::QuickPads::kLongestBackoffNanoseconds);
    }
    // The whole app was put to sleep and wakes up. The first frame finds an old report, but the feeding
    // thread is as awake as the UI and reports before the next one: nobody stood still.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.wait(5);
        rig.turn();
        rig.wait(3);
        rig.frame();
        rig.wait(600000);  // ten minutes
        rig.frame();
        CHECK(rig.pads.reading());
        rig.wait(4);
        CHECK(rig.turn());
        rig.wait(12);
        rig.frame();
        CHECK(rig.pads.reading());
        CHECK_EQ(rig.pads.stats().takenBack, 0u);
        // Had it not come back, the frame after would have known.
        rig.wait(600000);
        rig.frame();
        CHECK(rig.pads.reading());
        rig.wait(16);
        rig.frame();
        CHECK(!rig.pads.reading());
        CHECK_EQ(rig.pads.stats().takenBack, 1u);
    }
    // A feeding thread that stood still and then read well for a good while is not held to it: the
    // next time it stands still, the wait starts over.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.standStill();
        CHECK(!rig.pads.reading());
        CHECK(rig.comesBackAfter(siu::QuickPads::kFirstBackoffNanoseconds));
        rig.standStill();
        CHECK(rig.comesBackAfter(2 * siu::QuickPads::kFirstBackoffNanoseconds));
        rig.standStill();
        CHECK(rig.comesBackAfter(4 * siu::QuickPads::kFirstBackoffNanoseconds));
        int turns = 0;
        for (int i = 0; i < 2100; ++i) {  // ten and a half seconds of turns and frames
            rig.wait(5);
            if (rig.turn()) ++turns;
            if (i % 3 == 2) rig.frame();
        }
        CHECK_EQ(turns, 2100);
        CHECK_EQ(rig.pads.stats().takenBack, 3u);
        rig.standStill();
        CHECK_EQ(rig.pads.stats().takenBack, 4u);
        CHECK(rig.comesBackAfter(siu::QuickPads::kFirstBackoffNanoseconds));
        rig.standStill();
        CHECK(rig.comesBackAfter(2 * siu::QuickPads::kFirstBackoffNanoseconds));
    }
    // The UI cannot take the reading back in the middle of a turn. It waits for the end of it, and then
    // it knows what the turn answered: the hit is not answered twice.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.device.buttons = Down;
        CHECK(rig.pads.beginTurn());
        siu::RawInput raw = rig.frame(false);  // the direct way is about to close
        CHECK(rig.pads.reading());
        CHECK_EQ(raw.buttons, 0u);
        siu::QuickPads::Hit found[siu::QuickPads::kMaxHits];
        CHECK_EQ(rig.pads.turn(rig.device, rig.time, false, found), 1);
        raw = rig.frame(false);
        CHECK(!rig.pads.reading());
        CHECK_EQ(raw.buttons, Down);
        CHECK_EQ(raw.answeredButtons, Down);
        CHECK_EQ(rig.pads.answerCount(), 1);
        CHECK_EQ(rig.pads.stats().takenBack, 0u);  // it did not stand still: it was sent away
        siu::Input input;
        input.update(raw, 1.0 / 60.0);
        CHECK(!input.pressed(Down));
        raw = rig.frame(false);
        CHECK_EQ(raw.answeredButtons, 0u);  // held since the frame before: no press either way
        CHECK_EQ(rig.pads.answerCount(), 0);
        input.update(raw, 1.0 / 60.0);
        CHECK(!input.pressed(Down));
        CHECK(!rig.turn());
    }
    // The same with a finger, and with what the last turn answered after the UI last looked.
    {
        QuickRig rig;
        rig.map(true, 1, false);
        rig.handOver();
        const siu::Rect pad = siu::padgrid::rect(9);
        rig.land(6, pad.centerX(), pad.centerY());
        rig.device.buttons = A;
        CHECK(rig.turn());
        CHECK_EQ(rig.hits.size(), 2);
        rig.land(7, pad.centerX(), 50.0f);  // this finger lands after the last turn: it is the UI's
        siu::RawInput raw = rig.frame(false);
        CHECK(!rig.pads.reading());
        CHECK_EQ(raw.answeredButtons, A);
        CHECK_EQ(raw.touchCount, 2);
        CHECK_EQ(raw.touches[0].quickPad, 16 + 9);
        CHECK_EQ(raw.touches[1].quickPad, -1);
        CHECK_EQ(rig.pads.answerCount(), 2);
        // Wanted again: the feeding thread starts from what the UI has seen, so nothing of this is new.
        rig.frame();
        CHECK(rig.turn());
        raw = rig.frame();
        CHECK(rig.pads.reading());
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(raw.answeredButtons, 0u);
        CHECK_EQ(raw.touches[0].quickPad, -1);
        CHECK_EQ(rig.pads.stats().terms, 2u);
        CHECK_EQ(rig.pads.stats().hits, 2u);
    }
}

void testQuickPadsAnswers() {
    using namespace siu::Button;
    namespace grid = siu::padgrid;
    // The eight buttons play the first eight pads of the bank that shows, and with ZL the next eight.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        const uint32_t buttons[8] = {Down, Left, Up, Right, B, Y, X, A};
        for (int i = 0; i < 8; ++i) {
            rig.device.buttons = buttons[i];
            rig.wait(5);
            rig.turn();
            CHECK_EQ(rig.hits.size(), i + 1);
            CHECK_EQ(rig.hit(rig.hits.size() - 1).pad, i);
            CHECK_EQ(rig.hit(rig.hits.size() - 1).velocity * 100.0f, 100);
            CHECK(!rig.hit(rig.hits.size() - 1).record);
            rig.wait(5);
            rig.turn();  // still held: no second hit
            CHECK_EQ(rig.hits.size(), i + 1);
            const siu::RawInput raw = rig.frame();
            CHECK_EQ(raw.answeredButtons, buttons[i]);
            CHECK_EQ(rig.pads.answerCount(), 1);
            CHECK_EQ(rig.pads.answer(0).pad, i);
            CHECK(!rig.pads.answer(0).erase);
            rig.device.buttons = 0;
            rig.wait(5);
            rig.turn();
            CHECK_EQ(rig.frame().answeredButtons, 0u);
            CHECK_EQ(rig.pads.answerCount(), 0);
        }
        rig.hits.clear();
        rig.map(true, 2, false);
        rig.device.buttons = ZL;
        rig.turn();
        rig.device.buttons = ZL | Y | Down;  // two at once
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(rig.hit(0).pad, 2 * 16 + 8 + 0);
        CHECK_EQ(rig.hit(1).pad, 2 * 16 + 8 + 5);
        rig.device.buttons = Y | Down | A;  // ZL lets go: the two that are held stay answered, the new one is pad 8
        rig.turn();
        CHECK_EQ(rig.hits.size(), 3);
        CHECK_EQ(rig.hit(2).pad, 2 * 16 + 7);
        CHECK_EQ(rig.frame().answeredButtons, Y | Down | A);
        // Other buttons are passed on and never answered.
        rig.device.buttons = Plus | Minus | L | R | StickL | StickR | ZR;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 3);
        const siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.buttons, Plus | Minus | L | R | StickL | StickR | ZR);
        CHECK_EQ(raw.answeredButtons, 0u);
        rig.device.buttons = 0;
        rig.turn();
        rig.frame();
        // The last bank and the last pad: 64 pads, counted from 0.
        rig.map(true, 3, false);
        rig.device.buttons = ZL;
        rig.turn();
        rig.device.buttons = ZL | A;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 4);
        CHECK_EQ(rig.hit(rig.hits.size() - 1).pad, siu::kNumPads - 1);
        rig.map(true, 7, false);  // a bank that is not there is one that is
        rig.device.buttons = 0;
        rig.turn();
        rig.device.buttons = Down;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 5);
        CHECK_EQ(rig.hit(rig.hits.size() - 1).pad, 3 * 16);
    }
    // While the pads do not show, a press is passed on untouched. The moment they show, it is a hit:
    // what counts is what the UI last said when the press is found.
    {
        QuickRig rig;
        rig.map(false, 0, false);
        rig.handOver();
        rig.device.buttons = B;
        rig.turn();
        siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.buttons, B);
        CHECK_EQ(raw.answeredButtons, 0u);
        CHECK(rig.hits.empty());
        rig.map(true, 0, false);
        rig.turn();  // held since before: it stays the UI's
        CHECK(rig.hits.empty());
        rig.device.buttons = 0;
        rig.turn();
        rig.device.buttons = B;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        rig.map(false, 0, false);
        rig.device.buttons = B | X;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        raw = rig.frame();
        CHECK_EQ(raw.answeredButtons, B);  // the hit that sounded stays answered, whatever shows now
        CHECK_EQ(rig.pads.answerCount(), 1);
    }
    // ZL and ZR together clear a pad's track. That is the UI's to do: it is told, and nothing sounds.
    {
        QuickRig rig;
        rig.map(true, 1, false);
        rig.handOver();
        rig.device.buttons = ZL | ZR;
        rig.turn();
        rig.device.buttons = ZL | ZR | B;
        const siu::Rect pad = grid::rect(2);
        rig.land(1, pad.centerX(), pad.centerY());
        rig.turn();
        CHECK(rig.hits.empty());
        const siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.answeredButtons, B);
        CHECK_EQ(raw.touches[0].quickPad, 16 + 2);
        CHECK_EQ(rig.pads.answerCount(), 2);
        CHECK_EQ(rig.pads.answer(0).pad, 16 + 8 + 4);  // with ZL held the buttons are the second eight
        CHECK(rig.pads.answer(0).erase);
        CHECK_EQ(rig.pads.answer(1).pad, 16 + 2);
        CHECK(rig.pads.answer(1).erase);
        CHECK_EQ(rig.pads.stats().clears, 2u);
        CHECK_EQ(rig.pads.stats().hits, 0u);
    }
    // Recording. A hit goes into the pattern when ZR is held without ZL, or record is latched on, and
    // the feeding thread starts it only if the UI has the recording armed to match. If not, the hit
    // is the UI's: it sounds a frame later, and the take begins as it should.
    {
        struct Case {
            bool latch;
            uint32_t held;
            bool armed;
            int hits;
            bool record;
        };
        const Case cases[] = {
            {false, 0u, false, 1, false},      // no recording anywhere
            {false, ZR, true, 1, true},        // ZR held, and the UI knows
            {false, ZR, false, 0, false},      // ZR went down within this frame: the UI does not know yet
            {false, 0u, true, 0, false},       // ZR was let go within this frame
            {true, 0u, true, 1, true},         // latched
            {true, 0u, false, 0, false},       // latched within this frame
            {false, ZL, false, 1, false},      // ZL alone is the second eight pads
            {true, ZL, true, 1, true},         // and does not stand in the way of a latch
            {false, ZL | ZR, true, 0, false},  // both: that clears, whatever is armed
            {true, ZL | ZR, false, 0, false},
        };
        for (const Case& test : cases) {
            QuickRig rig;
            rig.map(true, 0, test.latch);
            rig.recording = test.armed;
            rig.device.buttons = test.held;
            rig.handOver();
            rig.device.buttons = test.held | X;
            const siu::Rect pad = grid::rect(12);
            rig.land(3, pad.centerX(), pad.centerY());
            rig.turn();
            CHECK_EQ(rig.hits.size(), test.hits * 2);
            for (const siu::QuickPads::Hit& found : rig.hits) CHECK(found.record == test.record);
            const bool cleared = (test.held & (ZL | ZR)) == (ZL | ZR);
            const siu::RawInput raw = rig.frame();
            CHECK_EQ(raw.answeredButtons, test.hits || cleared ? X : 0u);
            CHECK_EQ(raw.touches[0].quickPad, test.hits || cleared ? 12 : -1);
        }
    }
    // A finger plays the pad it lands on, louder in the middle. Where it goes afterwards plays nothing.
    {
        QuickRig rig;
        rig.map(true, 1, false);
        rig.handOver();
        const siu::Rect pad = grid::rect(5), other = grid::rect(10);
        rig.land(11, pad.centerX(), pad.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 16 + 5);
        CHECK_EQ(rig.hit(0).velocity * 100.0f, 100);
        rig.device.touches[0].x = other.centerX();  // it slides to another pad
        rig.device.touches[0].y = other.centerY();
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.touches[0].quickPad, 16 + 5);
        CHECK_EQ(raw.touches[0].x, other.centerX());
        // A second finger near the edge of that pad.
        rig.land(12, other.x + 3.0f, other.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(rig.hit(1).pad, 16 + 10);
        CHECK(rig.hit(1).velocity < 0.5f);
        CHECK(rig.hit(1).velocity == grid::velocityAt(10, other.x + 3.0f, other.centerY()));
        raw = rig.frame();
        CHECK_EQ(raw.touchCount, 2);
        CHECK_EQ(raw.touches[1].quickPad, 16 + 10);
        CHECK_EQ(rig.pads.answerCount(), 1);
        // It lifts and lands again: a new hit. The other one is still the finger of the pad it landed on.
        rig.lift(12);
        rig.turn();
        rig.land(12, other.centerX(), other.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 3);
        CHECK_EQ(rig.hit(2).pad, 16 + 10);
        raw = rig.frame();
        CHECK_EQ(raw.touchCount, 2);
        for (int i = 0; i < 2; ++i) CHECK_EQ(raw.touches[i].quickPad, raw.touches[i].id == 11 ? 16 + 5 : 16 + 10);
        // More fingers than there is room for are not there.
        rig.device.touchCount = siu::kMaxTouches + 5;
        rig.turn();
        CHECK_EQ(rig.frame().touchCount, siu::kMaxTouches);
        rig.device.touchCount = -3;
        rig.turn();
        CHECK_EQ(rig.frame().touchCount, 0);
    }
    // Every finger and every button at once: there is room for all of them.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.device.buttons = Down | Left | Up | Right | B | Y | X | A;
        for (int i = 0; i < siu::kMaxTouches; ++i) {
            const siu::Rect pad = grid::rect(i);
            rig.land(20 + i, pad.centerX(), pad.centerY());
        }
        rig.turn();
        CHECK_EQ(rig.hits.size(), siu::QuickPads::kMaxHits);
        const siu::RawInput raw = rig.frame();
        CHECK_EQ(rig.pads.answerCount(), 16);  // the UI is told about the latest sixteen...
        CHECK_EQ(rig.pads.stats().hits, 18u);  // ...and knows that there were more
        CHECK_EQ(raw.answeredButtons, rig.device.buttons);
        for (int i = 0; i < siu::kMaxTouches; ++i) CHECK_EQ(raw.touches[i].quickPad, i);
    }
    // The UI is told about every answer once, also when it is slow, up to the sixteen latest.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        for (int i = 0; i < 5; ++i) {
            rig.device.buttons = Up;
            rig.turn();
            rig.device.buttons = 0;
            rig.turn();
        }
        rig.frame();
        CHECK_EQ(rig.pads.answerCount(), 5);
        rig.frame();
        CHECK_EQ(rig.pads.answerCount(), 0);
        for (int i = 0; i < 40; ++i) {
            rig.device.buttons = i % 2 ? Up : Left;
            rig.turn();
            rig.device.buttons = 0;
            rig.turn();
        }
        rig.frame();
        CHECK_EQ(rig.pads.answerCount(), 16);
        CHECK_EQ(rig.pads.answer(0).pad, 1);
        CHECK_EQ(rig.pads.answer(15).pad, 2);
        CHECK_EQ(rig.pads.stats().hits, 45u);
        CHECK_EQ(rig.hits.size(), 45);
    }
    // How much sooner. A hit counts as sooner than a frame could have had it when the press came after
    // the frame before had looked: when the feeding thread's own look before the hit was no earlier.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.wait(16);
        rig.frame();  // the frame before
        rig.wait(2);
        rig.turn();  // a look after that frame: nothing yet
        rig.device.buttons = Down;
        rig.wait(5);
        rig.turn();  // the hit, 7 ms after the frame
        rig.wait(9.7);
        rig.frame();  // the next frame, 16.7 ms after the one before: it would have found the hit only now
        CHECK_EQ(rig.pads.stats().hits, 1u);
        CHECK_EQ(rig.pads.stats().sooner, 1u);
        CHECK_EQ(rig.pads.stats().soonerSum, 9700u);
        CHECK_EQ(rig.pads.stats().soonest, 9700u);

        // The frame before looked between the two looks of the feeding thread: nobody can tell whether it
        // would have seen the press. That hit is counted, but not as sooner.
        rig.device.buttons = 0;
        rig.wait(1.3);
        rig.turn();
        rig.wait(4);
        rig.frame();
        rig.device.buttons = Down;
        rig.wait(1);
        rig.turn();
        rig.wait(15.7);
        rig.frame();
        CHECK_EQ(rig.pads.stats().hits, 2u);
        CHECK_EQ(rig.pads.stats().sooner, 1u);

        // A slow frame: the hit would have waited for all of it.
        rig.device.buttons = 0;
        rig.wait(1);
        rig.turn();
        rig.device.buttons = Down;
        rig.wait(5);
        rig.turn();
        rig.wait(71);
        rig.frame();
        CHECK_EQ(rig.pads.stats().sooner, 2u);
        CHECK_EQ(rig.pads.stats().soonest, 71000u);
        CHECK_EQ(rig.pads.stats().soonerSum, 80700u);
    }
}

// What a hit means is the UI's to say, and other presses change it. A hit that comes after such a press
// waits for the UI, the way every hit did before: the feeding thread answers again when the UI has caught
// up with all of it.
void testQuickPadsWhatComesFirst() {
    using namespace siu::Button;
    namespace grid = siu::padgrid;
    // The next bank, and a hit right after it, before any frame: the hit is the UI's, and plays the new bank.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.device.buttons = R;
        rig.turn();
        rig.device.buttons = R | A;
        rig.turn();
        CHECK(rig.hits.empty());
        siu::RawInput raw = rig.read();
        CHECK_EQ(raw.buttons, R | A);
        CHECK_EQ(raw.answeredButtons, 0u);  // both are the UI's: first the bank, then the hit on it
        CHECK_EQ(rig.pads.answerCount(), 0);
        // In the middle of that frame, before the UI is done with it, nothing has changed.
        rig.device.buttons = R | A | B;
        rig.turn();
        CHECK(rig.hits.empty());
        rig.bank = 1;
        rig.done();
        // B was left to the UI as well, so the UI has to get to that one before another may sound.
        rig.device.buttons = R | A | B | X;
        rig.turn();
        CHECK(rig.hits.empty());
        raw = rig.frame();
        CHECK_EQ(raw.buttons, R | A | B | X);
        CHECK_EQ(raw.answeredButtons, 0u);
        // Now it has caught up, and the next hit is on the new bank at once.
        rig.device.buttons = R | A | B | X | Y;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 16 + 5);
        CHECK_EQ(rig.frame().answeredButtons, Y);
    }
    // Such a press and a hit in one look, and a button that is let go: the UI may act on that as well.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.device.buttons = L | Down;
        rig.turn();
        CHECK(rig.hits.empty());
        siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.buttons, L | Down);
        CHECK_EQ(raw.answeredButtons, 0u);
        rig.device.buttons = Down;  // L is let go
        rig.turn();
        rig.device.buttons = Down | Up;
        rig.turn();
        CHECK(rig.hits.empty());
        rig.frame();
        rig.device.buttons = Down | Up | Left;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 1);
        // A pad button that is let go is nothing the UI acts on.
        rig.device.buttons = Left;
        rig.turn();
        rig.device.buttons = Left | Right;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(rig.hit(1).pad, 3);
    }
    // ZL and ZR are part of a hit. They hold nothing up: the feeding thread reads off them what they mean.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.device.buttons = ZL;
        rig.turn();
        rig.device.buttons = ZL | B;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 8 + 4);
        rig.device.buttons = 0;
        rig.turn();
        rig.device.buttons = A;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(rig.hit(1).pad, 7);
        rig.frame();
        rig.device.buttons = ZL | ZR;  // both, and then a pad: that clears the pad's track
        rig.turn();
        rig.device.buttons = ZL | ZR | X;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        rig.frame();
        CHECK_EQ(rig.pads.answerCount(), 1);
        CHECK(rig.pads.answer(0).erase);
        CHECK_EQ(rig.pads.answer(0).pad, 8 + 6);
    }
    // Fingers. One that lands off the pads is the UI's, and so is a hit in the same look.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        const siu::Rect pad = grid::rect(5), other = grid::rect(10);
        rig.land(1, 500.0f, 60.0f);  // on the bar above the pads
        rig.land(2, pad.centerX(), pad.centerY());
        rig.turn();
        CHECK(rig.hits.empty());
        siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.touchCount, 2);
        CHECK_EQ(raw.touches[0].quickPad, -1);
        CHECK_EQ(raw.touches[1].quickPad, -1);
        // The UI has caught up: a finger on a pad is a hit again.
        rig.land(3, other.centerX(), other.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 10);
        raw = rig.frame();
        CHECK_EQ(raw.touches[2].quickPad, 10);
        // A finger that leaves a pad holds nothing up, whoever answered its landing...
        rig.lift(2);
        rig.turn();
        rig.lift(3);
        rig.turn();
        rig.land(4, pad.centerX(), pad.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(rig.hit(1).pad, 5);
        // ...but the one that leaves the bar does: the UI may act on that.
        rig.lift(1);
        rig.turn();
        rig.land(5, other.centerX(), other.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        raw = rig.frame();
        for (int i = 0; i < raw.touchCount; ++i) CHECK_EQ(raw.touches[i].quickPad, raw.touches[i].id == 4 ? 5 : -1);
        rig.land(6, other.centerX(), other.centerY());
        rig.turn();
        CHECK_EQ(rig.hits.size(), 3);
        CHECK_EQ(rig.hit(2).pad, 10);
    }
    // A finger that was down when the feeding thread took over may be anywhere: when it leaves, the UI
    // is asked first. And while the pads do not show, every finger is one of those.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        const siu::Rect pad = grid::rect(5);
        rig.land(1, pad.centerX(), pad.centerY());
        rig.handOver();
        rig.lift(1);
        rig.turn();
        rig.device.buttons = A;
        rig.turn();
        CHECK(rig.hits.empty());
        rig.frame();
        rig.map(false, 0, false);
        rig.land(2, pad.centerX(), pad.centerY());  // on another screen, where a pad would be
        rig.turn();
        rig.frame();
        rig.map(true, 0, false);  // the pads show again, by themselves
        rig.lift(2);
        rig.turn();
        rig.device.buttons = A | B;
        rig.turn();
        CHECK(rig.hits.empty());
        rig.frame();
        rig.device.buttons = A | B | X;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
    }
    // A hit that was left to the UI is not overtaken by the next one. ZR goes down and a pad right after:
    // the UI has not armed the recording when that hit is found, so it is the UI's. A frame that began
    // before arms it. The next hit could be recorded now, but it would sound before the one that waits.
    {
        QuickRig rig;
        rig.map(true, 0, false);
        rig.handOver();
        rig.device.buttons = ZR;
        rig.turn();
        rig.read();  // this frame sees ZR, and nothing of the hit that follows
        rig.device.buttons = ZR | Down;
        rig.turn();
        CHECK(rig.hits.empty());
        rig.recording = true;
        rig.done();
        rig.device.buttons = ZR | Down | Up;
        rig.turn();
        CHECK(rig.hits.empty());
        const siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.buttons, ZR | Down | Up);
        CHECK_EQ(raw.answeredButtons, 0u);  // the UI plays both, in its own time and in their order
        rig.device.buttons = ZR | Down | Up | Left;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 1);
        CHECK(rig.hit(0).record);
    }
    // When the reading is handed over, the UI is in the middle of a frame: it has seen what it offers,
    // and has not acted on it yet. Until it has, a hit is not the feeding thread's.
    {
        QuickRig rig;
        rig.map(true, 2, false);
        rig.device.buttons = R;
        rig.read();         // the frame that offers: it has seen R, and the bank is still the old one
        CHECK(rig.turn());  // the offer is taken at once
        rig.device.buttons = R | A;
        rig.turn();
        CHECK(rig.hits.empty());  // not on the old bank
        rig.bank = 3;
        rig.done();
        siu::RawInput raw = rig.frame();
        CHECK_EQ(raw.buttons, R | A);
        CHECK_EQ(raw.answeredButtons, 0u);
        rig.device.buttons = R | A | B;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        CHECK_EQ(rig.hit(0).pad, 3 * 16 + 4);
        // The same after the reading went back and forth: what the UI said for the offer before says
        // nothing about this one.
        rig.frame();
        rig.frame(false);
        CHECK(!rig.pads.reading());
        rig.device.buttons = R | A | B | L;
        rig.read();
        CHECK(rig.turn());
        rig.device.buttons = R | A | B | L | X;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 1);
        rig.bank = 2;
        rig.done();
        rig.frame();
        rig.device.buttons = R | A | B | L | X | Y;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 2);
        CHECK_EQ(rig.hit(1).pad, 2 * 16 + 5);
        // And what the feeding thread was waiting for then is forgotten with the next offer: once the UI
        // is done with the frame that offers, the first hit is the feeding thread's.
        for (int i = 0; i < 6; ++i) {
            rig.device.buttons ^= Plus;
            rig.turn();
        }
        rig.frame();
        rig.frame(false);
        CHECK(!rig.pads.reading());
        rig.frame();
        CHECK(rig.turn());
        rig.device.buttons |= Up;
        rig.turn();
        CHECK_EQ(rig.hits.size(), 3);
        CHECK_EQ(rig.hit(2).pad, 2 * 16 + 2);
    }
}

// A world for the two threads of app/quick_pads.h: buttons and fingers that go down and come up on their
// own, a UI thread that takes a frame every 16 ms or so, and a feeding thread that takes a turn every
// 5 ms. Both are held up now and then, and they take their steps in whatever order chance has it. The
// pads show and do not show, and the feeding thread is wanted and not wanted. Whenever a button or a
// finger goes down, exactly one thing has to come of it: a hit that the feeding thread starts, or
// whatever the UI makes of a press, on the pads or on another screen. And one button and every finger
// beside the pads ask for the next bank: a hit that comes after that has to play it.
struct QuickWorld {
    static constexpr int kButtons = siu::padgrid::kNumButtons;
    static constexpr int kFingers = 3;
    static constexpr int kBankButton = kButtons + kFingers;  // the source that is the button for the next bank
    static constexpr int kSources = kBankButton + 1;
    static constexpr uint64_t kMs = 1000000ull;

    QuickWorld(uint32_t seed, double stallChance, double unwantedChance)
        : noise(seed), stalls(stallChance), unwanted(unwantedChance) {
        for (Source& source : sources) source.changesAt = now + between(100, 900) * kMs;
    }

    // ---- Chance ----
    uint32_t noise;
    double random() {  // 0 to 1
        noise = noise * 1664525u + 1013904223u;
        return static_cast<double>(noise >> 8) / 16777216.0;
    }
    uint64_t between(int low, int high) {
        return static_cast<uint64_t>(low + static_cast<int>(random() * (high - low + 1)));
    }
    // Between two steps of one thread: mostly no time at all, sometimes a few milliseconds.
    uint64_t lag() { return random() < 0.7 ? 0 : between(1, 3) * kMs; }

    // ---- The device ----
    struct Press {
        uint64_t at = 0;
        bool asksForBank = false;  // not a hit: the next bank
    };
    struct Effect {
        uint64_t at = 0;
        int bank = -1;  // the bank a hit played, -1 where nothing played
    };
    struct Source {
        bool down = false;
        uint64_t changesAt = 0;
        float x = 0.0f, y = 0.0f;  // a finger: where it is
        std::vector<Press> downs;  // when it went down
        std::vector<Effect> came;  // what came of that, and when
    };
    Source sources[kSources];
    std::vector<uint64_t> bankAsked;  // when the next bank was asked for
    uint64_t now = 1000 * kMs;
    bool settling = false;  // towards the end nothing goes down any more

    void moveDevice() {
        for (int index = 0; index < kSources; ++index) {
            Source& source = sources[index];
            if (now < source.changesAt) continue;
            // Long enough down and up that whoever reads cannot miss it, even when held up.
            source.changesAt = now + between(260, 700) * kMs;
            if (!source.down && settling) continue;
            source.down = !source.down;
            if (!source.down) continue;
            Press press;
            press.at = now;
            press.asksForBank = index == kBankButton;
            if (index >= kButtons && index < kBankButton) {
                // A finger lands on one of the two pads that are its own, or beside the pads.
                const int finger = index - kButtons;
                const siu::Rect pad = siu::padgrid::rect(8 + finger + (random() < 0.5 ? 4 : 0));
                source.x = pad.centerX() + static_cast<float>(random() - 0.5) * pad.w * 0.8f;
                press.asksForBank = random() < 0.2;
                source.y =
                    press.asksForBank ? 60.0f : pad.centerY() + static_cast<float>(random() - 0.5) * pad.h * 0.8f;
            }
            if (press.asksForBank) bankAsked.push_back(now);
            source.downs.push_back(press);
        }
    }

    template <typename Reading>
    void read(Reading& reading) const {
        reading.buttons = 0;
        reading.touchCount = 0;
        for (int index = 0; index < kSources; ++index) {
            if (!sources[index].down) continue;
            if (index == kBankButton) {
                reading.buttons |= siu::Button::R;
            } else if (index < kButtons) {
                reading.buttons |= siu::padgrid::kButtons[index];
            } else {
                siu::RawInput::Point& point = reading.touches[reading.touchCount++];
                point.id = 40 + index;
                point.x = sources[index].x;
                point.y = sources[index].y;
            }
        }
    }

    // ---- The two threads ----
    siu::QuickPads pads;
    double stalls;    // how often the feeding thread stands still
    double unwanted;  // how often the direct way closes or opens
    int fastHits = 0, slowHits = 0, others = 0, banks = 0;

    int uiStep = 0;
    uint64_t uiAt = 0;
    siu::RawInput raw;
    siu::Input input;
    bool wanted = true;
    bool padsShow = true;
    int bank = 0;  // the UI's: how many times the next bank was asked for, as far as it knows

    int feedStep = 0;
    uint64_t feedAt = 0, feedWoke = 0;
    siu::QuickSample sample;

    void came(int source, int playedBank) {
        Effect effect;
        effect.at = now;
        effect.bank = playedBank;
        sources[source].came.push_back(effect);
    }

    void stepUi() {
        switch (uiStep) {
            case 0:  // the frame begins
                if (random() < unwanted) wanted = !wanted;
                pads.beforeRead(now, wanted);
                uiStep = 1;
                uiAt = now + lag();
                break;
            case 1:  // it reads the device
                raw = siu::RawInput();
                read(raw);
                uiStep = 2;
                uiAt = now + lag();
                break;
            case 2:  // it does what the app does with it: first what is not a hit, then the hits
                pads.afterRead(raw);
                input.update(raw, 1.0 / 60.0);
                if (input.pressed(siu::Button::R)) {
                    came(kBankButton, -1);
                    ++bank;
                    ++banks;
                }
                for (const siu::Touch& touch : input.touches()) {
                    if (!touch.began || touch.quickPad >= 0 || touch.y > 100.0f) continue;
                    came(touch.id - 40, -1);
                    ++bank;
                    ++banks;
                }
                for (int index = 0; index < kButtons; ++index) {
                    if (!input.pressed(siu::padgrid::kButtons[index])) continue;
                    came(index, padsShow ? bank % siu::kNumBanks : -1);
                    ++(padsShow ? slowHits : others);
                }
                for (const siu::Touch& touch : input.touches()) {
                    if (!touch.began || touch.quickPad >= 0 || touch.y <= 100.0f) continue;
                    came(touch.id - 40, padsShow ? bank % siu::kNumBanks : -1);
                    ++(padsShow ? slowHits : others);
                }
                if (random() < 0.03) padsShow = !padsShow;  // by itself, the way a panel opens when its time has come
                uiStep = 3;
                uiAt = now + lag();
                break;
            default:  // and when all of that is done, it says so
                pads.caughtUp(padsShow, bank, false);
                uiStep = 0;
                uiAt = now + (random() < 0.03 ? between(40, 110) : between(14, 18)) * kMs;  // a slow frame now and then
                break;
        }
    }

    void stepFeed() {
        switch (feedStep) {
            case 0:  // a tick wakes it
                feedWoke = now;
                if (pads.beginTurn()) {
                    feedStep = 1;
                    feedAt = now + lag();
                } else {
                    feedAt = now + 5 * kMs;
                }
                break;
            case 1:  // it reads the device
                read(sample);
                feedStep = 2;
                feedAt = now + lag();
                break;
            default: {  // and answers what it found
                siu::QuickPads::Hit hits[siu::QuickPads::kMaxHits];
                const int count = pads.turn(sample, feedWoke, false, hits);
                for (int i = 0; i < count; ++i) {
                    // The buttons play pads 1-8 of the bank, and finger n one of its pads 9+n and 13+n.
                    const int index = hits[i].pad % siu::kPadsPerBank;
                    came(index < kButtons ? index : kButtons + (index - 8) % 4, hits[i].pad / siu::kPadsPerBank);
                    ++fastHits;
                }
                feedStep = 0;
                feedAt = std::max(now + kMs, feedWoke + 5 * kMs);
                if (random() < stalls) feedAt += between(30, 400) * kMs;  // it stands still
                break;
            }
        }
    }

    void run(uint64_t milliseconds) {
        const uint64_t end = now + milliseconds * kMs;
        while (now < end) {
            settling = now + 2000 * kMs > end;
            moveDevice();
            // Whoever is due takes a step. When both are, chance says who goes first, step by step.
            while (now >= uiAt || now >= feedAt) {
                const bool ui = now >= uiAt && (now < feedAt || random() < 0.5);
                if (ui) {
                    stepUi();
                } else {
                    stepFeed();
                }
            }
            now += kMs;
        }
    }

    // How many times the next bank had been asked for by this time.
    int banksBy(uint64_t time) const {
        return static_cast<int>(std::upper_bound(bankAsked.begin(), bankAsked.end(), time) - bankAsked.begin());
    }

    // How many presses had not exactly one thing come of them, in time.
    int wrong() const {
        int count = 0;
        for (const Source& source : sources) {
            if (source.came.size() != source.downs.size()) {
                ++count;
                continue;
            }
            for (size_t i = 0; i < source.downs.size(); ++i) {
                const bool before = source.came[i].at < source.downs[i].at;
                const bool after = i + 1 < source.downs.size() && source.came[i].at >= source.downs[i + 1].at;
                if (before || after) ++count;
            }
        }
        return count;
    }
    // How many hits played a bank that was not the one to play: the bank that was asked for when the press
    // came, or one that was asked for before the hit sounded.
    int wrongBank() const {
        int count = 0;
        for (const Source& source : sources) {
            for (size_t i = 0; i < source.downs.size() && i < source.came.size(); ++i) {
                if (source.came[i].bank < 0) continue;
                if (source.downs[i].asksForBank) {
                    ++count;  // that was no hit at all
                    continue;
                }
                bool right = false;
                for (int asked = banksBy(source.downs[i].at); asked <= banksBy(source.came[i].at); ++asked) {
                    right = right || asked % siu::kNumBanks == source.came[i].bank;
                }
                if (!right) ++count;
            }
        }
        return count;
    }
    size_t presses() const {
        size_t count = 0;
        for (const Source& source : sources) count += source.downs.size();
        return count;
    }
};

void testQuickPadsEveryPressOnce() {
    struct Kind {
        double stalls, unwanted;
    };
    // A feeding thread that never stands still, one that is sent away and called back all the time, one
    // that stands still now and then, and one that does little else.
    const Kind kinds[] = {{0.0, 0.0}, {0.0, 0.02}, {0.002, 0.005}, {0.05, 0.01}};
    int terms = 0, takenBack = 0, fastHits = 0, slowHits = 0, others = 0, banks = 0;
    for (const Kind& kind : kinds) {
        for (uint32_t seed = 1; seed <= 6; ++seed) {
            QuickWorld world(seed * 7919u, kind.stalls, kind.unwanted);
            world.run(120000);
            CHECK_EQ(world.wrong(), 0);
            CHECK_EQ(world.wrongBank(), 0);
            CHECK(world.presses() > 1000);
            // Every hit the feeding thread started, the UI was told about.
            CHECK_EQ(world.pads.stats().hits, world.fastHits);
            CHECK_EQ(world.fastHits + world.slowHits + world.others + world.banks, world.presses());
            CHECK_EQ(world.banks, world.bankAsked.size());
            if (kind.stalls == 0.0 && kind.unwanted == 0.0) {
                // Left alone, the feeding thread reads from its first turn on, and never loses the reading.
                CHECK_EQ(world.pads.stats().terms, 1u);
                CHECK_EQ(world.pads.stats().takenBack, 0u);
                CHECK(world.fastHits > world.slowHits);
            }
            terms += static_cast<int>(world.pads.stats().terms);
            takenBack += static_cast<int>(world.pads.stats().takenBack);
            fastHits += world.fastHits;
            slowHits += world.slowHits;
            others += world.others;
            banks += world.banks;
        }
    }
    // All of it did happen: hits from both threads, presses on other screens, other banks, and the reading
    // going back and forth, both when the feeding thread stood still and when it was sent away.
    CHECK(terms > 400);
    CHECK(takenBack > 40);
    CHECK(fastHits > 5000);
    CHECK(slowHits > 3000);
    CHECK(others > 5000);
    CHECK(banks > 3000);
}

// The same with two real threads that run as fast as they can, and buttons that move only when the move
// before has been looked at by whoever reads, and the UI has done what it asks for. Nothing is left to
// chance but the order in which the threads get to their steps, and that is the point: whatever it is,
// every press has exactly one thing come of it, and every hit plays the bank that shows.
void testQuickPadsTwoThreads() {
    namespace grid = siu::padgrid;
    struct World {
        siu::QuickPads pads;
        std::atomic<uint32_t> buttons{0};
        std::atomic<uint64_t> moves{0};       // how many times the buttons have changed
        std::atomic<uint64_t> feedTurned{0};  // the feeding thread has finished a turn that began after this many
        std::atomic<uint64_t> uiSaw{0};       // and the UI is done with a look that is later than this many
        std::atomic<bool> wanted{true};
        std::atomic<bool> stop{false};
    };
    World world;
    // Per pad of the first eight of each bank: hits the feeding thread started, hits the UI made, and presses.
    long fast[siu::kNumPads] = {}, slow[siu::kNumPads] = {}, downs[siu::kNumPads] = {};
    long theirs = 0, mine = 0;

    std::thread feed([&world, &fast] {
        uint32_t noise = 11;
        while (!world.stop.load()) {
            const uint64_t moves = world.moves.load();
            if (world.pads.beginTurn()) {
                siu::QuickSample sample;
                sample.buttons = world.buttons.load();
                siu::QuickPads::Hit hits[siu::QuickPads::kMaxHits];
                const int count = world.pads.turn(sample, 0, false, hits);
                for (int i = 0; i < count; ++i) ++fast[hits[i].pad];
                world.feedTurned.store(moves);
            }
            noise = noise * 1664525u + 1013904223u;
            if ((noise >> 24) < 96) std::this_thread::yield();
        }
    });
    std::thread ui([&world, &slow, &theirs, &mine] {
        uint32_t noise = 5;
        siu::Input input;
        bool padsShow = true;
        int bank = 0;
        while (!world.stop.load()) {
            const uint64_t moves = world.moves.load();
            const uint64_t feedTurned = world.feedTurned.load();
            world.pads.beforeRead(0, world.wanted.load());
            siu::RawInput raw;
            raw.buttons = world.buttons.load();
            world.pads.afterRead(raw);
            input.update(raw, 1.0 / 60.0);
            if (input.pressed(siu::Button::R)) bank = (bank + 1) % siu::kNumBanks;
            for (int i = 0; i < grid::kNumButtons; ++i) {
                if (input.pressed(grid::kButtons[i])) ++slow[bank * siu::kPadsPerBank + i];
            }
            noise = noise * 1664525u + 1013904223u;
            if ((noise >> 24) < 8) padsShow = !padsShow;
            world.pads.caughtUp(padsShow, bank, false);
            // Where the frame read the buttons itself, it has seen every move there was when it began.
            // Where it went by the feeding thread, it has seen what that thread's finished turns have,
            // and of a turn that was still under way it cannot know.
            const bool wentByTheirs = world.pads.reading();
            ++(wentByTheirs ? theirs : mine);
            world.uiSaw.store(wentByTheirs ? std::min(moves, feedTurned) : moves);
            if (((noise >> 16) & 0xFF) < 96) std::this_thread::yield();
        }
    });

    const int kMoves = 60000;
    uint32_t noise = 2026;
    uint32_t held = 0;
    int bank = 0;
    bool stuck = false;
    const auto started = std::chrono::steady_clock::now();
    for (int move = 1; move <= kMoves && !stuck; ++move) {
        noise = noise * 1664525u + 1013904223u;
        const int which = static_cast<int>((noise >> 16) % 9);  // one of the eight pads, or the next bank
        const uint32_t button = which < grid::kNumButtons ? grid::kButtons[which] : siu::Button::R;
        held ^= button;
        if (held & button) {
            if (which < grid::kNumButtons) {
                ++downs[bank * siu::kPadsPerBank + which];
            } else {
                bank = (bank + 1) % siu::kNumBanks;
            }
        }
        world.buttons.store(held);
        world.moves.store(static_cast<uint64_t>(move));
        if (move % 61 == 0) world.wanted.store(!world.wanted.load());
        while (world.uiSaw.load() < static_cast<uint64_t>(move)) {
            std::this_thread::yield();
            stuck = std::chrono::steady_clock::now() - started > std::chrono::seconds(120);
            if (stuck) break;
        }
    }
    world.stop.store(true);
    feed.join();
    ui.join();
    // Two more frames, for what the feeding thread answered at the very end.
    for (int i = 0; i < 2; ++i) {
        world.pads.beforeRead(0, false);
        siu::RawInput raw;
        raw.buttons = held;
        world.pads.afterRead(raw);
        world.pads.caughtUp(false, 0, false);
    }

    CHECK(!stuck);
    long total = 0, fastTotal = 0, different = 0;
    for (int pad = 0; pad < siu::kNumPads; ++pad) {
        if (fast[pad] + slow[pad] != downs[pad]) ++different;
        total += downs[pad];
        fastTotal += fast[pad];
    }
    CHECK_EQ(different, 0);
    CHECK(total > kMoves / 3);
    CHECK(fastTotal > 100);          // the feeding thread did get to read...
    CHECK(fastTotal < total - 100);  // ...and the UI too
    CHECK(theirs > 1000);
    CHECK(mine > 1000);
    CHECK(world.pads.stats().terms > 10);
    CHECK_EQ(world.pads.stats().hits, fastTotal);  // and the UI was told about every hit that thread started
    CHECK(!world.pads.reading());
}

struct TestCase {
    const char* name;
    void (*run)();
};

const TestCase kTests[] = {
    {"queue", testQueue},
    {"wav round trip", testWavRoundTrip},
    {"wav formats", testWavFormats},
    {"wav rejects bad input", testWavRejectsBadInput},
    {"kits", testKits},
    {"settings", testSettings},
    {"sound card health", testAudioHealth},
    {"tick clock", testTickClock},
    {"sound feed measures the console", testAudioFeedMeasures},
    {"sound feed keeps one piece to spare", testAudioFeedKeepsOneToSpare},
    {"sound feed counts the holes", testAudioFeedCountsHoles},
    {"sound feed checks its books", testAudioFeedChecksItsBooks},
    {"sound feed gives up", testAudioFeedGivesUp},
    {"pet sprites", testPetSprites},
    {"engine idle is silent", testEngineIdleIsSilent},
    {"pad plays sample", testPadPlaysSample},
    {"velocity, pan and pitch", testVelocityPanAndPitch},
    {"stereo sample", testStereoSample},
    {"sequencer timing", testSequencerTiming},
    {"block size does not change timing", testBlockSizeDoesNotChangeTiming},
    {"swing", testSwing},
    {"tempo change while playing", testTempoChangeWhilePlaying},
    {"pattern switch waits for bar line", testPatternSwitchWaitsForBarLine},
    {"live recording", testLiveRecording},
    {"step pitch and velocity", testStepPitchAndVelocity},
    {"voice limit and choke", testVoiceLimitAndChoke},
    {"limiter", testLimiter},
    {"loud bass keeps its shape", testLoudBassKeepsItsShape},
    {"limiter leaves quiet sound alone", testLimiterLeavesQuietSoundAlone},
    {"limiter holds every stream", testLimiterHoldsEveryStream},
    {"limiter keeps bass steady", testLimiterKeepsBassSteady},
    {"limiter holds and lets go", testLimiterHoldsAndLetsGo},
    {"limiter survives nonsense", testLimiterSurvivesNonsense},
    {"metronome", testMetronome},
    {"odd numbers are ignored", testOddNumbersAreIgnored},
    {"project round trip", testProjectRoundTrip},
    {"drift scales", testDriftScales},
    {"drift settings", testDriftSettings},
    {"drift drone", testDriftDrone},
    {"drift fireflies and notes", testDriftFirefliesAndNotes},
    {"drift sounds", testDriftSounds},
    {"drift plays under the beat", testDriftPlaysUnderTheBeat},
    {"drift in a project", testDriftInProject},
    {"sway chords", testSwayChords},
    {"sway reeds", testSwayStrings},
    {"sway settings", testSwaySettings},
    {"sway plucked notes", testSwayPluck},
    {"sway chord", testSwayChordPad},
    {"sway arpeggio", testSwayArp},
    {"sway echo", testSwayEcho},
    {"sway harmony stays clean", testSwayHarmonyStaysClean},
    {"sway hands", testSwayHands},
    {"sway under the beat", testSwayUnderTheBeat},
    {"sway in a project", testSwayInProject},
    {"sway damping", testSwayDamp},
    {"motion: lean, raise and shake", testMotion},
    {"motion with an odd gyro", testMotionWithOddGyro},
    {"a hand that moves", testHandMotion},
    {"sway chords on the buttons", testSwayPlayerChords},
    {"sway notes on the buttons", testSwayPlayerNotes},
    {"mix gain", testMixGain},
    {"mixer levels", testMixerLevels},
    {"fader glides", testFaderGlides},
    {"mix in a project", testMixInProject},
    {"files", testFiles},
    {"sound library list", testLibraryIndex},
    {"pad sounds file", testPadSources},
    {"sound library without a network", testSoundLibraryOffline},
    {"log", testLog},
    {"input buttons and sticks", testInputButtons},
    {"input touches", testInputTouches},
    {"input: presses that were answered", testInputAnsweredPresses},
    {"where the pads sit", testPadGrid},
    {"a hit from the audio thread", testEnginePlaysAtOnce},
    {"quick pads: who reads the buttons", testQuickPadsWhoReads},
    {"quick pads: what is answered", testQuickPadsAnswers},
    {"quick pads: what comes first", testQuickPadsWhatComesFirst},
    {"quick pads: every press once", testQuickPadsEveryPressOnce},
    {"quick pads: two threads", testQuickPadsTwoThreads},
    {"json", testJson},
    {"keys file", testKeys},
    {"song names", testSongNames},
    {"song round trip", testSongRoundTrip},
    {"midi export", testMidiExport},
    {"song starter request", testSongStarterRequest},
    {"song starter answer", testSongStarterAnswer},
    {"samples named after parts", testPartSamples},
};

}  // namespace

// Without arguments all tests run. With one, only those whose name has it in it.
int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);  // so that what was checked is on record if a test ends the program
    const char* only = argc > 1 ? argv[1] : "";
    for (const TestCase& test : kTests) {
        if (!std::strstr(test.name, only)) continue;
        const int before = failures;
        test.run();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", test.name);
    }
    std::printf("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
