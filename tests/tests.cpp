// Unit tests for everything that runs without a window or a console: the
// audio engine, the file formats and the input handling. No test framework
// needed: build the `siu-tests` target and run it, or use `ctest`.
#include <algorithm>
#include <array>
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
#include "app/pet_sprites.h"
#include "app/sound_library.h"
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

    const std::string path = "siu-test-settings.txt";
    settings.pet = Pet::Dog;
    settings.audioBuffer = 2048;
    settings.audioBuffered = true;
    CHECK(siu::saveSettings(settings, path));
    siu::Settings loaded;
    CHECK(siu::loadSettings(loaded, path));
    CHECK(loaded.pet == Pet::Dog);
    CHECK_EQ(loaded.audioBuffer, 2048);
    CHECK(loaded.audioBuffered);
    std::remove(path.c_str());
    CHECK(!siu::loadSettings(loaded, path));
    CHECK(loaded.pet == Pet::Unset);
    CHECK_EQ(loaded.audioBuffer, 0);
    CHECK(!loaded.audioBuffered);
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
    CHECK(!siu::isSafeCardName("folder/kick.wav"));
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
    {"json", testJson},
    {"keys file", testKeys},
    {"song names", testSongNames},
    {"song round trip", testSongRoundTrip},
    {"midi export", testMidiExport},
    {"song starter request", testSongStarterRequest},
    {"song starter answer", testSongStarterAnswer},
};

}  // namespace

int main() {
    for (const TestCase& test : kTests) {
        const int before = failures;
        test.run();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", test.name);
    }
    std::printf("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
