// Compile-time limits shared by the engine and the UI.
#pragma once

namespace siu {

constexpr int kSampleRate = 48000;

constexpr int kNumBanks = 4;
constexpr int kPadsPerBank = 16;
constexpr int kNumPads = kNumBanks * kPadsPerBank;  // every pad is also a sequencer track

constexpr int kNumPatterns = 8;
constexpr int kNumSteps = 16;  // 16th notes, one bar of 4/4

constexpr int kMaxVoices = 16;   // sounding voices
constexpr int kSpareVoices = 8;  // extra slots so stolen voices can fade out instead of clicking

constexpr float kMinTempo = 40.0f;
constexpr float kMaxTempo = 240.0f;
constexpr float kDefaultTempo = 96.0f;

// Swing is the share of an 8th note taken by its first 16th: 0.5 is straight, 0.667 is a triplet feel.
constexpr float kMinSwing = 0.50f;
constexpr float kMaxSwing = 0.75f;

constexpr int kMaxStepPitch = 24;  // semitones up or down per step

// Mixer faders go from 0 (silent) to kMaxMixLevel. kUnityMixLevel plays a
// sound as it is, the two steps above it make it louder.
constexpr int kMaxMixLevel = 10;
constexpr int kUnityMixLevel = 8;

}  // namespace siu
