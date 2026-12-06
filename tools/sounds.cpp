// Checks a sound library the way the app uses it: downloads the list, then
// the sounds you name, into a data folder.
//
//   siu-sounds <data-dir> [sounds/kicks/808.wav ...]
//
// The library is the one in <data-dir>/sound-source.txt, or the default when
// that file is missing. Handy for trying a fork of the sounds repository, and
// what the automated checks run against a server on the same machine.
// Needs a build with libcurl.
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "app/sound_library.h"
#include "core/library.h"

namespace {

// Waits for the worker, at most a minute.
template <typename Done>
bool waitFor(siu::SoundLibrary& library, std::vector<siu::SoundLibrary::Result>& results, Done done) {
    for (int i = 0; i < 6000; ++i) {
        for (siu::SoundLibrary::Result& result : library.poll()) results.push_back(std::move(result));
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <data-dir> [sound-path ...]\n", argv[0]);
        return 2;
    }
    std::string dataDir = argv[1];
    if (dataDir.back() != '/') dataDir += '/';

    siu::SoundLibrary library;
    library.start(dataDir, true);
    if (!library.networkEnabled()) {
        std::fprintf(stderr, "this build has no network\n");
        return 2;
    }
    std::printf("library: %s\n", library.source().c_str());

    std::vector<siu::SoundLibrary::Result> results;
    library.refreshIndex();
    waitFor(library, results, [&library] { return library.indexState() != siu::IndexState::Loading; });
    if (library.indexState() != siu::IndexState::Fresh) {
        std::fprintf(stderr, "could not download the list (see above)\n");
        return 1;
    }
    std::map<std::string, int> counts;
    for (const siu::LibrarySound& sound : library.sounds()) ++counts[sound.category];
    std::printf("%zu sounds:", library.sounds().size());
    for (const std::string& category : siu::libraryCategories(library.sounds())) {
        std::printf(" %s %d", category.c_str(), counts[category]);
    }
    std::printf("\n");

    int failures = 0;
    for (int i = 2; i < argc; ++i) {
        siu::PadSource source;
        source.kind = siu::PadSourceKind::Library;
        source.path = argv[i];
        results.clear();
        library.request(0, source, true);
        waitFor(library, results, [&results] { return !results.empty(); });
        if (!results.empty() && results[0].sample) {
            const siu::Sample& sample = *results[0].sample;
            std::printf("ok    %s  \"%s\"  %.2f s, %d Hz, %s\n", argv[i], sample.name.c_str(),
                        static_cast<double>(sample.frames()) / sample.rate, sample.rate,
                        sample.channels == 2 ? "stereo" : "mono");
        } else {
            std::printf("FAIL  %s  %s\n", argv[i], results.empty() ? "no answer" : results[0].error.c_str());
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
