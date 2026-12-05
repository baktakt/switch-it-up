// A small log for finding out what happened on a console, where nobody sees
// stderr. Lines go to stderr and, once a file is set, to that file as well.
//
// Every line is written and the file closed again at once, so the log is
// complete even when the app dies right after. That makes it slow: log events,
// not frames, and only from the main thread.
#pragma once

#include <string>

namespace siu {

// Starts a fresh log file. Without this call, lines only go to stderr.
void logToFile(const std::string& path);

// Works like printf. The time since the app started and a newline are added.
#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
void logLine(const char* format, ...);

}  // namespace siu
