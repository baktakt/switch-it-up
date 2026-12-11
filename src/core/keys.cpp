#include "core/keys.h"

#include <sstream>

#include "core/files.h"

namespace siu {
namespace {

// The first line. Files written before the app was called Sway keep working.
constexpr const char* kHeaders[] = {"sway keys", "switch-it-up keys"};

bool startsWithHeader(const std::string& line) {
    for (const char* header : kHeaders) {
        if (line.compare(0, std::string(header).size(), header) == 0) return true;
    }
    return false;
}

std::string trimmed(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r");
    if (first == std::string::npos) return "";
    const size_t last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

// Keys and model names are plain printable words. Anything else is a typo.
bool plainWord(const std::string& text) {
    if (text.empty() || text.size() > 4096) return false;
    for (const char c : text) {
        if (c <= ' ' || c > '~') return false;
    }
    return true;
}

}  // namespace

bool parseKeys(Keys& keys, const std::string& text) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || !startsWithHeader(trimmed(line))) {
        return false;
    }
    while (std::getline(in, line)) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        const size_t space = line.find_first_of(" \t");
        if (space == std::string::npos) continue;
        const std::string name = line.substr(0, space);
        const std::string value = trimmed(line.substr(space + 1));
        if (!plainWord(value)) continue;
        if (name == "claude-key") keys.claudeKey = value;
        if (name == "claude-model") keys.claudeModel = value;
        if (name == "splice-token") keys.spliceToken = value;
    }
    return true;
}

bool loadKeys(Keys& keys, const std::string& path) {
    std::string text;
    if (!readTextFile(path, text)) return false;
    return parseKeys(keys, text);
}

}  // namespace siu
