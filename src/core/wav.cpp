#include "core/wav.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace siu {
namespace {

constexpr uint16_t kFormatPcm = 1;
constexpr uint16_t kFormatFloat = 3;
constexpr uint16_t kFormatExtensible = 0xFFFE;

uint16_t readU16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

uint32_t readU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}

// Decodes one sample of the given format to a float in -1..1.
float decodeSample(const uint8_t* p, uint16_t format, int bits) {
    if (format == kFormatFloat) {
        if (bits == 32) {
            float f;
            std::memcpy(&f, p, sizeof f);
            return f;
        }
        double d;
        std::memcpy(&d, p, sizeof d);
        return static_cast<float>(d);
    }
    switch (bits) {
        case 8: return (static_cast<int>(p[0]) - 128) / 128.0f;
        case 16: return static_cast<int16_t>(readU16(p)) / 32768.0f;
        case 24: {
            int32_t v = p[0] | (p[1] << 8) | (p[2] << 16);
            if (v & 0x800000) v -= 0x1000000;  // sign extend
            return static_cast<float>(v) / 8388608.0f;
        }
        default:  // 32
            return static_cast<float>(static_cast<int32_t>(readU32(p)) / 2147483648.0);
    }
}

std::string baseName(const std::string& path) {
    size_t start = path.find_last_of("/\\:");
    start = (start == std::string::npos) ? 0 : start + 1;
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || dot < start) dot = path.size();
    return path.substr(start, dot - start);
}

}  // namespace

bool parseWav(const uint8_t* bytes, size_t size, Sample& out, std::string* error, const WavLimits& limits) {
    if (!bytes || size < 12 || std::memcmp(bytes, "RIFF", 4) != 0 || std::memcmp(bytes + 8, "WAVE", 4) != 0) {
        return fail(error, "not a wav file");
    }

    bool haveFormat = false;
    uint16_t format = 0;
    int channels = 0;
    int rate = 0;
    int bits = 0;
    int blockAlign = 0;
    const uint8_t* data = nullptr;
    size_t dataSize = 0;

    size_t pos = 12;
    while (pos + 8 <= size) {
        const uint8_t* chunk = bytes + pos;
        size_t chunkSize = readU32(chunk + 4);
        const size_t body = pos + 8;
        const size_t available = size - body;

        if (std::memcmp(chunk, "fmt ", 4) == 0) {
            if (chunkSize < 16 || available < 16) return fail(error, "broken fmt chunk");
            const uint8_t* f = bytes + body;
            format = readU16(f);
            channels = readU16(f + 2);
            rate = static_cast<int>(readU32(f + 4));
            blockAlign = readU16(f + 12);
            bits = readU16(f + 14);
            if (format == kFormatExtensible) {
                if (chunkSize < 40 || available < 40) return fail(error, "broken fmt chunk");
                format = readU16(f + 24);  // first two bytes of the sub-format GUID
            }
            haveFormat = true;
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            data = bytes + body;
            // Streamed files may carry a zero or oversized length: use what is really there.
            dataSize = (chunkSize == 0 || chunkSize > available) ? available : chunkSize;
            if (haveFormat) break;
        }

        if (chunkSize > available) break;
        pos = body + chunkSize + (chunkSize & 1);  // chunks are padded to an even size
    }

    if (!haveFormat) return fail(error, "no fmt chunk");
    if (!data) return fail(error, "no data chunk");

    const bool pcmOk = format == kFormatPcm && (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    const bool floatOk = format == kFormatFloat && (bits == 32 || bits == 64);
    if (!pcmOk && !floatOk) return fail(error, "unsupported sample format");
    if (channels < 1 || channels > 8) return fail(error, "unsupported channel count");
    if (rate < 4000 || rate > 192000) return fail(error, "unsupported sample rate");

    const int bytesPerSample = bits / 8;
    int frameBytes = bytesPerSample * channels;
    if (blockAlign > frameBytes) frameBytes = blockAlign;

    size_t frames = dataSize / static_cast<size_t>(frameBytes);
    const size_t maxFrames = static_cast<size_t>(limits.maxSeconds * rate);
    frames = std::min(frames, maxFrames);
    if (frames == 0) return fail(error, "no audio in file");

    const int outChannels = std::min(channels, 2);
    out.rate = rate;
    out.channels = outChannels;
    out.data.resize(frames * static_cast<size_t>(outChannels));

    float* dst = out.data.data();
    for (size_t i = 0; i < frames; ++i) {
        const uint8_t* frame = data + i * static_cast<size_t>(frameBytes);
        for (int c = 0; c < outChannels; ++c) {
            float v = decodeSample(frame + c * bytesPerSample, format, bits);
            if (!std::isfinite(v)) v = 0.0f;
            *dst++ = std::max(-1.0f, std::min(1.0f, v));
        }
    }
    return true;
}

bool loadWav(const std::string& path, Sample& out, std::string* error, const WavLimits& limits) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return fail(error, "cannot open file");

    std::vector<uint8_t> bytes;
    bool ok = false;
    if (std::fseek(file, 0, SEEK_END) == 0) {
        const long length = std::ftell(file);
        if (length > 0 && static_cast<size_t>(length) <= limits.maxFileBytes && std::fseek(file, 0, SEEK_SET) == 0) {
            bytes.resize(static_cast<size_t>(length));
            ok = std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size();
        } else if (length > 0 && static_cast<size_t>(length) > limits.maxFileBytes) {
            std::fclose(file);
            return fail(error, "file too large");
        }
    }
    std::fclose(file);
    if (!ok) return fail(error, "cannot read file");

    if (!parseWav(bytes.data(), bytes.size(), out, error, limits)) return false;
    out.name = baseName(path);
    return true;
}

std::vector<uint8_t> encodeWav16(const float* interleaved, int frames, int channels, int rate) {
    const uint32_t dataBytes = static_cast<uint32_t>(frames) * static_cast<uint32_t>(channels) * 2u;
    std::vector<uint8_t> bytes;
    bytes.reserve(44 + dataBytes);

    auto putU16 = [&bytes](uint32_t v) {
        bytes.push_back(static_cast<uint8_t>(v & 0xFF));
        bytes.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto putU32 = [&putU16](uint32_t v) {
        putU16(v & 0xFFFF);
        putU16(v >> 16);
    };
    auto putTag = [&bytes](const char* tag) { bytes.insert(bytes.end(), tag, tag + 4); };

    putTag("RIFF");
    putU32(36 + dataBytes);
    putTag("WAVE");
    putTag("fmt ");
    putU32(16);
    putU16(kFormatPcm);
    putU16(static_cast<uint32_t>(channels));
    putU32(static_cast<uint32_t>(rate));
    putU32(static_cast<uint32_t>(rate * channels * 2));
    putU16(static_cast<uint32_t>(channels * 2));
    putU16(16);
    putTag("data");
    putU32(dataBytes);

    const size_t count = static_cast<size_t>(frames) * static_cast<size_t>(channels);
    for (size_t i = 0; i < count; ++i) {
        const float v = std::max(-1.0f, std::min(1.0f, interleaved[i]));
        const int s = static_cast<int>(std::lround(v * 32767.0f));
        putU16(static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(s))));
    }
    return bytes;
}

bool saveWav16(const std::string& path, const float* interleaved, int frames, int channels, int rate,
               std::string* error) {
    const std::vector<uint8_t> bytes = encodeWav16(interleaved, frames, channels, rate);
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) return fail(error, "cannot create file");
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    std::fclose(file);
    return ok ? true : fail(error, "cannot write file");
}

}  // namespace siu
