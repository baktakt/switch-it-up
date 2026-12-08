// The sound library: an index of sounds that can be downloaded, and the
// file that remembers which sound sits on which pad.
//
// The index comes from the sounds repository (by default
// github.com/baktakt/switch-it-up-sounds). It is plain text, one sound per
// line, with tab-separated fields:
//
//     switch-it-up sounds 1
//     sound <tab> sounds/kicks/bd-808.wav <tab> 52344 <tab> 540 <tab> EKVelika <tab> CC0-1.0
//                 path                         bytes     ms      author         license
//
// The repository accepts CC0-1.0 and CC-BY-4.0 sounds. The browser shows the
// author and license of every sound, which is the credit CC-BY asks for.
//
// Lines that start with anything other than "sound" are skipped, so the
// format can grow without breaking older versions of the app.
//
// Everything in an index came from the internet. Paths are checked before
// they are used to name a file on the SD card (see isSafeLibraryPath).
#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/kits.h"

namespace siu {

struct LibrarySound {
    std::string path;      // "sounds/kicks/bd-808.wav", relative to the repository
    std::string category;  // "kicks": the folder under sounds/
    std::string name;      // "bd 808": the file name, tidied for a label
    std::string author;
    std::string license;  // "CC0-1.0" or "CC-BY-4.0"
    size_t bytes = 0;
    int millis = 0;
};

constexpr size_t kMaxLibrarySoundBytes = 8u * 1024 * 1024;
constexpr size_t kMaxLibraryIndexBytes = 1024u * 1024;

// Reads an index. Bad lines are skipped, not fatal. Returns false only when
// the text is not an index at all.
bool parseLibraryIndex(const std::string& text, std::vector<LibrarySound>& out, std::string* error = nullptr);

// Categories in the order the browser shows them: the usual drum kit order
// first, anything else after, alphabetically.
std::vector<std::string> libraryCategories(const std::vector<LibrarySound>& sounds);

// True for "sounds/<category>/<file>.wav" made of lowercase letters, digits,
// '-' and '_' only. Nothing else may come from an index into a file path.
bool isSafeLibraryPath(const std::string& path);

// Which pad colour a category gets.
SoundTag tagForCategory(const std::string& category);

// "Fat_Kick-01" becomes "fat kick 01": labels are lowercase everywhere.
std::string tidySoundName(const std::string& raw);

// ---------------------------------------------------------------------------
// Pad sounds: what the player put on each pad, kept in pad-sounds.txt.
//
//     switch-it-up pad sounds 1
//     pad 5 library sounds/kicks/bd-808.wav
//     pad 6 card fat kick.wav
//     pad 7 kit 1 3
//
// "library" paths are relative to the library folder, "card" names are files
// in the samples folder and "kit <kit> <sound>" is a sound of a built-in kit,
// counted from 0. Pads are counted from 1. A pad without a line plays what it
// played before the browser existed.
// ---------------------------------------------------------------------------

enum class PadSourceKind { Default, Library, Card, Kit };

struct PadSource {
    PadSourceKind kind = PadSourceKind::Default;
    std::string path;  // Library: index path. Card: file name.
    int kit = 0, sound = 0;

    bool operator==(const PadSource& other) const {
        return kind == other.kind && path == other.path && kit == other.kit && sound == other.sound;
    }
    bool operator!=(const PadSource& other) const { return !(*this == other); }
};

using PadSources = std::array<PadSource, kNumPads>;

std::string serializePadSources(const PadSources& sources);
bool parsePadSources(const std::string& text, PadSources& out);

// A file name in the samples folder: no tricks, and no folders except one
// named like a song ("night bus/kick.wav"), where a song keeps its own samples.
bool isSafeCardName(const std::string& name);

}  // namespace siu
