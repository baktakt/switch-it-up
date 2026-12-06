#include "core/settings.h"

#include <cstdlib>
#include <sstream>

#include "core/audio_health.h"
#include "core/files.h"

namespace siu {
namespace {

constexpr const char* kHeader = "switch-it-up settings";
constexpr Pet kPets[] = {Pet::Dog, Pet::Cat, Pet::Boombox};

}  // namespace

const char* petName(Pet pet) {
    switch (pet) {
        case Pet::Dog: return "dog";
        case Pet::Cat: return "cat";
        case Pet::Boombox: return "neither";
        case Pet::Unset: break;
    }
    return "";
}

std::string serializeSettings(const Settings& settings) {
    std::string text = std::string(kHeader) + " 1\n";
    if (settings.pet != Pet::Unset) text += std::string("pet ") + petName(settings.pet) + "\n";
    if (validAudioBuffer(settings.audioBuffer)) text += "audio-buffer " + std::to_string(settings.audioBuffer) + "\n";
    if (settings.audioBuffered) text += "audio-output buffered\n";
    return text;
}

bool parseSettings(Settings& settings, const std::string& text) {
    settings = Settings();
    std::istringstream lines(text);
    std::string line;
    if (!std::getline(lines, line) || line.compare(0, std::string(kHeader).size(), kHeader) != 0) return false;

    while (std::getline(lines, line)) {
        std::istringstream words(line);
        std::string key, value;
        words >> key >> value;
        if (key == "pet") {
            for (Pet pet : kPets) {
                if (value == petName(pet)) settings.pet = pet;
            }
        } else if (key == "audio-buffer") {
            // Only sizes the app itself would pick: anything else falls back to the usual one.
            char* end = nullptr;
            const long frames = std::strtol(value.c_str(), &end, 10);
            if (end != value.c_str() && *end == '\0' && frames >= kMinAudioBuffer && frames <= kMaxAudioBuffer &&
                validAudioBuffer(static_cast<int>(frames))) {
                settings.audioBuffer = static_cast<int>(frames);
            }
        } else if (key == "audio-output") {
            // "direct" is what the app does anyway where it can.
            settings.audioBuffered = value == "buffered";
        }
    }
    return true;
}

bool saveSettings(const Settings& settings, const std::string& path) {
    return writeTextFile(path, serializeSettings(settings));
}

bool loadSettings(Settings& settings, const std::string& path) {
    recoverTextFile(path);
    std::string text;
    if (!readTextFile(path, text)) {
        settings = Settings();
        return false;
    }
    return parseSettings(settings, text);
}

}  // namespace siu
