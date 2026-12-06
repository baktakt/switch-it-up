#include "app/sound_library.h"

#include <algorithm>
#include <sys/stat.h>

#include "app/http.h"
#include "core/files.h"
#include "core/log.h"
#include "core/wav.h"

namespace siu {
namespace {

long fileSize(const std::string& path) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0) return -1;
    return static_cast<long>(info.st_size);
}

// Only an address that ends in a slash and talks HTTP(S) is used as a source.
std::string readSource(const std::string& dataDir) {
    std::string text;
    if (!readTextFile(dataDir + "sound-source.txt", text)) return kDefaultSoundSource;
    const size_t start = text.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return kDefaultSoundSource;
    const size_t end = text.find_first_of(" \t\r\n", start);
    std::string url = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
        logLine("sound-source.txt does not hold a web address, using the default");
        return kDefaultSoundSource;
    }
    if (url.back() != '/') url += '/';
    return url;
}

}  // namespace

SoundLibrary::~SoundLibrary() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_.store(true);
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void SoundLibrary::start(const std::string& dataDir, bool network) {
    if (worker_.joinable()) return;
    dataDir_ = dataDir;
    libraryDir_ = dataDir + "library/";
    samplesDir_ = dataDir + "samples/";
    network_ = network && httpAvailable();
    source_ = readSource(dataDir);

    // The list from last time, so the browser has something to show at once.
    std::string cached;
    if (readTextFile(libraryDir_ + "index.txt", cached)) setSounds(cached, IndexState::Cached);
    if (network_) logLine("sound library: %s", source_.c_str());
    worker_ = std::thread(&SoundLibrary::workerMain, this);
}

void SoundLibrary::refreshIndex() {
    if (!worker_.joinable()) return;
    if (!network_) {
        if (indexState_ == IndexState::None) indexState_ = IndexState::Failed;
        return;
    }
    if (indexRequested_ && indexState_ != IndexState::Failed && indexState_ != IndexState::Cached) return;
    if (indexState_ == IndexState::Loading) return;
    indexRequested_ = true;
    indexState_ = IndexState::Loading;
    Job job;
    job.kind = Job::Index;
    pending_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        jobs_.push_front(job);  // before any sound: the list is what the player waits for
    }
    wake_.notify_one();
}

int SoundLibrary::request(int pad, const PadSource& source, bool newest) {
    Job job;
    job.kind = Job::Sound;
    job.ticket = nextTicket_++;
    job.pad = pad;
    job.source = source;
    if (newest && source.kind == PadSourceKind::Library) {
        if (const LibrarySound* sound = find(source.path)) job.expectedBytes = sound->bytes;
    }
    if (!worker_.joinable()) {
        // Not started: answer on the next poll, so the caller has one way to hear about it.
        Result result;
        result.ticket = job.ticket;
        result.pad = pad;
        result.source = source;
        result.error = "the sound library is not running";
        std::lock_guard<std::mutex> lock(mutex_);
        results_.push_back(std::move(result));
        return job.ticket;
    }
    pending_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        jobs_.push_back(job);
    }
    wake_.notify_one();
    return job.ticket;
}

std::vector<SoundLibrary::Result> SoundLibrary::poll() {
    std::vector<Result> finished;
    std::string indexText;
    bool haveIndex = false, fresh = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        finished.swap(results_);
        if (newIndex_) {
            haveIndex = true;
            fresh = newIndexFresh_;
            indexText.swap(newIndexText_);
            newIndex_ = false;
        }
    }
    if (haveIndex) {
        if (fresh) {
            setSounds(indexText, IndexState::Fresh);
            downloadedCache_.clear();
        } else {
            indexState_ = sounds_.empty() ? IndexState::Failed : IndexState::Cached;
        }
    }
    // A download may just have put the file on the card: look again when asked.
    for (const Result& result : finished) {
        if (result.source.kind == PadSourceKind::Library) downloadedCache_.erase(result.source.path);
    }
    return finished;
}

bool SoundLibrary::downloaded(const std::string& indexPath, size_t bytes) {
    const auto found = downloadedCache_.find(indexPath);
    if (found != downloadedCache_.end()) return found->second;
    const bool there = fileSize(libraryPath(indexPath)) == static_cast<long>(bytes);
    downloadedCache_[indexPath] = there;
    return there;
}

void SoundLibrary::useIndex(const std::string& text, IndexState state) {
    indexRequested_ = true;
    setSounds(text, state);
    downloadedCache_.clear();
}

const LibrarySound* SoundLibrary::find(const std::string& path) const {
    for (const LibrarySound& sound : sounds_) {
        if (sound.path == path) return &sound;
    }
    return nullptr;
}

void SoundLibrary::setSounds(const std::string& text, IndexState state) {
    std::vector<LibrarySound> parsed;
    std::string error;
    if (!parseLibraryIndex(text, parsed, &error)) {
        logLine("sound index unreadable: %s", error.c_str());
        if (indexState_ == IndexState::Loading || indexState_ == IndexState::None) {
            indexState_ = sounds_.empty() ? IndexState::Failed : IndexState::Cached;
        }
        return;
    }
    sounds_.swap(parsed);
    indexState_ = state;
}

// ---------------------------------------------------------------------------
// Worker thread
// ---------------------------------------------------------------------------

void SoundLibrary::workerMain() {
    bool httpReady = false;
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stop_.load() || !jobs_.empty(); });
            if (stop_.load()) break;
            job = jobs_.front();
            jobs_.pop_front();
        }
        if (network_ && !httpReady) {
            httpGlobalInit();
            httpReady = true;
        }
        if (job.kind == Job::Index) {
            runIndex();
        } else {
            runSound(job);
        }
        pending_.fetch_sub(1);
    }
    if (httpReady) httpGlobalCleanup();
}

void SoundLibrary::runIndex() {
    std::string body, error;
    bool fresh = httpGet(source_ + "index.txt", kMaxLibraryIndexBytes, body, error, stop_);
    if (fresh) {
        std::vector<LibrarySound> check;
        if (!parseLibraryIndex(body, check, &error)) fresh = false;
    }
    if (fresh) {
        makeDirectories(libraryDir_.substr(0, libraryDir_.size() - 1));
        if (!writeTextFile(libraryDir_ + "index.txt", body)) logLine("could not keep the sound index on the card");
        logLine("sound index: downloaded");
    } else {
        logLine("sound index: %s", error.c_str());
    }
    std::lock_guard<std::mutex> lock(mutex_);
    newIndex_ = true;
    newIndexFresh_ = fresh;
    newIndexText_ = fresh ? body : std::string();
}

void SoundLibrary::runSound(Job& job) {
    Result result;
    result.ticket = job.ticket;
    result.pad = job.pad;
    result.source = job.source;
    auto sample = std::make_unique<Sample>();
    std::string error;

    if (job.source.kind == PadSourceKind::Card) {
        if (!isSafeCardName(job.source.path)) {
            error = "bad file name";
        } else if (!loadWav(samplesDir_ + job.source.path, *sample, &error)) {
            if (error.empty()) error = "could not read the file";
        }
    } else if (job.source.kind == PadSourceKind::Library && !isSafeLibraryPath(job.source.path)) {
        error = "bad file name";
    } else if (job.source.kind == PadSourceKind::Library) {
        const std::string& path = job.source.path;
        const std::string local = libraryDir_ + path;
        const long size = fileSize(local);
        const bool onCard = size > 0;
        const bool current = onCard && (job.expectedBytes == 0 || size == static_cast<long>(job.expectedBytes));

        bool loaded = current && loadWav(local, *sample, &error);
        if (!loaded && network_) {
            std::string body, downloadError;
            Sample fresh;
            if (!httpGet(source_ + path, kMaxLibrarySoundBytes, body, downloadError, stop_)) {
                // downloadError says why
            } else if (job.expectedBytes != 0 && body.size() != job.expectedBytes) {
                downloadError = "the download was incomplete";
            } else if (!parseWav(reinterpret_cast<const uint8_t*>(body.data()), body.size(), fresh, &downloadError)) {
                // Never keep a file the app cannot play.
                if (downloadError.empty()) downloadError = "not a wav file";
            } else {
                *sample = std::move(fresh);
                loaded = true;
                error.clear();
                const std::string folder = local.substr(0, local.find_last_of('/'));
                if (!makeDirectories(folder) || !writeTextFile(local, body)) {
                    logLine("could not keep %s on the card", path.c_str());
                }
            }
            if (!loaded) error = downloadError;
        }
        // An older copy on the card beats silence when the newest one cannot be had.
        if (!loaded && onCard && !current && loadWav(local, *sample, nullptr)) {
            loaded = true;
            error.clear();
        }
        if (!loaded && error.empty()) error = onCard ? "could not read the file" : "not downloaded yet";
    } else {
        error = "nothing to load";
    }

    if (error.empty() && !sample->empty()) {
        const std::string file = job.source.path.substr(job.source.path.find_last_of('/') + 1);
        sample->name = tidySoundName(fileStem(file));
        result.sample = std::move(sample);
    } else {
        if (error.empty()) error = "the sound is empty";
        result.error = error;
        logLine("pad %d: %s: %s", job.pad + 1, job.source.path.c_str(), error.c_str());
    }

    std::lock_guard<std::mutex> lock(mutex_);
    results_.push_back(std::move(result));
}

}  // namespace siu
