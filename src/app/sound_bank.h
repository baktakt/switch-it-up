// Owns every sound the pads can play and knows what is on each pad.
//
// Banks A and B hold the two built-in kits. Banks C and D are filled with the
// first 32 WAV files found in the user's samples folder, in alphabetical
// order. Files are decoded on a worker thread so the app starts instantly.
//
// Any pad can also be given another sound with the sound browser. Those
// choices win over the defaults above and are kept in pad-sounds.txt.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/config.h"
#include "core/engine.h"
#include "core/kits.h"
#include "core/library.h"

namespace siu {

struct PadInfo {
    std::string name;
    SoundTag tag = SoundTag::None;
    bool filled = false;
};

class SoundBank {
public:
    SoundBank() = default;
    ~SoundBank();
    SoundBank(const SoundBank&) = delete;
    SoundBank& operator=(const SoundBank&) = delete;

    // Synthesizes the built-in kits and puts them on banks A and B.
    void buildKits(Engine& engine);

    // Starts decoding the WAV files of a folder in the background.
    void loadUserSamples(const std::string& directory, size_t memoryBudgetBytes);

    // Call once per frame on the UI thread. Hands decoded samples to the engine
    // and returns how many arrived.
    int poll(Engine& engine);

    bool loading() const { return loading_.load(); }
    bool outOfMemory() const { return outOfMemory_.load(); }
    int userSampleCount() const { return static_cast<int>(userSamples_.size()); }

    const PadInfo& pad(int index) const { return pads_[static_cast<size_t>(index)]; }
    const char* bankName(int bank) const;

    // ---- Sounds chosen in the browser ---------------------------------------
    const Kit& kit(int index) const { return index == 0 ? blob_ : bolt_; }

    // Takes ownership of a loaded sample, keeps it until the app closes (the
    // engine may still be playing it) and remembers it under `key`.
    const Sample* keepSample(const std::string& key, std::unique_ptr<Sample> sample);
    const Sample* sampleFor(const std::string& key) const;
    static std::string sourceKey(const PadSource& source);
    // True when another sample of this size still fits into memory.
    bool roomFor(size_t bytes) const { return extraBytes_ + bytes <= extraBudget_; }
    void setExtraBudget(size_t bytes) { extraBudget_ = bytes; }

    // True when the sound of a source can go on a pad right now: kit sounds
    // always, library and card sounds once they went through keepSample().
    bool ready(const PadSource& source) const;

    // Puts the sound of a source on a pad. Kit sounds bring the pan and choke
    // group they were made with, everything else sits in the middle, and hats
    // from the library cut each other off like a real hi-hat. The pad's level
    // and pitch stay as they are. Returns false when the sound is not ready.
    bool applySource(Engine& engine, int pad, const PadSource& source);

    // Everything about what a pad plays, to put it back after trying other sounds.
    struct PadSnapshot {
        int pad = 0;
        const Sample* sample = nullptr;
        PadInfo info;
        float pan = 0.0f;
        uint8_t chokeGroup = 0;
        bool chosen = false;
        PadSource source;
    };
    PadSnapshot snapshot(const Engine& engine, int pad) const;
    void restore(Engine& engine, const PadSnapshot& snapshot);

    // What the player chose for each pad (Default where they chose nothing),
    // as it is written to pad-sounds.txt. Trying a sound does not change it.
    PadSources& sources() { return sources_; }
    const PadSources& sources() const { return sources_; }

    // The choke group shared by all hats that come from the library.
    static constexpr uint8_t kLibraryHatChoke = 3;

    static constexpr int kFirstUserBank = 2;
    static constexpr int kMaxUserSamples = (kNumBanks - kFirstUserBank) * kPadsPerBank;

private:
    void loaderMain(std::string directory, size_t memoryBudgetBytes);

    Kit blob_, bolt_;
    std::array<PadInfo, kNumPads> pads_;
    std::vector<std::unique_ptr<Sample>> userSamples_;
    std::vector<std::string> userFiles_;   // the file name of each user sample, in the same order
    std::array<bool, kNumPads> chosen_{};  // the browser put a sound here: the loader leaves it alone
    std::vector<std::pair<std::string, std::unique_ptr<Sample>>> extras_;
    size_t extraBytes_ = 0;
    size_t extraBudget_ = 64u * 1024 * 1024;
    PadSources sources_;

    std::thread loader_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Sample>> arrived_;  // guarded by mutex_
    std::vector<std::string> arrivedFiles_;         // guarded by mutex_
    std::atomic<bool> loading_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<bool> outOfMemory_{false};
};

}  // namespace siu
