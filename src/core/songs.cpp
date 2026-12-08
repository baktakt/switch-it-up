#include "core/songs.h"

#include <sstream>

#include "core/files.h"
#include "core/project.h"

namespace siu {
namespace {

constexpr const char* kNamePrefix = "song name ";
constexpr const char* kPromptPrefix = "song prompt ";
constexpr size_t kMaxPromptLength = 400;

// One line of plain text: control characters become spaces.
std::string oneLine(const std::string& text, size_t maxLength) {
    std::string out;
    for (const char c : text) {
        if (out.size() >= maxLength) break;
        out += (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) ? ' ' : c;
    }
    return out;
}

bool startsWith(const std::string& text, const char* prefix) { return text.rfind(prefix, 0) == 0; }

}  // namespace

std::string tidySongName(const std::string& raw) {
    std::string out;
    bool space = false;
    for (const char original : raw) {
        char c = original;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (keep) {
            if (space && !out.empty()) out += ' ';
            space = false;
            out += c;
        } else {
            space = true;  // spaces, underscores and anything else become one space
        }
        if (out.size() >= static_cast<size_t>(kMaxSongNameLength)) break;
    }
    return out;
}

std::string serializeSong(const Engine& engine, const PadSources& sources, const SongInfo& info) {
    std::string text = serializeProject(engine);
    // The song lines go right after the header, so a person reading the file sees them first.
    const size_t afterHeader = text.find('\n') + 1;
    std::string songLines;
    if (!info.name.empty()) songLines += kNamePrefix + tidySongName(info.name) + "\n";
    if (!info.prompt.empty()) songLines += kPromptPrefix + oneLine(info.prompt, kMaxPromptLength) + "\n";
    text.insert(afterHeader, songLines);

    std::string padLines = serializePadSources(sources);
    padLines.erase(0, padLines.find('\n') + 1);  // the pad sounds header: the song has its own
    if (!padLines.empty()) text += "# pad <pad> library|card|kit ...: sounds chosen for the pads\n" + padLines;
    return text;
}

bool parseSong(Engine& engine, const std::string& text, PadSources& sources, SongInfo& info, std::string* error) {
    if (!parseProject(engine, text, error)) return false;
    info = SongInfo{};
    std::string padText = "switch-it-up pad sounds 1\n";
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (startsWith(line, kNamePrefix)) {
            info.name = tidySongName(line.substr(std::string(kNamePrefix).size()));
        } else if (startsWith(line, kPromptPrefix)) {
            info.prompt = oneLine(line.substr(std::string(kPromptPrefix).size()), kMaxPromptLength);
        } else if (startsWith(line, "pad ")) {
            padText += line + "\n";
        }
    }
    parsePadSources(padText, sources);  // cannot fail: the header is ours
    return true;
}

std::string songPath(const std::string& songsDir, const std::string& name) {
    return songsDir + tidySongName(name) + ".txt";
}

std::vector<std::string> listSongs(const std::string& songsDir) {
    std::vector<std::string> names;
    for (const std::string& path : listFiles(songsDir, ".txt")) {
        const std::string name = fileStem(path);
        if (!name.empty() && tidySongName(name) == name) names.push_back(name);  // skips files the app did not write
    }
    return names;
}

}  // namespace siu
