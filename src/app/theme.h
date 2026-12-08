// The look of the app in one place: colours, sizes and where things sit.
//
// Design rules (see docs/DESIGN.md):
//  * flat colours, no gradients
//  * circles, rounded squares and thick lines
//  * every module owns one accent colour, shown on the frame of the screen
//  * touch targets of about 72 px, no text under 20 px
#pragma once

#include "app/geometry.h"
#include "core/kits.h"

namespace siu {

enum class Module { Pads, Sequencer, Drift, Sway, Mixer };

namespace theme {

constexpr float kScreenWidth = 1280.0f;
constexpr float kScreenHeight = 720.0f;

// Body and type
constexpr Color kPaper = rgb(0xF3EEE3);      // the off-white body
constexpr Color kPaperDim = rgb(0xEAE4D6);   // empty pads and quiet surfaces
constexpr Color kPutty = rgb(0xDED6C4);      // idle pads and step cells
constexpr Color kPuttyDark = rgb(0xC4BAA4);  // pad sides, downbeat cells
constexpr Color kInk = rgb(0x1C1B19);        // type and outlines
constexpr Color kInkSoft = rgb(0x6F6A60);    // secondary type
constexpr Color kWhite = rgb(0xFFFFFF);

// Accents
constexpr Color kTomato = rgb(0xFF5B3A);
constexpr Color kSky = rgb(0x2FA8F5);
constexpr Color kMustard = rgb(0xF2B822);
constexpr Color kMint = rgb(0x2FCF9A);
constexpr Color kViolet = rgb(0x8B5CF6);
constexpr Color kPink = rgb(0xFF7EB6);
constexpr Color kLime = rgb(0xA3D93A);

constexpr Color moduleColor(Module module) {
    switch (module) {
        case Module::Pads: return kTomato;
        case Module::Sequencer: return kSky;
        case Module::Drift: return kPink;
        case Module::Sway: return kLime;
        case Module::Mixer: return kMint;
    }
    return kTomato;
}

// The night pond of the drift screen
constexpr Color kNight = rgb(0x24223A);
constexpr Color kNightLine = rgb(0x3A3756);
constexpr Color kFirefly = rgb(0xFFE27A);
// The reeds of the sway screen stand in the same night.
constexpr Color kReed = rgb(0x5E7A4E);       // the stalks
constexpr Color kReedHead = rgb(0x8E8672);   // their heads, unless they carry the root of the chord
constexpr Color kMoon = rgb(0xF6EFD9);       // the moon that shows the chord
constexpr Color kNightType = rgb(0x8F8AA8);  // quiet type on the night

constexpr Color tagColor(SoundTag tag) {
    switch (tag) {
        case SoundTag::Kick: return kTomato;
        case SoundTag::Snare: return kSky;
        case SoundTag::Hat: return kMustard;
        case SoundTag::Perc: return kMint;
        case SoundTag::Tone: return kViolet;
        case SoundTag::Voice: return kPink;
        case SoundTag::User: return kInkSoft;
        case SoundTag::None: break;
    }
    return kPuttyDark;
}

// Frame and top bar
constexpr float kFrame = 12.0f;  // thickness of the coloured frame
constexpr float kFrameRadius = 30.0f;
constexpr float kMargin = 28.0f;  // left and right edge of the content
constexpr float kChipTop = 26.0f;
constexpr float kChipHeight = 68.0f;
constexpr float kContentTop = 106.0f;  // everything below the top bar starts here
constexpr float kContentBottom = 696.0f;

// Type sizes in pixels
constexpr int kTextSmall = 20;
constexpr int kTextBody = 24;
constexpr int kTextPad = 26;
constexpr int kTextTitle = 34;
constexpr int kNumberSmall = 20;
constexpr int kNumberBig = 30;

}  // namespace theme
}  // namespace siu
