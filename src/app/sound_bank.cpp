#include "app/sound_bank.h"

#include "core/files.h"
#include "core/wav.h"

namespace siu {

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
        sample->name = tidySoundName(sample->name);
        std::lock_guard<std::mutex> lock(mutex_);
        arrived_.push_back(std::move(sample));
        arrivedFiles_.push_back(path.substr(path.find_last_of('/') + 1));
    }
    loading_.store(false);
}

int SoundBank::poll(Engine& engine) {
    std::vector<std::unique_ptr<Sample>> fresh;
    std::vector<std::string> files;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        fresh.swap(arrived_);
        files.swap(arrivedFiles_);
    }
    for (size_t i = 0; i < fresh.size(); ++i) {
        std::unique_ptr<Sample>& sample = fresh[i];
        const int pad = kFirstUserBank * kPadsPerBank + static_cast<int>(userSamples_.size());
        if (pad >= kNumPads) break;
        userSamples_.push_back(std::move(sample));
        userFiles_.push_back(files[i]);
        if (chosen_[static_cast<size_t>(pad)]) continue;  // the player put another sound here
        PadInfo& info = pads_[static_cast<size_t>(pad)];
        info.name = userSamples_.back()->name;
        info.tag = SoundTag::User;
        info.filled = true;
        engine.setPadSample(pad, userSamples_.back().get());
    }
    return static_cast<int>(fresh.size());
}

bool SoundBank::ready(const PadSource& source) const {
    if (source.kind == PadSourceKind::Kit) {
        return source.kit >= 0 && source.kit < 2 && source.sound >= 0 &&
               source.sound < static_cast<int>(kit(source.kit).sounds.size());
    }
    if (source.kind == PadSourceKind::Library || source.kind == PadSourceKind::Card) {
        return sampleFor(sourceKey(source)) != nullptr;
    }
    return false;
}

bool SoundBank::applySource(Engine& engine, int pad, const PadSource& source) {
    if (pad < 0 || pad >= kNumPads || !ready(source)) return false;
    const Sample* sample = nullptr;
    PadInfo info;
    float pan = 0.0f;
    uint8_t chokeGroup = 0;
    if (source.kind == PadSourceKind::Kit) {
        const KitSound& sound = kit(source.kit).sounds[static_cast<size_t>(source.sound)];
        sample = &sound.sample;
        info.tag = sound.tag;
        pan = sound.pan;
        chokeGroup = sound.chokeGroup;
    } else {
        sample = sampleFor(sourceKey(source));
        info.tag = SoundTag::User;
        if (source.kind == PadSourceKind::Library) {
            // "sounds/hats/zap.wav": the folder says what kind of sound it is.
            const size_t first = source.path.find('/') + 1;
            const std::string category = source.path.substr(first, source.path.find('/', first) - first);
            info.tag = tagForCategory(category);
            if (category == "hats") chokeGroup = kLibraryHatChoke;
        }
    }
    info.name = sample->name;
    info.filled = true;
    pads_[static_cast<size_t>(pad)] = info;
    chosen_[static_cast<size_t>(pad)] = true;
    engine.setPadSample(pad, sample);
    engine.setPadPan(pad, pan);
    engine.setPadChokeGroup(pad, chokeGroup);
    return true;
}

SoundBank::PadSnapshot SoundBank::snapshot(const Engine& engine, int pad) const {
    PadSnapshot shot;
    shot.pad = pad;
    shot.sample = engine.padSample(pad);
    shot.info = pads_[static_cast<size_t>(pad)];
    shot.pan = engine.padPan(pad);
    shot.chokeGroup = engine.padChokeGroup(pad);
    shot.chosen = chosen_[static_cast<size_t>(pad)];
    shot.source = sources_[static_cast<size_t>(pad)];
    return shot;
}

void SoundBank::restore(Engine& engine, const PadSnapshot& shot) {
    if (shot.pad < 0 || shot.pad >= kNumPads) return;
    const size_t index = static_cast<size_t>(shot.pad);
    pads_[index] = shot.info;
    chosen_[index] = shot.chosen;
    sources_[index] = shot.source;
    engine.setPadSample(shot.pad, shot.sample);
    engine.setPadPan(shot.pad, shot.pan);
    engine.setPadChokeGroup(shot.pad, shot.chokeGroup);
}

const Sample* SoundBank::keepSample(const std::string& key, std::unique_ptr<Sample> sample) {
    if (const Sample* existing = sampleFor(key)) return existing;
    extraBytes_ += sample->data.size() * sizeof(float);
    extras_.emplace_back(key, std::move(sample));
    return extras_.back().second.get();
}

const Sample* SoundBank::sampleFor(const std::string& key) const {
    for (const auto& entry : extras_) {
        if (entry.first == key) return entry.second.get();
    }
    // A file from the samples folder may already be in memory for banks C and D.
    if (key.compare(0, 5, "card:") == 0) {
        for (size_t i = 0; i < userFiles_.size(); ++i) {
            if (key.compare(5, std::string::npos, userFiles_[i]) == 0) return userSamples_[i].get();
        }
    }
    return nullptr;
}

std::string SoundBank::sourceKey(const PadSource& source) {
    switch (source.kind) {
        case PadSourceKind::Library: return "library:" + source.path;
        case PadSourceKind::Card: return "card:" + source.path;
        case PadSourceKind::Kit: return "kit:" + std::to_string(source.kit) + ":" + std::to_string(source.sound);
        case PadSourceKind::Default: break;
    }
    return std::string();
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
