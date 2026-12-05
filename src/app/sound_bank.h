// Owns every sound the pads can play and knows what is on each pad.
//
// Banks A and B hold the two built-in kits. Banks C and D are filled with the
// first 32 WAV files found in the user's samples folder, in alphabetical
// order. Files are decoded on a worker thread so the app starts instantly.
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

    static constexpr int kFirstUserBank = 2;
    static constexpr int kMaxUserSamples = (kNumBanks - kFirstUserBank) * kPadsPerBank;

private:
    void loaderMain(std::string directory, size_t memoryBudgetBytes);

    Kit blob_, bolt_;
    std::array<PadInfo, kNumPads> pads_;
    std::vector<std::unique_ptr<Sample>> userSamples_;

    std::thread loader_;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Sample>> arrived_;  // guarded by mutex_
    std::atomic<bool> loading_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<bool> outOfMemory_{false};
};

}  // namespace siu
