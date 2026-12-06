// Unit tests for everything that runs without a window or a console: the
// audio engine, the file formats and the input handling. No test framework
// needed: build the `siu-tests` target and run it, or use `ctest`.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "app/input.h"
#include "app/pet_sprites.h"
#include "core/drift.h"
#include "core/engine.h"
#include "core/files.h"
#include "core/kits.h"
#include "core/log.h"
#include "core/project.h"
#include "core/settings.h"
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
using siu::Sample;
using siu::Step;

Sample makeTone(int frames, float level = 0.5f, int channels = 1) {
    Sample sample;
    sample.name = "test";
    sample.channels = channels;
    sample.data.assign(static_cast<size_t>(frames * channels), level);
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

    const std::string path = "siu-test-settings.txt";
    settings.pet = Pet::Dog;
    CHECK(siu::saveSettings(settings, path));
    siu::Settings loaded;
    CHECK(siu::loadSettings(loaded, path));
    CHECK(loaded.pet == Pet::Dog);
    std::remove(path.c_str());
    CHECK(!siu::loadSettings(loaded, path));
    CHECK(loaded.pet == Pet::Unset);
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
    std::vector<float> out(200 * 2);
    engine->render(out.data(), 200);
    CHECK(out[0] > 0.1f);  // sounds from the first frame
    CHECK(out[2 * 50] > 0.1f);
    CHECK(out[2 * 150] == 0.0f);                              // and stops when the sample ends
    CHECK(std::fabs(out[2 * 50] - out[2 * 50 + 1]) < 1e-6f);  // centred by default
    CHECK_EQ(engine->padTriggerCount(3), 1);
    CHECK_EQ(engine->activeVoices(), 0);

    // An empty pad makes no sound and does not count as a trigger
    engine->triggerPad(4, 1.0f);
    engine->render(out.data(), 200);
    CHECK(out[0] == 0.0f);
    CHECK_EQ(engine->padTriggerCount(4), 0);
}

void testVelocityPanAndPitch() {
    auto engine = std::make_unique<Engine>();
    const Sample tone = makeTone(1000, 0.5f);
    engine->setPadSample(0, &tone);
    std::vector<float> out(64 * 2);

    engine->triggerPad(0, 1.0f);
    engine->render(out.data(), 64);
    const float loud = out[2 * 32];
    renderFrames(*engine, 2000);
    engine->triggerPad(0, 0.5f);
    engine->render(out.data(), 64);
    const float soft = out[2 * 32];
    CHECK(soft > 0.0f && soft < loud * 0.5f);
    renderFrames(*engine, 2000);

    engine->setPadPan(0, -1.0f);
    engine->triggerPad(0, 1.0f);
    engine->render(out.data(), 64);
    CHECK(out[2 * 32] > 0.1f);
    CHECK(std::fabs(out[2 * 32 + 1]) < 1e-4f);
    renderFrames(*engine, 2000);
    engine->setPadPan(0, 0.0f);

    // One octave up plays the sample in half the time
    engine->setPadPitch(0, 12.0f);
    engine->triggerPad(0, 1.0f);
    std::vector<float> longer(800 * 2);
    engine->render(longer.data(), 800);
    CHECK(longer[2 * 400] > 0.1f);
    CHECK(longer[2 * 600] == 0.0f);

    // A 24 kHz sample is stretched to twice as many output frames
    Sample half = makeTone(100, 0.5f);
    half.rate = 24000;
    engine->setPadSample(1, &half);
    engine->triggerPad(1, 1.0f);
    engine->render(longer.data(), 800);
    CHECK(longer[2 * 150] > 0.1f);
    CHECK(longer[2 * 250] == 0.0f);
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
    std::vector<float> out(64 * 2);
    engine->render(out.data(), 64);
    CHECK(out[2 * 10] > 0.0f);
    CHECK(out[2 * 10 + 1] < 0.0f);
    CHECK(std::fabs(out[2 * 10] + 2.0f * out[2 * 10 + 1]) < 1e-5f);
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
    CHECK(out[2 * 400] > 0.1f);
    CHECK(out[2 * 600] == 0.0f);  // an octave up: over after 500 frames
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
    CHECK(peak > 0.5f);
    CHECK(peak <= 0.93f);
    CHECK(engine->peakLevel() <= 0.93f);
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
    {"metronome", testMetronome},
    {"odd numbers are ignored", testOddNumbersAreIgnored},
    {"project round trip", testProjectRoundTrip},
    {"drift scales", testDriftScales},
    {"drift settings", testDriftSettings},
    {"drift drone", testDriftDrone},
    {"drift fireflies and notes", testDriftFirefliesAndNotes},
    {"drift plays under the beat", testDriftPlaysUnderTheBeat},
    {"drift in a project", testDriftInProject},
    {"mix gain", testMixGain},
    {"mixer levels", testMixerLevels},
    {"fader glides", testFaderGlides},
    {"mix in a project", testMixInProject},
    {"files", testFiles},
    {"log", testLog},
    {"input buttons and sticks", testInputButtons},
    {"input touches", testInputTouches},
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
