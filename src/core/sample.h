// A block of audio held in memory. Immutable once handed to the engine.
#pragma once

#include <string>
#include <vector>

#include "core/config.h"

namespace siu {

struct Sample {
    std::string name;
    int rate = kSampleRate;
    int channels = 1;         // 1 (mono) or 2 (interleaved stereo)
    std::vector<float> data;  // samples in the range -1..1

    int frames() const { return channels > 0 ? static_cast<int>(data.size()) / channels : 0; }
    bool empty() const { return data.empty(); }
};

}  // namespace siu
