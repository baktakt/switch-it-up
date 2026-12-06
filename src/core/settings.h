// What belongs to the player and their device, kept apart from the beat: the
// mascot they picked, and the sound buffer this device turned out to need.
//
// The file is plain text, like the project:
//
//     switch-it-up settings 1
//     pet dog
//     audio-buffer 2048
//     audio-output buffered
//
// Lines the app does not know are skipped, so an older version can read the
// file of a newer one.
#pragma once

#include <string>

namespace siu {

// The mascot in the corner. Unset means the player has not been asked yet.
enum class Pet { Unset, Dog, Cat, Boombox };

struct Settings {
    Pet pet = Pet::Unset;
    // Frames per buffer for the sound card. The app writes this when the
    // usual size broke up on this device. 0 means the usual size.
    int audioBuffer = 0;
    // True for "audio-output buffered": the player wants sound to go through
    // SDL's buffers even where the device can be fed directly. The app never
    // writes this on its own. It is the way out for a console on which the
    // direct way plays badly and does not notice.
    bool audioBuffered = false;
};

// "dog", "cat" or "neither", the words used in the file and on screen. Empty for Unset.
const char* petName(Pet pet);

std::string serializeSettings(const Settings& settings);
// Returns false when the text is not a settings file. Values it cannot read keep their default.
bool parseSettings(Settings& settings, const std::string& text);

bool saveSettings(const Settings& settings, const std::string& path);
bool loadSettings(Settings& settings, const std::string& path);

}  // namespace siu
