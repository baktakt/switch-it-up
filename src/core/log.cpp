#include "core/log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>

namespace siu {
namespace {

std::string logPath;
const std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();

}  // namespace

void logToFile(const std::string& path) {
    logPath = path;
    if (std::FILE* file = std::fopen(logPath.c_str(), "w")) {
        std::fclose(file);
    } else {
        logPath.clear();  // cannot write there: stderr only
    }
}

void logLine(const char* format, ...) {
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(message, sizeof message, format, arguments);
    va_end(arguments);

    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    std::fprintf(stderr, "[%8.3f] %s\n", seconds, message);
    if (logPath.empty()) return;
    if (std::FILE* file = std::fopen(logPath.c_str(), "a")) {
        std::fprintf(file, "[%8.3f] %s\n", seconds, message);
        std::fclose(file);
    }
}

}  // namespace siu
