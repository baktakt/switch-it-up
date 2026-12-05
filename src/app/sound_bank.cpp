#include "app/sound_bank.h"

#include <cctype>

#include "core/files.h"
#include "core/wav.h"

namespace siu {
namespace {

// "Fat_Kick-01" becomes "fat kick 01": labels are lowercase everywhere.
std::string tidyName(const std::string& raw) {
    std::string name;
    for (char c : raw) {
        if (c == '_' || c == '-') c = ' ';
        name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

}  // namespace

SoundBank::~SoundBank() {
    cancel_.store(true);
    if (loader_.joinable()) loader_.join();
}

void SoundBank::buildKits(Engine& engine) {
    blob_ = buildBlobKit();
    bolt_ = buildBoltKit();
    const Kit* kits[2] = {&blob_, &bolt_};
    for (int bank = 0; bank < 2; ++bank) {
        assignKit(engine, bank, *kits[bank]);
        for (int i = 0; i < kPadsPerBank && i < static_cast<int>(kits[bank]->sounds.size()); ++i) {
            const KitSound& sound = kits[bank]->sounds[static_cast<size_t>(i)];
            PadInfo& info = pads_[static_cast<size_t>(bank * kPadsPerBank + i)];
            info.name = sound.sample.name;
            info.tag = sound.tag;
            info.filled = true;
        }
    }
}

void SoundBank::loadUserSamples(const std::string& directory, size_t memoryBudgetBytes) {
    if (loader_.joinable()) return;  // one scan per run
    loading_.store(true);
    loader_ = std::thread(&SoundBank::loaderMain, this, directory, memoryBudgetBytes);
}

void SoundBank::loaderMain(std::string directory, size_t memoryBudgetBytes) {
    size_t used = 0;
    int loaded = 0;
    for (const std::string& path : listWavFiles(directory)) {
        if (cancel_.load() || loaded >= kMaxUserSamples) break;
        auto sample = std::make_unique<Sample>();
        if (!loadWav(path, *sample)) continue;  // not a file we can read: skip it
        const size_t bytes = sample->data.size() * sizeof(float);
        if (used + bytes > memoryBudgetBytes) {
            outOfMemory_.store(true);
            break;
        }
        used += bytes;
        ++loaded;
        sample->name = tidyName(sample->name);
        std::lock_guard<std::mutex> lock(mutex_);
        arrived_.push_back(std::move(sample));
    }
    loading_.store(false);
}

int SoundBank::poll(Engine& engine) {
    std::vector<std::unique_ptr<Sample>> fresh;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fresh.swap(arrived_);
    }
    for (auto& sample : fresh) {
        const int pad = kFirstUserBank * kPadsPerBank + static_cast<int>(userSamples_.size());
        if (pad >= kNumPads) break;
        PadInfo& info = pads_[static_cast<size_t>(pad)];
        info.name = sample->name;
        info.tag = SoundTag::User;
        info.filled = true;
        userSamples_.push_back(std::move(sample));
        engine.setPadSample(pad, userSamples_.back().get());
    }
    return static_cast<int>(fresh.size());
}

const char* SoundBank::bankName(int bank) const {
    switch (bank) {
        case 0: return "blob kit";
        case 1: return "bolt kit";
        case 2: return "your samples 1";
        default: return "your samples 2";
    }
}

}  // namespace siu
