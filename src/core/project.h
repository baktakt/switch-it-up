// Saving and loading a project: tempo, swing, all pattern data, the
// settings of the ambient machine, of sway and of the mixer.
//
// The file is plain text so it can be read, diffed and fixed by hand:
//
//     switch-it-up project 1
//     tempo 96
//     swing 0.56
//     pattern 1
//     drift key 9           <- settings of the ambient machine, one per line
//     sway echo 4           <- settings of the instrument for two hands, one per line
//     mix drums 8           <- mixer faders: drums, drift, sway, click and main, 0..10
//     mix pad 3 6           <- a pad's own fader, only written when it is not 8
//     step 1 1 1 120 0      <- pattern, pad, step, velocity, pitch (all counted from 1)
#pragma once

#include <string>

#include "core/engine.h"

namespace siu {

std::string serializeProject(const Engine& engine);
bool parseProject(Engine& engine, const std::string& text, std::string* error = nullptr);

bool saveProject(const Engine& engine, const std::string& path, std::string* error = nullptr);
bool loadProject(Engine& engine, const std::string& path, std::string* error = nullptr);

// Fills an empty project with a short beat so a first press of play makes music.
void loadDemoProject(Engine& engine);

}  // namespace siu
