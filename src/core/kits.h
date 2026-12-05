// The built-in kits. Every sound is synthesized from scratch when the app
// starts, so there are no sample files to ship or to license.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/sample.h"

namespace siu {

// What a sound is for. The UI colours pads and sequencer tracks by tag.
enum class SoundTag : uint8_t { None, Kick, Snare, Hat, Perc, Tone, Voice, User };

struct KitSound {
    Sample sample;
    SoundTag tag = SoundTag::None;
    float pan = 0.0f;        // -1 is left, 1 is right
    uint8_t chokeGroup = 0;  // sounds that share a non-zero group cut each other off
};

struct Kit {
    std::string name;
    std::vector<KitSound> sounds;  // kPadsPerBank entries, pad 1 first
};

// "blob": punchy drums, a bass and a few toys.
Kit buildBlobKit();

// "bolt": lo-fi percussion, robot voices and playable notes in C minor.
Kit buildBoltKit();

class Engine;

// Points the 16 pads of a bank at the sounds of a kit and applies their pan
// and choke settings. The kit must stay alive while the engine can play it.
void assignKit(Engine& engine, int bank, const Kit& kit);

}  // namespace siu
