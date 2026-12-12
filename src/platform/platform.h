// Everything that differs between the Switch and a desktop computer.
// One of platform_switch.cpp or platform_desktop.cpp is compiled in.
#pragma once

#include <cstdint>
#include <string>

#include <SDL.h>

#include "app/input.h"
#include "app/quick_pads.h"

namespace siu {
namespace platform {

// Called once before and after SDL is used.
void init();
void shutdown();

// False when init() found that drawing with the graphics card does not work
// on this machine. The app then draws in software and does not even try.
bool acceleratedDrawing();

// Desktop: follows keyboard, mouse and game controller events. Switch: unused.
void handleEvent(const SDL_Event& event);

// Fills in the buttons, sticks, touches and motion sensors for this frame.
void readInput(RawInput& input);

// Makes a controller buzz for a moment, the way a plucked string is felt in
// the finger. `hand` is 0 for the left one and 1 for the right, `strength`
// 0..1 and `hertz` the pitch of the buzz. It dies away by itself.
void buzz(int hand, float strength, float hertz);

// Where projects and user samples live. Ends with a slash.
std::string dataDirectory();

// True when the app has little memory to work with (Switch applet mode).
bool limitedMemory();

// Tells the system that music is playing so the screen does not dim.
void setPlaybackActive(bool active);

// How many frames the sound card should ask for at a time: the smallest
// buffer this device plays without gaps.
int audioBufferFrames();

// Called once on the audio thread, before it renders for the first time.
void audioThreadStarted();

// --- Sound without SDL in between -------------------------------------------
//
// The Switch plays sound in pieces of kDirectAudioPieceFrames frames, one per
// tick of its audio renderer, 200 times a second. Handing the renderer those
// pieces directly makes a hit sound sooner than SDL's audio driver can, which
// waits for news about every buffer before it fetches the next. How many
// pieces to hand over and when is decided in core/audio_feed.h. The thread
// that does it belongs to AudioOutput. What is here is the device itself.

constexpr int kDirectAudioPieceFrames = 240;

// Sets the sound system up to be fed directly. False when this device has no
// such way, or when it could not be set up: `problem` then says why, and is
// empty for a device that simply has none. SDL's audio device must be closed.
bool directAudioOpen(std::string& problem);
void directAudioClose();

// The rest is for the one thread that feeds, between open and close.

// Waits for the next tick of the sound system, for `milliseconds` at most.
// False when none came in that time.
bool directAudioWait(int milliseconds);

// One exchange with the sound system. It is told about the pieces queued
// since the exchange before, and tells how many pieces it has played so far.
// `room` is how many pieces can be queued now. False when it refused.
bool directAudioUpdate(uint32_t& played, int& room);

// The memory of the piece that would be queued next: stereo, 16 bits,
// kDirectAudioPieceFrames frames. Null when there is no room for one.
int16_t* directAudioPiece();

// Queues the piece that was just filled in. The next update hands it over.
bool directAudioQueue();

// --- Buttons and touches for the thread that feeds the sound -----------------
//
// readInput() is for the UI thread, once per picture. Where sound is fed
// directly, the thread that feeds it can look at the buttons and the touch
// screen as well, at every tick, so that a hit on a pad does not wait for the
// picture. app/quick_pads.h says who looks when.

// True where readQuickInput() works.
bool quickInputAvailable();

// The buttons and the touches as they are right now, the same ones that
// readInput() reports. It does not wait, allocate or log: it is for the
// feeding thread, between directAudioOpen() and directAudioClose().
void readQuickInput(QuickSample& sample);

// Asks the player for one line of text: the system keyboard on the Switch.
// Blocks until they are done. False when they cancelled, or where there is no
// keyboard to ask with. `maxLength` counts characters.
bool textInput(const char* guide, const std::string& initial, int maxLength, std::string& out);

const char* name();

}  // namespace platform
}  // namespace siu
