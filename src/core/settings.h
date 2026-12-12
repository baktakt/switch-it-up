// What belongs to the player and their device, kept apart from the beat: the
// mascot they picked, the sound buffer this device turned out to need, and
// how the motion sensors of the controllers are used.
//
// The file is plain text, like the project:
//
//     switch-it-up settings 1
//     pet dog
//     audio-buffer 2048
//     audio-output buffered
//     quick-pads off
//     motion flip-lean
//     rumble off
//
// Lines the app does not know are skipped, so an older version can read the
// file of a newer one.
#pragma once

#include <string>

namespace siu {

// The mascot in the corner. Unset means the player has not been asked yet.
enum class Pet { Unset, Dog, Cat, Boombox };

// How tilting a controller plays. On is how it should be. The three others
// turn a direction around, for a controller that reports it the other way.
enum class MotionMode { Off, On, FlipLean, FlipRaise, FlipBoth };
constexpr int kNumMotionModes = 5;

struct Settings {
    Pet pet = Pet::Unset;
    MotionMode motion = MotionMode::On;
    bool rumble = true;  // a plucked note can be felt in the hand that plucked it
    // Frames per buffer for the sound card. The app writes this when the
    // usual size broke up on this device. 0 means the usual size.
    int audioBuffer = 0;
    // True for "audio-output buffered": the player wants sound to go through
    // SDL's buffers even where the device can be fed directly. The app never
    // writes this on its own. It is the way out for a console on which the
    // direct way plays badly and does not notice.
    bool audioBuffered = false;
    // False for "quick-pads off": where sound is fed directly, the thread
    // that feeds it also reads the pads, so a hit does not wait for the next
    // picture (see app/quick_pads.h). With this line the app reads them once
    // per picture again, as it does everywhere else. The app never writes it
    // on its own either: it is there to compare, and in case of trouble.
    bool quickPads = true;
};

// "dog", "cat" or "neither", the words used in the file and on screen. Empty for Unset.
const char* petName(Pet pet);
// "off", "on", "flip-lean", "flip-raise" or "flip-both", the words used in the file.
const char* motionModeName(MotionMode mode);

std::string serializeSettings(const Settings& settings);
// Returns false when the text is not a settings file. Values it cannot read keep their default.
bool parseSettings(Settings& settings, const std::string& text);

bool saveSettings(const Settings& settings, const std::string& path);
bool loadSettings(Settings& settings, const std::string& path);

}  // namespace siu
