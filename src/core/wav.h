// Minimal WAV reader and writer. No dependencies, safe on untrusted files.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "core/sample.h"

namespace siu {

struct WavLimits {
    double maxSeconds = 20.0;                 // longer files are truncated
    size_t maxFileBytes = 64u * 1024 * 1024;  // larger files are rejected before reading
};

// Decodes a RIFF/WAVE image held in memory.
// Supports PCM 8/16/24/32-bit and IEEE float 32/64-bit at any sample rate.
// Mono and stereo are kept as they are, extra channels are dropped.
bool parseWav(const uint8_t* bytes, size_t size, Sample& out, std::string* error = nullptr,
              const WavLimits& limits = {});

// Reads and decodes a WAV file. The sample name is taken from the file name.
bool loadWav(const std::string& path, Sample& out, std::string* error = nullptr, const WavLimits& limits = {});

// Encodes interleaved float audio as a 16-bit PCM WAV image.
std::vector<uint8_t> encodeWav16(const float* interleaved, int frames, int channels, int rate);

// Writes interleaved float audio to a 16-bit PCM WAV file.
bool saveWav16(const std::string& path, const float* interleaved, int frames, int channels, int rate,
               std::string* error = nullptr);

}  // namespace siu
