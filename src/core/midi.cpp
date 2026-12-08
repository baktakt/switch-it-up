#include "core/midi.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/files.h"

namespace siu {
namespace {

constexpr int kTicksPerQuarter = 96;
constexpr int kTicksPerStep = kTicksPerQuarter / 4;
constexpr int kDrumChannel = 9;
constexpr int kTonal = -1;  // a channel is picked when the file is written

struct Named {
    const char* name;
    int channel;
    int note;
};

// The sounds of the built-in kits. Drums get General MIDI drum notes, tones
// the note they were tuned to.
const Named kKitSounds[] = {
    {"kick", kDrumChannel, 36},
    {"boom", kDrumChannel, 35},
    {"thud", kDrumChannel, 36},
    {"snare", kDrumChannel, 38},
    {"snap", kDrumChannel, 40},
    {"clap", kDrumChannel, 39},
    {"flick", kDrumChannel, 39},
    {"hat", kDrumChannel, 42},
    {"tick", kDrumChannel, 42},
    {"open hat", kDrumChannel, 46},
    {"fizz", kDrumChannel, 46},
    {"shaker", kDrumChannel, 70},
    {"crash", kDrumChannel, 49},
    {"rim", kDrumChannel, 37},
    {"clave", kDrumChannel, 75},
    {"wood", kDrumChannel, 76},
    {"bell", kDrumChannel, 56},
    {"tom lo", kDrumChannel, 45},
    {"tom mid", kDrumChannel, 47},
    {"tom hi", kDrumChannel, 50},
    {"bongo lo", kDrumChannel, 61},
    {"bongo hi", kDrumChannel, 60},
    {"bass", kTonal, 36},
    {"sub", kTonal, 35},
    {"blip", kTonal, 72},
    {"note c", kTonal, 48},
    {"note eb", kTonal, 51},
    {"note g", kTonal, 55},
    {"stab", kTonal, 48},
    {"zap", kTonal, 60},
    {"oh", kTonal, 51},
    {"hey", kTonal, 54},
};

void putVariable(std::string& out, uint32_t value) {
    uint8_t bytes[5];
    int count = 0;
    bytes[count++] = static_cast<uint8_t>(value & 0x7F);
    while ((value >>= 7) != 0) bytes[count++] = static_cast<uint8_t>((value & 0x7F) | 0x80);
    while (count > 0) out += static_cast<char>(bytes[--count]);
}

void put32(std::string& out, uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>((value >> shift) & 0xFF);
}

void put16(std::string& out, uint16_t value) {
    out += static_cast<char>(value >> 8);
    out += static_cast<char>(value & 0xFF);
}

void putChunk(std::string& out, const char* id, const std::string& data) {
    out.append(id, 4);
    put32(out, static_cast<uint32_t>(data.size()));
    out += data;
}

void putText(std::string& track, uint8_t type, const std::string& text) {
    putVariable(track, 0);
    track += static_cast<char>(0xFF);
    track += static_cast<char>(type);
    putVariable(track, static_cast<uint32_t>(text.size()));
    track += text;
}

void putEnd(std::string& track, uint32_t delta) {
    putVariable(track, delta);
    track += "\xFF\x2F";
    track += '\0';
}

struct Event {
    uint32_t tick;
    bool on;
    int note, velocity;
};

}  // namespace

MidiPad midiPadFor(const std::string& name, SoundTag tag) {
    MidiPad pad;
    pad.name = name.empty() ? "pad" : name;
    for (const Named& known : kKitSounds) {
        if (name == known.name) {
            pad.channel = known.channel;
            pad.note = known.note;
            return pad;
        }
    }
    switch (tag) {
        case SoundTag::Kick: pad.note = 36; break;
        case SoundTag::Snare: pad.note = 38; break;
        case SoundTag::Hat: pad.note = 42; break;
        case SoundTag::Perc: pad.note = 47; break;
        case SoundTag::Tone:
        case SoundTag::Voice:
        case SoundTag::User:
        case SoundTag::None:
            pad.channel = kTonal;
            pad.note = 60;
            break;
    }
    return pad;
}

std::string buildMidi(const Engine& engine, const MidiPads& pads, const std::string& title) {
    // The patterns that have notes, in order: they play one after the other.
    std::vector<int> patterns;
    for (int pattern = 0; pattern < kNumPatterns; ++pattern) {
        bool any = false;
        for (int pad = 0; pad < kNumPads && !any; ++pad) {
            for (int index = 0; index < kNumSteps && !any; ++index) any = engine.step(pattern, pad, index).on();
        }
        if (any) patterns.push_back(pattern);
    }
    const uint32_t songTicks = static_cast<uint32_t>(std::max<size_t>(patterns.size(), 1) * kNumSteps * kTicksPerStep);

    // Swing delays every second sixteenth by the share of the eighth the first one takes.
    const float swing = engine.swing();
    const uint32_t swingTick = static_cast<uint32_t>(std::lround(swing * 2.0f * kTicksPerStep));

    std::vector<std::string> tracks;
    std::string conductor;
    putText(conductor, 0x03, title.empty() ? "switch it up" : title);
    const uint32_t microsPerQuarter = static_cast<uint32_t>(std::lround(60000000.0 / engine.tempo()));
    putVariable(conductor, 0);
    conductor += "\xFF\x51\x03";
    conductor += static_cast<char>((microsPerQuarter >> 16) & 0xFF);
    conductor += static_cast<char>((microsPerQuarter >> 8) & 0xFF);
    conductor += static_cast<char>(microsPerQuarter & 0xFF);
    putVariable(conductor, 0);
    conductor += "\xFF\x58\x04\x04\x02\x18\x08";  // 4/4
    putEnd(conductor, songTicks);
    tracks.push_back(conductor);

    int nextTonalChannel = 0;
    for (int pad = 0; pad < kNumPads; ++pad) {
        const MidiPad& info = pads[static_cast<size_t>(pad)];
        std::vector<Event> events;
        for (size_t bar = 0; bar < patterns.size(); ++bar) {
            for (int index = 0; index < kNumSteps; ++index) {
                const Step step = engine.step(patterns[bar], pad, index);
                if (!step.on()) continue;
                uint32_t tick =
                    static_cast<uint32_t>((bar * kNumSteps + static_cast<size_t>(index / 2) * 2) * kTicksPerStep);
                if (index % 2 == 1) tick += swingTick;
                const int note = std::max(0, std::min(127, info.note + step.pitch));
                const int velocity = std::max(1, std::min(127, static_cast<int>(step.velocity)));
                const uint32_t length = info.channel == kDrumChannel ? kTicksPerStep / 2 : kTicksPerStep - 2;
                events.push_back({tick, true, note, velocity});
                events.push_back({tick + length, false, note, 0});
            }
        }
        if (events.empty()) continue;

        int channel = info.channel;
        if (channel != kDrumChannel) {
            channel = nextTonalChannel;
            nextTonalChannel = nextTonalChannel + 1 == kDrumChannel ? kDrumChannel + 1 : nextTonalChannel + 1;
            if (nextTonalChannel > 15) nextTonalChannel = 0;
        }
        // Offs before ons at the same tick, so a repeated note is not cut short.
        std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
            return a.tick != b.tick ? a.tick < b.tick : (!a.on && b.on);
        });

        std::string track;
        putText(track, 0x03, info.name);
        uint32_t now = 0;
        for (const Event& event : events) {
            putVariable(track, event.tick - now);
            now = event.tick;
            track += static_cast<char>((event.on ? 0x90 : 0x80) | channel);
            track += static_cast<char>(event.note);
            track += static_cast<char>(event.on ? event.velocity : 64);
        }
        putEnd(track, songTicks > now ? songTicks - now : 0);
        tracks.push_back(track);
    }

    std::string file;
    std::string header;
    put16(header, 1);
    put16(header, static_cast<uint16_t>(tracks.size()));
    put16(header, kTicksPerQuarter);
    putChunk(file, "MThd", header);
    for (const std::string& track : tracks) putChunk(file, "MTrk", track);
    return file;
}

bool exportMidi(const Engine& engine, const MidiPads& pads, const std::string& title, const std::string& path) {
    return writeTextFile(path, buildMidi(engine, pads, title));
}

}  // namespace siu
