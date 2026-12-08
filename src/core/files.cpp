#include "core/files.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#endif

namespace siu {
namespace {

bool isDirectory(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && (info.st_mode & S_IFMT) == S_IFDIR;
}

void makeOneDirectory(const std::string& path) {
#ifdef _WIN32
    _mkdir(path.c_str());
#else
    mkdir(path.c_str(), 0777);
#endif
}

std::string lowered(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

}  // namespace

bool makeDirectories(const std::string& path) {
    if (path.empty()) return false;
    for (size_t i = 1; i < path.size(); ++i) {
        if (path[i] != '/') continue;
        const std::string parent = path.substr(0, i);
        // Skip device roots such as "sdmc:" and doubled slashes.
        if (parent.empty() || parent.back() == ':' || parent.back() == '/') continue;
        makeOneDirectory(parent);
    }
    makeOneDirectory(path);
    return isDirectory(path);
}

bool fileExists(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && (info.st_mode & S_IFMT) == S_IFREG;
}

bool readTextFile(const std::string& path, std::string& out) {
    std::FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    out.clear();
    char chunk[4096];
    size_t count;
    while ((count = std::fread(chunk, 1, sizeof chunk, file)) > 0) out.append(chunk, count);
    const bool ok = std::ferror(file) == 0;
    std::fclose(file);
    return ok;
}

bool writeTextFile(const std::string& path, const std::string& contents) {
    const std::string temporary = path + ".tmp";
    std::FILE* file = std::fopen(temporary.c_str(), "wb");
    if (!file) return false;
    const bool written = std::fwrite(contents.data(), 1, contents.size(), file) == contents.size();
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) {
        std::remove(temporary.c_str());
        return false;
    }
    std::remove(path.c_str());  // the SD card cannot rename onto an existing file
    return std::rename(temporary.c_str(), path.c_str()) == 0;
}

void recoverTextFile(const std::string& path) {
    const std::string temporary = path + ".tmp";
    // With the real file missing, a temporary file is a finished save that only lacks its name.
    if (!fileExists(path) && fileExists(temporary)) std::rename(temporary.c_str(), path.c_str());
}

std::vector<std::string> listWavFiles(const std::string& directory) { return listFiles(directory, ".wav"); }

std::vector<std::string> listFiles(const std::string& directory, const std::string& extension) {
    std::vector<std::string> files;
    const std::string wanted = lowered(extension);
    DIR* dir = opendir(directory.c_str());
    if (!dir) return files;

    while (const dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.size() <= wanted.size() || name[0] == '.') continue;  // also skips macOS "._" files
        if (lowered(name.substr(name.size() - wanted.size())) != wanted) continue;
        std::string path = directory;
        if (path.back() != '/') path += '/';
        files.push_back(path + name);
    }
    closedir(dir);

    std::sort(files.begin(), files.end(),
              [](const std::string& a, const std::string& b) { return lowered(a) < lowered(b); });
    return files;
}

int moveFolderContents(const std::string& from, const std::string& to, const std::string& keepExtension) {
    if (from.empty() || to.empty() || !isDirectory(from)) return 0;
    std::string source = from;
    if (source.back() != '/') source += '/';
    std::string target = to;
    if (target.back() != '/') target += '/';
    if (source == target || !makeDirectories(target.substr(0, target.size() - 1))) return 0;

    // Collect the names first: renaming while the folder is being read can skip entries on some cards.
    std::vector<std::string> names;
    DIR* dir = opendir(source.c_str());
    if (!dir) return 0;
    while (const dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        names.push_back(name);
    }
    closedir(dir);

    const std::string kept = lowered(keepExtension);
    int moved = 0;
    for (const std::string& name : names) {
        if (!kept.empty() && name.size() > kept.size() && lowered(name.substr(name.size() - kept.size())) == kept) {
            continue;
        }
        const std::string destination = target + name;
        struct stat info;
        if (stat(destination.c_str(), &info) == 0) continue;  // never overwrite
        if (std::rename((source + name).c_str(), destination.c_str()) == 0) ++moved;
    }

#ifdef _WIN32
    _rmdir(source.substr(0, source.size() - 1).c_str());
#else
    rmdir(source.substr(0, source.size() - 1).c_str());  // only succeeds when nothing was left behind
#endif
    return moved;
}

std::string fileStem(const std::string& path) {
    size_t start = path.find_last_of("/\\:");
    start = (start == std::string::npos) ? 0 : start + 1;
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || dot < start) dot = path.size();
    return path.substr(start, dot - start);
}

}  // namespace siu
