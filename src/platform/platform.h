// Everything that differs between the Switch and a desktop computer.
// One of platform_switch.cpp or platform_desktop.cpp is compiled in.
#pragma once

#include <string>

#include <SDL.h>

#include "app/input.h"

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

// Fills in the buttons, sticks and touches for this frame.
void readInput(RawInput& input);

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

const char* name();

}  // namespace platform
}  // namespace siu
