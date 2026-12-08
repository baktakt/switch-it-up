// Small file helpers that behave the same on the Switch SD card and on a desktop.
#pragma once

#include <string>
#include <vector>

namespace siu {

// Creates a directory and any missing parents. Returns true when it exists afterwards.
bool makeDirectories(const std::string& path);

bool fileExists(const std::string& path);
bool readTextFile(const std::string& path, std::string& out);

// Writes to a temporary file first so a crash or a full card never leaves half a file behind.
bool writeTextFile(const std::string& path, const std::string& contents);

// Finishes a writeTextFile that was cut off at its very last step, when the
// old file was already gone and the new one did not have its name yet. Call
// it before reading a file that writeTextFile wrote.
void recoverTextFile(const std::string& path);

// Full paths of the .wav files in a directory, sorted by name without regard to case.
std::vector<std::string> listWavFiles(const std::string& directory);

// Full paths of the files in a directory whose names end in `extension` (".txt"), sorted the same way.
std::vector<std::string> listFiles(const std::string& directory, const std::string& extension);

// Moves what is in the folder `from` into the folder `to`, which is made if
// it is missing. Anything that already has its name in `to` stays where it
// is, and so do files whose names end in `keepExtension` (".nro": the app
// itself may be running from there). An emptied `from` is removed. Returns
// how many files and folders were moved.
int moveFolderContents(const std::string& from, const std::string& to, const std::string& keepExtension);

// "some/dir/Fat Kick.WAV" becomes "Fat Kick".
std::string fileStem(const std::string& path);

}  // namespace siu
