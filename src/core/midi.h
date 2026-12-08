// Export of the beat as a Standard MIDI File (type 1), the one format every
// music program reads. It carries the notes, not the sounds: open it in a DAW
// and put your own instruments on the tracks.
//
// The patterns that have notes are played one after the other, one bar each,
// in their order. Every pad with notes gets a track named after its sound.
// Drums go to channel 10 with General MIDI drum notes; tonal pads go to
// channels of their own with the note they play, so a bass line comes out as
// a bass line.
#pragma once

#include <array>
#include <string>

#include "core/engine.h"
#include "core/kits.h"

namespace siu {

struct MidiPad {
    std::string name;  // the track name
    int channel = 9;   // 0..15, 9 is the drum channel
    int note = 60;     // the note the pad plays at pitch 0
};

using MidiPads = std::array<MidiPad, kNumPads>;

// A good guess for a pad: kit sounds by their name, everything else by its tag.
MidiPad midiPadFor(const std::string& name, SoundTag tag);

// The bytes of the file. `title` names the song in the first track.
std::string buildMidi(const Engine& engine, const MidiPads& pads, const std::string& title);
bool exportMidi(const Engine& engine, const MidiPads& pads, const std::string& title, const std::string& path);

}  // namespace siu
