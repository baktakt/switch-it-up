// Notices when the sound card does not get its audio in time.
//
// A sound card plays kSampleRate frames every second and asks the app for
// exactly that many. When a buffer arrives too late the card plays nothing
// for a moment: the sound breaks up, and over a few seconds the card has
// asked for fewer frames than the clock says it should have. That shortfall
// is what this watches. It needs nothing from the device itself, so it works
// the same on a console and on a computer.
//
// The card asks for a whole buffer at a time, so what counts is when it
// asked: the audio thread notes the time of every request, and the frames
// asked for between two such moments are compared with the time between them.
#pragma once

#include <cstdint>

namespace siu {

class AudioHealth {
public:
    // Time is measured in windows of this length.
    static constexpr double kWindowSeconds = 2.0;
    // A window in which the card took less than this share of real time counts
    // as breaking up. Real cards are within a fraction of a percent of 1.
    static constexpr double kShortShare = 0.985;
    // This many such windows in a row and update() says so.
    static constexpr int kWindowsToReact = 3;
    // update() is meant to be called every frame. When it was not called for
    // this long, the caller stood still (the console slept, a file took long
    // to load) and the window it interrupted says nothing about the card.
    static constexpr double kLongestPause = 0.5;

    // Call often, always from the same thread. `framesBefore` is how many
    // frames the card had asked for before its latest request, `askedAt` the
    // time of that request and `now` the time of this call, all in seconds on
    // the same clock. Returns true once the sound has been breaking up for
    // kWindowsToReact windows in a row, then starts counting again.
    bool update(uint64_t framesBefore, double askedAt, double now);

    // Starts over, for example after the sound card was opened again.
    void reset();

    // What the windows so far showed: the share of real time the card took,
    // 1 for a healthy card. Both are 1 until the first window is complete.
    double latestShare() const { return latestShare_; }
    double lowestShare() const { return lowestShare_; }
    int windows() const { return windows_; }
    int shortWindows() const { return shortWindows_; }

private:
    void startWindow(uint64_t framesBefore, double askedAt);

    bool started_ = false;
    bool settled_ = false;  // the first window covers the start of the card and is not judged
    uint64_t windowFrames_ = 0;
    double windowStart_ = 0.0;
    double lastCall_ = 0.0;
    int shortInARow_ = 0;
    int windows_ = 0;
    int shortWindows_ = 0;
    double latestShare_ = 1.0;
    double lowestShare_ = 1.0;
};

// The buffer sizes the app may ask a sound card for, in frames: powers of two
// from kMinAudioBuffer to kMaxAudioBuffer.
constexpr int kMinAudioBuffer = 256;
constexpr int kMaxAudioBuffer = 4096;
bool validAudioBuffer(int frames);

}  // namespace siu
