// The songs panel: save the beat as a song, open a song again, export the
// beat as a MIDI file and, when keys.txt holds a Claude key, start a new song
// from a sentence. Opened with zl and plus, or from the help panel.
#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app/app.h"
#include "core/song_starter.h"

namespace siu {

// The song starter's request, sent on a thread of its own: Claude can take a
// minute to answer, and the beat keeps playing meanwhile.
class StarterJob {
public:
    StarterJob() = default;
    ~StarterJob();
    StarterJob(const StarterJob&) = delete;
    StarterJob& operator=(const StarterJob&) = delete;

    void start(const StarterRequest& request, const std::string& apiKey);
    void cancel();
    bool running() const { return running_.load(); }
    // True once, when an answer (or a failure) is ready to take.
    bool finished(StarterPlan& plan, std::string& error);

private:
    void join();

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_{false};
    std::mutex mutex_;
    bool done_ = false;  // guarded by mutex_
    bool ok_ = false;
    StarterPlan plan_;
    std::string error_;
};

class SongsPanel {
public:
    void open(App& app);
    void close();
    bool isOpen() const { return open_; }
    bool starterBusy() const { return job_.running(); }

    bool claim(App& app, Touch& touch);
    void update(App& app, double dt);
    void draw(App& app);

    // For the tour: show what an answer of the song starter looks like.
    void showPlan(App& app, const StarterPlan& plan, const std::string& prompt);
    // For the tour: look as if Claude were writing, without sending anything.
    void showWriting(const std::string& prompt, double since);

    static Rect promptRect();
    static Rect makeRect();
    static Rect rowRect(int visibleRow, bool starter);
    static Rect midiRect();
    static Rect putBackRect();
    static Rect closeRect();
    static Rect mySamplesRect();
    static Rect samplePromptRect();

private:
    void refresh(App& app);
    void activate(App& app, int row);
    void askForPrompt(App& app);
    void makeSong(App& app);
    void scrollToCursor();
    std::string starterStatus(App& app) const;
    bool writing() const { return job_.running() || pretendWriting_; }
    void drawSongwriter(App& app, float cx, float cy);
    void drawSamplePrompt(App& app);

    bool open_ = false;
    std::vector<std::string> songs_;
    int cursor_ = 0;  // 0 is "save as a song", then the songs
    int firstRow_ = 0;

    std::string prompt_;
    StarterJob job_;
    double jobStarted_ = 0.0;
    bool pretendWriting_ = false;
    bool promptOpen_ = false;  // the sample prompt covers the panel
    std::string error_;
    bool havePlan_ = false;
    StarterPlan plan_;
};

}  // namespace siu
