// Fetches the sound index and single sounds from the sounds repository, and
// reads sounds from the SD card, on a worker thread.
//
// Downloaded sounds are kept on the card under library/, in the same layout
// as the repository, so a sound that was used once works offline from then
// on. The last index that was downloaded is kept as library/index.txt and
// shown when there is no network.
//
// The UI thread queues requests and collects finished ones in poll(). The
// worker never touches the engine.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/library.h"
#include "core/sample.h"

namespace siu {

// Where sounds come from unless sound-source.txt in the data folder says otherwise.
constexpr const char* kDefaultSoundSource = "https://raw.githubusercontent.com/baktakt/switch-it-up-sounds/main/";

enum class IndexState {
    None,      // nothing to show yet
    Loading,   // asking the network, maybe with an older list on screen
    Fresh,     // downloaded this run
    Cached,    // the network failed, this is the list from last time
    Failed,    // the network failed and there is no list from before
};

class SoundLibrary {
public:
    struct Result {
        int ticket = 0;
        int pad = 0;
        PadSource source;
        std::unique_ptr<Sample> sample;  // null when it failed
        std::string error;
    };

    SoundLibrary() = default;
    ~SoundLibrary();
    SoundLibrary(const SoundLibrary&) = delete;
    SoundLibrary& operator=(const SoundLibrary&) = delete;

    // `network` false keeps everything on the card (tests, the tour, builds without curl).
    void start(const std::string& dataDir, bool network);

    // Downloads the index again, at most once per run unless it failed.
    void refreshIndex();

    // Loads a library or card sound for a pad and returns a ticket that comes
    // back with the result. A library sound is read from the card when it is
    // there and downloaded otherwise. With `newest`, a copy on the card that
    // differs from what the list promises is downloaded again first.
    int request(int pad, const PadSource& source, bool newest);

    // Call once per frame on the UI thread.
    std::vector<Result> poll();

    const std::vector<LibrarySound>& sounds() const { return sounds_; }
    IndexState indexState() const { return indexState_; }
    bool networkEnabled() const { return network_; }
    bool busy() const { return pending_.load() > 0; }

    // True when the sound is on the card at the size the list promises.
    bool downloaded(const std::string& indexPath, size_t bytes);

    // Shows this list instead of asking the network. For the tour and the tests.
    void useIndex(const std::string& text, IndexState state);
    std::string libraryPath(const std::string& indexPath) const { return libraryDir_ + indexPath; }
    std::string samplesDir() const { return samplesDir_; }
    const std::string& source() const { return source_; }

    const LibrarySound* find(const std::string& path) const;

private:
    struct Job {
        enum Kind { Index, Sound } kind = Sound;
        int ticket = 0;
        int pad = 0;
        PadSource source;
        size_t expectedBytes = 0;  // 0: any copy on the card will do
    };

    void workerMain();
    void runIndex();
    void runSound(Job& job);
    void setSounds(const std::string& text, IndexState state);

    std::string dataDir_, libraryDir_, samplesDir_, source_;
    bool network_ = false;
    bool indexRequested_ = false;

    // UI thread only
    std::vector<LibrarySound> sounds_;
    IndexState indexState_ = IndexState::None;
    std::unordered_map<std::string, bool> downloadedCache_;
    int nextTicket_ = 1;

    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;              // guarded by mutex_
    std::vector<Result> results_;       // guarded by mutex_
    std::string newIndexText_;          // guarded by mutex_
    bool newIndex_ = false;             // guarded by mutex_
    bool newIndexFresh_ = false;        // guarded by mutex_
    std::atomic<int> pending_{0};
    std::atomic<bool> stop_{false};
};

}  // namespace siu
