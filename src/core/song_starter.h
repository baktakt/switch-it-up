// The song starter: a sentence like "a jazzy drum and bass track" goes to
// Claude, and a first beat comes back that the app loads into the pads and the
// sequencer. Tempo, swing, key and scale, two patterns of drums, bass, chords
// and a lead, and sounds from the free sound library for the drums.
//
// This file builds the request and reads the answer. It does no networking:
// the app sends the request with http.h on a worker thread. The answer is
// constrained to a JSON schema (structured outputs), so it can be read
// without guessing.
//
// The beat is written for the built-in kits, so it plays at once and on any
// console. Every part has a fixed pad:
//
//     kick 1, hat 2, perc 3, snare 5, clap 6, open hat 7, rim 8, shaker 10,
//     crash 16, bass 13, lead 14 (bank a), chord low, mid and high on the
//     notes of bank b (pads 29, 30 and 31)
#pragma once

#include <string>
#include <vector>

#include "core/engine.h"
#include "core/library.h"

namespace siu {

constexpr const char* kClaudeMessagesUrl = "https://api.anthropic.com/v1/messages";
constexpr const char* kClaudeApiVersion = "2026-10-21";
constexpr const char* kSpliceMcpUrl = "https://mcp.splice.com/mcp";

struct StarterHit {
    int pattern = 0;  // 0 or 1
    int pad = 0;
    int step = 0;
    Step value;
};

// A sound of the library for a drum pad.
struct StarterSound {
    int pad = 0;
    std::string path;  // the index path, "sounds/kicks/808.wav"
};

// A sample Claude found on Splice. It cannot be downloaded to the console:
// it is shown as an idea, with a link to open on a computer.
struct SpliceIdea {
    std::string part;  // "kick", "bass", ...
    std::string name;
    std::string url;
};

struct StarterPlan {
    std::string name;     // a short name for the song
    std::string summary;  // one sentence about what was made
    float tempo = 120.0f;
    float swing = 0.5f;
    int key = 0;    // 0 is c, 11 is b
    int scale = 1;  // an index into drift's scales
    bool drone = false;
    std::vector<StarterHit> hits;
    std::vector<StarterSound> sounds;
    std::vector<SpliceIdea> splice;
};

struct StarterRequest {
    std::string prompt;  // what the player typed
    std::string model;
    std::vector<LibrarySound> library;  // the sound library's list, may be empty
    std::string spliceToken;            // empty: no Splice
};

// The pads the song starter writes to. It puts their built-in sound back,
// or a library sound from the plan, so every part sounds as it was written.
std::vector<int> starterPads();

// The headers and the body of the Messages API request. The key goes in a
// header of its own and is never part of the body.
std::vector<std::string> starterHeaders(const std::string& apiKey, bool splice);
std::string starterRequestBody(const StarterRequest& request);

// Reads the API's answer. Returns false with a short reason the player can
// read: the API's own error, a refusal, or an answer that is not a plan.
bool parseStarterResponse(const std::string& body, int httpStatus, StarterPlan& plan, std::string& error);

// ---------------------------------------------------------------------------
// Your own samples for the parts, for example from Splice
//
// A WAV file in the samples folder named after a part ("kick.wav",
// "open hat.wav", "bass.wav") goes on that part's pad. Tonal samples should
// be one note rooted on C: the sequencer plays the melody by pitching it.
// "chord.wav" goes on all three chord pads.
// ---------------------------------------------------------------------------

struct PartSample {
    int pad = 0;
    std::string file;   // the name in the samples folder
    int transpose = 0;  // semitones to add to the pad's steps, so a sample rooted on C plays the written notes
};

// The part a file in the samples folder is named after, or empty.
std::string partForSampleFile(const std::string& fileName);
// Which of these files go on which pads. A file may sit in a song's folder
// ("night bus/kick.wav"). When two files name the same part, the first wins.
std::vector<PartSample> matchPartSamples(const std::vector<std::string>& fileNames);

// The parts the beat uses: the song starter's pads that have notes.
std::vector<std::string> partsInUse(const Engine& engine);

// A request to paste into an AI assistant: what the song is, which samples to
// look for on Splice, and the file names to save them as. Plain text.
std::string samplePrompt(const Engine& engine, const std::string& songName, const std::string& prompt);
// The same with a heading and how to use it, for songs/<name>.brief.md.
// `folder` is where the samples go on the card, as the player sees it.
std::string sampleBrief(const Engine& engine, const std::string& songName, const std::string& prompt,
                        const std::string& folder);

// Puts the plan into the engine: tempo, swing, the drone's key and scale and
// patterns 1 and 2. Every other pattern is cleared. Sounds are up to the app.
void applyStarterPlan(Engine& engine, const StarterPlan& plan);

}  // namespace siu
