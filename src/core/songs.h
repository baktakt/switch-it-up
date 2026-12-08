// Songs: named copies of a beat in the songs folder, to come back to later.
//
// There is no standard file format for a whole groovebox project. A song is
// therefore the app's own project file (see project.h) with a few more lines:
// its name, the prompt it was started from, and the sound on every pad that
// does not play its default sound, in the pad-sounds.txt format:
//
//     switch-it-up project 1
//     song name late night jazz dnb
//     song prompt a jazzy drum and bass track
//     tempo 172
//     ...
//     pad 1 library sounds/kicks/808.wav
//
// Older builds open a song like any project and skip the extra lines. To take
// a beat to other music software, export it as a Standard MIDI File (midi.h).
#pragma once

#include <string>
#include <vector>

#include "core/engine.h"
#include "core/library.h"

namespace siu {

constexpr int kMaxSongNameLength = 32;

struct SongInfo {
    std::string name;    // as the player typed it, tidied up
    std::string prompt;  // the song starter prompt it came from, empty when typed in by hand
};

// Lowercase letters, digits, spaces and dashes, at most kMaxSongNameLength
// characters, no space at either end. Empty when nothing usable is left.
std::string tidySongName(const std::string& raw);

std::string serializeSong(const Engine& engine, const PadSources& sources, const SongInfo& info);
// Loads the beat into the engine and the pad sounds into `sources` (Default
// for pads without a line). Returns false when the text is not a project.
bool parseSong(Engine& engine, const std::string& text, PadSources& sources, SongInfo& info,
               std::string* error = nullptr);

// The file of a song in a songs folder that ends with a slash.
std::string songPath(const std::string& songsDir, const std::string& name);

// The names of the songs in the folder, sorted.
std::vector<std::string> listSongs(const std::string& songsDir);

}  // namespace siu
