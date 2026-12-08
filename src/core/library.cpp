#include "core/library.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace siu {
namespace {

// The order a drummer expects. Anything else follows alphabetically.
const char* const kCategoryOrder[] = {"kicks", "snares", "claps",  "hats", "cymbals", "toms", "percussion",
                                      "bass",  "tones",  "voices", "fx",   "ambient", "loops"};

int categoryRank(const std::string& category) {
    int rank = 0;
    for (const char* known : kCategoryOrder) {
        if (category == known) return rank;
        ++rank;
    }
    return rank;
}

std::vector<std::string> splitTabs(const std::string& line) {
    std::vector<std::string> fields;
    size_t start = 0;
    while (true) {
        const size_t tab = line.find('\t', start);
        fields.push_back(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start));
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return fields;
}

bool parseCount(const std::string& text, long long max, long long& out) {
    if (text.empty() || text.size() > 12) return false;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
    }
    out = std::atoll(text.c_str());
    return out >= 0 && out <= max;
}

std::string stripEnd(std::string text) {
    while (!text.empty() && (text.back() == '\r' || text.back() == ' ')) text.pop_back();
    return text;
}

bool safeSegment(const std::string& segment) {
    if (segment.empty() || segment.size() > 64) return false;
    for (char c : segment) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok) return false;
    }
    return true;
}

}  // namespace

std::string tidySoundName(const std::string& raw) {
    std::string name;
    for (char c : raw) {
        if (c == '_' || c == '-') c = ' ';
        name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

bool isSafeLibraryPath(const std::string& path) {
    // sounds/<category>/<name>.wav and nothing more.
    const std::string prefix = "sounds/";
    const std::string suffix = ".wav";
    if (path.size() <= prefix.size() + suffix.size() || path.size() > 160) return false;
    if (path.compare(0, prefix.size(), prefix) != 0) return false;
    if (path.compare(path.size() - suffix.size(), suffix.size(), suffix) != 0) return false;
    const std::string middle = path.substr(prefix.size(), path.size() - prefix.size() - suffix.size());
    const size_t slash = middle.find('/');
    if (slash == std::string::npos || middle.find('/', slash + 1) != std::string::npos) return false;
    return safeSegment(middle.substr(0, slash)) && safeSegment(middle.substr(slash + 1));
}

bool parseLibraryIndex(const std::string& text, std::vector<LibrarySound>& out, std::string* error) {
    out.clear();
    std::istringstream lines(text);
    std::string line;
    if (!std::getline(lines, line) || stripEnd(line).rfind("switch-it-up sounds ", 0) != 0) {
        if (error) *error = "not a sound index";
        return false;
    }
    while (std::getline(lines, line)) {
        line = stripEnd(line);
        const std::vector<std::string> fields = splitTabs(line);
        if (fields.size() < 4 || fields[0] != "sound") continue;
        LibrarySound sound;
        sound.path = fields[1];
        if (!isSafeLibraryPath(sound.path)) continue;
        long long bytes = 0, millis = 0;
        if (!parseCount(fields[2], static_cast<long long>(kMaxLibrarySoundBytes), bytes) || bytes < 44) continue;
        if (!parseCount(fields[3], 10 * 60 * 1000, millis)) continue;
        sound.bytes = static_cast<size_t>(bytes);
        sound.millis = static_cast<int>(millis);
        if (fields.size() > 4) sound.author = fields[4].substr(0, 60);
        if (fields.size() > 5) sound.license = fields[5].substr(0, 20);

        const size_t first = sound.path.find('/') + 1;
        const size_t second = sound.path.find('/', first);
        sound.category = sound.path.substr(first, second - first);
        const std::string file = sound.path.substr(second + 1);
        sound.name = tidySoundName(file.substr(0, file.size() - 4));

        // The same path twice: keep the first.
        const bool seen = std::any_of(out.begin(), out.end(),
                                      [&sound](const LibrarySound& other) { return other.path == sound.path; });
        if (!seen) out.push_back(sound);
    }
    return true;
}

std::vector<std::string> libraryCategories(const std::vector<LibrarySound>& sounds) {
    std::vector<std::string> categories;
    for (const LibrarySound& sound : sounds) {
        if (std::find(categories.begin(), categories.end(), sound.category) == categories.end()) {
            categories.push_back(sound.category);
        }
    }
    std::sort(categories.begin(), categories.end(), [](const std::string& a, const std::string& b) {
        const int rankA = categoryRank(a), rankB = categoryRank(b);
        return rankA != rankB ? rankA < rankB : a < b;
    });
    return categories;
}

SoundTag tagForCategory(const std::string& category) {
    if (category == "kicks") return SoundTag::Kick;
    if (category == "snares" || category == "claps") return SoundTag::Snare;
    if (category == "hats" || category == "cymbals") return SoundTag::Hat;
    if (category == "percussion" || category == "toms") return SoundTag::Perc;
    if (category == "bass" || category == "tones" || category == "ambient") return SoundTag::Tone;
    if (category == "voices" || category == "fx") return SoundTag::Voice;
    return SoundTag::User;
}

bool isSafeCardName(const std::string& path) {
    // One folder is allowed, a song's: lowercase letters, digits, spaces and dashes, as songs are named.
    std::string name = path;
    const size_t slash = path.find('/');
    if (slash != std::string::npos) {
        const std::string folder = path.substr(0, slash);
        if (folder.empty() || folder.size() > 32 || folder.front() == ' ' || folder.back() == ' ') return false;
        for (const char c : folder) {
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-')) return false;
        }
        name = path.substr(slash + 1);
    }
    if (name.size() < 5 || name.size() > 200 || name[0] == '.' || name[0] == ' ') return false;
    for (char c : name) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || c == '/' || c == '\\' || c == ':') return false;
    }
    std::string ending = name.substr(name.size() - 4);
    for (char& c : ending) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ending == ".wav";
}

std::string serializePadSources(const PadSources& sources) {
    std::string text = "switch-it-up pad sounds 1\n";
    for (int pad = 0; pad < kNumPads; ++pad) {
        const PadSource& source = sources[static_cast<size_t>(pad)];
        const std::string prefix = "pad " + std::to_string(pad + 1) + " ";
        switch (source.kind) {
            case PadSourceKind::Default: break;
            case PadSourceKind::Library: text += prefix + "library " + source.path + "\n"; break;
            case PadSourceKind::Card: text += prefix + "card " + source.path + "\n"; break;
            case PadSourceKind::Kit:
                text += prefix + "kit " + std::to_string(source.kit) + " " + std::to_string(source.sound) + "\n";
                break;
        }
    }
    return text;
}

bool parsePadSources(const std::string& text, PadSources& out) {
    out = PadSources{};
    std::istringstream lines(text);
    std::string line;
    if (!std::getline(lines, line) || stripEnd(line).rfind("switch-it-up pad sounds ", 0) != 0) return false;
    while (std::getline(lines, line)) {
        line = stripEnd(line);
        std::istringstream words(line);
        std::string keyword, kind;
        long long pad = 0;
        std::string padText;
        if (!(words >> keyword >> padText >> kind) || keyword != "pad") continue;
        if (!parseCount(padText, kNumPads, pad) || pad < 1) continue;
        PadSource source;
        if (kind == "library") {
            words >> source.path;
            if (!isSafeLibraryPath(source.path)) continue;
            source.kind = PadSourceKind::Library;
        } else if (kind == "card") {
            std::string rest;
            std::getline(words, rest);
            const size_t start = rest.find_first_not_of(' ');
            source.path = start == std::string::npos ? std::string() : rest.substr(start);
            if (!isSafeCardName(source.path)) continue;
            source.kind = PadSourceKind::Card;
        } else if (kind == "kit") {
            std::string kitText, soundText;
            long long kit = 0, sound = 0;
            if (!(words >> kitText >> soundText)) continue;
            if (!parseCount(kitText, 1, kit) || !parseCount(soundText, kPadsPerBank - 1, sound)) continue;
            source.kind = PadSourceKind::Kit;
            source.kit = static_cast<int>(kit);
            source.sound = static_cast<int>(sound);
        } else {
            continue;
        }
        out[static_cast<size_t>(pad - 1)] = source;
    }
    return true;
}

}  // namespace siu
