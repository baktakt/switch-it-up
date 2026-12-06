// What the player set up for themselves, kept apart from the beat: for now
// that is the mascot they picked.
//
// The file is plain text, like the project:
//
//     switch-it-up settings 1
//     pet dog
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
};

// "dog", "cat" or "neither", the words used in the file and on screen. Empty for Unset.
const char* petName(Pet pet);

std::string serializeSettings(const Settings& settings);
// Returns false when the text is not a settings file. Values it cannot read keep their default.
bool parseSettings(Settings& settings, const std::string& text);

bool saveSettings(const Settings& settings, const std::string& path);
bool loadSettings(Settings& settings, const std::string& path);

}  // namespace siu
