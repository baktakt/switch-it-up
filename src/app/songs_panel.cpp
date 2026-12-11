// The songs panel. See the class comment in songs_panel.h.
#include "app/songs_panel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "app/http.h"
#include "app/mascot.h"
#include "app/widgets.h"
#include "core/drift.h"
#include "platform/platform.h"

namespace siu {
namespace {

using namespace theme;

constexpr Rect kPanel = {64.0f, 26.0f, 1152.0f, 668.0f};
constexpr float kLeft = 96.0f;
constexpr float kTitleY = kPanel.y + 46.0f;
constexpr float kDividerY = kPanel.y + 88.0f;

// The song starter on the left, when there is one.
constexpr Rect kPrompt = {kLeft, 170.0f, 500.0f, 118.0f};
constexpr Rect kMake = {kLeft, 304.0f, 180.0f, 60.0f};
constexpr float kPlanTop = 388.0f;

// The songs on the right, or across the panel without the starter.
constexpr float kListLeftWithStarter = 636.0f;
constexpr float kListRight = 1184.0f;
constexpr float kListTop = 168.0f;
constexpr float kRowHeight = 56.0f;
constexpr int kVisibleRows = 6;

constexpr Rect kMidi = {kLeft, 614.0f, 200.0f, 62.0f};
constexpr Rect kPutBack = {316.0f, 614.0f, 180.0f, 62.0f};
constexpr Rect kClose = {1004.0f, 614.0f, 180.0f, 62.0f};
constexpr Rect kSamplePrompt = {636.0f, 518.0f, 264.0f, 58.0f};
constexpr Rect kMySamples = {920.0f, 518.0f, 264.0f, 58.0f};

constexpr size_t kMaxAnswerBytes = 512 * 1024;
constexpr long kTimeoutSeconds = 240;  // a search on Splice and a beat can take a while
constexpr int kMaxPromptLength = 200;

// Breaks text into lines that fit, at most `maxLines`; the last one ends in "..." when text is left over.
std::vector<std::string> wrap(Canvas& canvas, int size, const std::string& text, float width, size_t maxLines) {
    std::vector<std::string> lines;
    std::string line;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find(' ', pos);
        if (end == std::string::npos) end = text.size();
        const std::string word = text.substr(pos, end - pos);
        pos = end + 1;
        const std::string candidate = line.empty() ? word : line + " " + word;
        if (line.empty() || canvas.textWidth(Font::Label, size, candidate) <= width) {
            line = candidate;
            continue;
        }
        lines.push_back(line);
        line = word;
        if (lines.size() == maxLines) {
            line.clear();
            lines.back() = canvas.fitText(Font::Label, size, lines.back(), width - 30.0f) + "...";
            return lines;
        }
    }
    if (!line.empty()) lines.push_back(canvas.fitText(Font::Label, size, line, width));
    return lines;
}

void drawButton(Canvas& canvas, const Rect& area, const char* label, const char* key, Color fill, bool enabled) {
    drawChip(canvas, area, enabled ? fill : kPaperDim);
    const std::string text = std::string(label) + "  " + key;
    canvas.text(Font::Label, kTextBody, text, area.centerX(), area.centerY(), enabled ? kInk : kInkSoft,
                AlignX::Center);
}

}  // namespace

// ---------------------------------------------------------------------------
// The request on its thread
// ---------------------------------------------------------------------------

StarterJob::~StarterJob() {
    cancel();
    join();
}

void StarterJob::join() {
    if (thread_.joinable()) thread_.join();
}

void StarterJob::cancel() { cancel_.store(true); }

void StarterJob::start(const StarterRequest& request, const std::string& apiKey) {
    if (running_.load()) return;
    join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        done_ = false;
    }
    cancel_.store(false);
    running_.store(true);
    thread_ = std::thread([this, request, apiKey] {
        const std::string body = starterRequestBody(request);
        const std::vector<std::string> headers = starterHeaders(apiKey, !request.spliceToken.empty());
        std::string answer, error;
        long status = 0;
        StarterPlan plan;
        bool ok = httpPost(kClaudeMessagesUrl, headers, body, kMaxAnswerBytes, kTimeoutSeconds, answer, status, error,
                           cancel_);
        if (ok) ok = parseStarterResponse(answer, static_cast<int>(status), plan, error);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            done_ = true;
            ok_ = ok;
            plan_ = plan;
            error_ = error;
        }
        running_.store(false);
    });
}

bool StarterJob::finished(StarterPlan& plan, std::string& error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!done_) return false;
    done_ = false;
    plan = plan_;
    error = ok_ ? std::string() : error_;
    return true;
}

// ---------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------

Rect SongsPanel::promptRect() { return kPrompt; }
Rect SongsPanel::makeRect() { return kMake; }
Rect SongsPanel::midiRect() { return kMidi; }
Rect SongsPanel::putBackRect() { return kPutBack; }
Rect SongsPanel::closeRect() { return kClose; }
Rect SongsPanel::mySamplesRect() { return kMySamples; }
Rect SongsPanel::samplePromptRect() { return kSamplePrompt; }

Rect SongsPanel::rowRect(int visibleRow, bool starter) {
    const float left = starter ? kListLeftWithStarter : kLeft;
    return {left, kListTop + static_cast<float>(visibleRow) * kRowHeight, kListRight - left, kRowHeight - 6.0f};
}

void SongsPanel::open(App& app) {
    open_ = true;
    error_.clear();
    refresh(app);
    cursor_ = 0;
    firstRow_ = 0;
    // The song starter offers sounds of the library: have its list ready.
    if (app.keys().songStarter()) app.library().refreshIndex();
}

void SongsPanel::close() {
    open_ = false;
    pretendWriting_ = false;
    promptOpen_ = false;
}

void SongsPanel::refresh(App& app) {
    songs_ = app.songNames();
    cursor_ = std::min(cursor_, static_cast<int>(songs_.size()));
    // Put the cursor on the song that is open, if it is in the list.
    for (size_t i = 0; i < songs_.size(); ++i) {
        if (songs_[i] == app.currentSong().name) cursor_ = static_cast<int>(i) + 1;
    }
    scrollToCursor();
}

void SongsPanel::scrollToCursor() {
    if (cursor_ < firstRow_) firstRow_ = cursor_;
    if (cursor_ >= firstRow_ + kVisibleRows) firstRow_ = cursor_ - kVisibleRows + 1;
    firstRow_ = std::max(0, firstRow_);
}

void SongsPanel::activate(App& app, int row) {
    if (row < 0 || row > static_cast<int>(songs_.size())) return;
    cursor_ = row;
    scrollToCursor();
    if (row == 0) {
        std::string name;
        if (!platform::textInput("name your song", app.currentSong().name, kMaxSongNameLength, name)) return;
        if (app.saveSong(name)) refresh(app);
        return;
    }
    if (app.loadSong(songs_[static_cast<size_t>(row - 1)])) havePlan_ = false;
}

void SongsPanel::askForPrompt(App& app) {
    if (!app.keys().songStarter() || job_.running()) return;
    std::string text;
    if (!platform::textInput("what do you want to make today?", prompt_, kMaxPromptLength, text)) return;
    // Trim, and treat an empty answer as "never mind".
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos) return;
    prompt_ = text.substr(first, text.find_last_not_of(' ') - first + 1);
    makeSong(app);
}

void SongsPanel::makeSong(App& app) {
    if (!app.keys().songStarter() || job_.running()) return;
    if (prompt_.empty()) {
        askForPrompt(app);
        return;
    }
    if (!httpAvailable()) {
        error_ = "this build has no network";
        return;
    }
    StarterRequest request;
    request.prompt = prompt_;
    request.model = app.keys().claudeModel;
    request.library = app.library().sounds();
    if (app.keys().splice()) request.spliceToken = app.keys().spliceToken;
    error_.clear();
    jobStarted_ = app.ui.time;
    job_.start(request, app.keys().claudeKey);
}

void SongsPanel::showPlan(App& app, const StarterPlan& plan, const std::string& prompt) {
    (void)app;
    prompt_ = prompt;
    plan_ = plan;
    havePlan_ = true;
    error_.clear();
}

void SongsPanel::showWriting(const std::string& prompt, double since) {
    prompt_ = prompt;
    havePlan_ = false;
    error_.clear();
    jobStarted_ = since;
    pretendWriting_ = true;
}

bool SongsPanel::claim(App& app, Touch& touch) {
    const bool starter = app.keys().songStarter();
    if (!kPanel.contains(touch.x, touch.y) || kClose.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsClose;  // beside the panel closes it, like the help panel
    } else if (starter && kPrompt.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsPrompt;
    } else if (starter && kMake.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsMake;
    } else if (promptOpen_) {
        touch.zone = Zone::SongsPromptBack;  // the prompt view closes with a tap anywhere
    } else if (starter && kSamplePrompt.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsSamplePrompt;
    } else if (starter && kMySamples.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsMySamples;
    } else if (kMidi.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsMidi;
    } else if (app.canPutBack() && kPutBack.contains(touch.x, touch.y)) {
        touch.zone = Zone::SongsPutBack;
    } else {
        touch.zone = Zone::Blocked;
        for (int visible = 0; visible < kVisibleRows; ++visible) {
            if (rowRect(visible, starter).contains(touch.x, touch.y)) {
                touch.zone = Zone::SongsRow;
                touch.index = firstRow_ + visible;
            }
        }
    }
    return true;
}

void SongsPanel::update(App& app, double) {
    StarterPlan plan;
    std::string error;
    if (job_.finished(plan, error)) {
        if (error.empty()) {
            plan_ = plan;
            havePlan_ = true;
            app.startFromPlan(plan, prompt_);
            refresh(app);
        } else {
            error_ = error;
        }
    }

    Input& input = app.input();
    if (promptOpen_) {
        if (input.pressed(Button::B | Button::L | Button::A)) promptOpen_ = false;
        for (const Touch& touch : input.touches()) {
            if (touch.ended && touch.zone == Zone::SongsPromptBack) promptOpen_ = false;
            if (touch.ended && touch.zone == Zone::SongsClose) close();
        }
        return;
    }
    if (input.pressed(Button::B)) {
        close();
        return;
    }
    // The song starter and the samples it asks for are there only with a Claude key in keys.txt.
    const bool starter = app.keys().songStarter();
    if (starter && input.pressed(Button::L)) promptOpen_ = true;
    if (input.pressed(Button::Y)) askForPrompt(app);
    if (input.pressed(Button::X)) app.exportMidi();
    if (starter && input.pressed(Button::R)) app.usePartSamples(true);
    if (input.pressed(Button::Minus) && app.canPutBack()) {
        app.putBack();
        havePlan_ = false;
    }
    if (input.pressed(Button::A)) activate(app, cursor_);
    if (input.stepY() != 0) {
        cursor_ = std::max(0, std::min(cursor_ + input.stepY(), static_cast<int>(songs_.size())));
        scrollToCursor();
    }

    // Act when the finger lifts on what it landed on.
    for (const Touch& touch : input.touches()) {
        if (!touch.ended) continue;
        switch (touch.zone) {
            case Zone::SongsClose: close(); return;
            case Zone::SongsPrompt: askForPrompt(app); break;
            case Zone::SongsMake: makeSong(app); break;
            case Zone::SongsMidi: app.exportMidi(); break;
            case Zone::SongsMySamples: app.usePartSamples(true); break;
            case Zone::SongsSamplePrompt: promptOpen_ = true; break;
            case Zone::SongsPutBack:
                if (app.canPutBack()) {
                    app.putBack();
                    havePlan_ = false;
                }
                break;
            case Zone::SongsRow:
                if (rowRect(touch.index - firstRow_, app.keys().songStarter()).contains(touch.x, touch.y)) {
                    activate(app, touch.index);
                }
                break;
            default: break;
        }
    }
}

// While Claude writes, the mascot the player picked writes too: it bobs along,
// a pencil scribbles line after line on a notepad and notes float up from it.
void SongsPanel::drawSongwriter(App& app, float cx, float cy) {
    Canvas& canvas = app.canvas();
    const double time = app.ui.time;
    const Color accent = app.accent();

    MascotPose pose;
    pose.playing = true;  // nods along while it thinks
    pose.beat = static_cast<float>(std::fmod(time * 1.6, 1.0));
    pose.time = time;
    MascotState state = app.ui.mascot;
    state.mouth = 0.5f + 0.5f * static_cast<float>(std::sin(time * 5.0));  // hums
    state.lookX = 0.6f;                                                    // at the notepad
    state.lookY = 0.5f;
    drawMascot(canvas, app.ui.pet, state, pose, accent, cx, cy, 6.0f);

    // The notepad, on the right of the mascot.
    const Rect pad = {cx + 76.0f, cy - 58.0f, 150.0f, 126.0f};
    canvas.outlineRoundRect(pad, 10.0f, 3.0f, kInk, kWhite);
    for (int ring = 0; ring < 5; ++ring) {
        canvas.circle(pad.x + 22.0f + 26.0f * static_cast<float>(ring), pad.y, 5.0f, kInkSoft);
    }

    // Line after line of scribble. A page holds four, then a new page starts.
    constexpr int kLines = 4;
    constexpr double kSecondsPerLine = 1.6;
    const double written = std::fmod(time / kSecondsPerLine, static_cast<double>(kLines + 1));
    const int fullLines = static_cast<int>(written);
    const float partial = static_cast<float>(written - fullLines);
    const float left = pad.x + 16.0f;
    const float width = pad.w - 32.0f;
    float tipX = left, tipY = pad.y + 30.0f;
    for (int line = 0; line < kLines && line <= fullLines; ++line) {
        const float y = pad.y + 30.0f + 24.0f * static_cast<float>(line);
        const float length = line < fullLines ? width : width * partial;
        // A wavy line drawn as short strokes: handwriting from far away.
        const int strokes = static_cast<int>(length / 6.0f);
        for (int i = 0; i < strokes; ++i) {
            const float x1 = left + 6.0f * static_cast<float>(i);
            const float wobble1 = 3.0f * static_cast<float>(std::sin(x1 * 0.45f + line * 1.7f));
            const float wobble2 = 3.0f * static_cast<float>(std::sin((x1 + 6.0f) * 0.45f + line * 1.7f));
            canvas.line(x1, y + wobble1, x1 + 6.0f, y + wobble2, 3.0f, line % 2 ? kInkSoft : kInk);
        }
        if (line == fullLines || line == kLines - 1) {
            tipX = left + length;
            tipY = y;
        }
    }

    // The pencil, its tip on the end of the line being written.
    const float jiggle = 2.0f * static_cast<float>(std::sin(time * 30.0));
    tipY += jiggle;
    canvas.line(tipX + 4.0f, tipY - 6.0f, tipX + 30.0f, tipY - 40.0f, 9.0f, kMustard);
    canvas.line(tipX + 26.0f, tipY - 35.0f, tipX + 32.0f, tipY - 43.0f, 9.0f, kPink);  // the eraser
    canvas.line(tipX, tipY, tipX + 5.0f, tipY - 7.0f, 4.0f, kInk);

    // Notes float up from the page and fade.
    for (int note = 0; note < 3; ++note) {
        const double phase = std::fmod(time * 0.45 + note / 3.0, 1.0);
        const float rise = static_cast<float>(phase);
        const float x = pad.right() + 22.0f + 16.0f * static_cast<float>(std::sin(phase * 6.0 + note * 2.0));
        const float y = pad.y + 70.0f - 120.0f * rise;
        const uint8_t alpha = static_cast<uint8_t>(255.0f * (1.0f - rise));
        const Color color = (note == 1 ? accent : kInk).withAlpha(alpha);
        canvas.ellipse(x, y, 7.0f, 5.5f, color);
        canvas.line(x + 6.0f, y, x + 6.0f, y - 24.0f, 3.0f, color);
        if (note != 1) canvas.line(x + 6.0f, y - 24.0f, x + 15.0f, y - 16.0f, 3.0f, color);
    }
}

// The request for samples, to type or paste into ChatGPT, Claude or another
// assistant. It is on the card as songs/<name>.brief.md too, to copy from.
void SongsPanel::drawSamplePrompt(App& app) {
    Canvas& canvas = app.canvas();
    canvas.outlineRoundRect(kPanel, 30.0f, 4.0f, kInk, kPaper);  // a page of its own over the panel
    canvas.rect({kPanel.x + 4.0f, kDividerY, kPanel.w - 8.0f, 3.0f}, kPutty);
    canvas.text(Font::Label, kTextTitle, "sample prompt for " + app.songFolderName(), kLeft, kTitleY, kInk);
    canvas.text(Font::Label, kTextSmall, "l or b: back", kPanel.right() - 32.0f, kTitleY, kInkSoft, AlignX::Right);

    // Text is kept in a 1024 pixel atlas, so a line must stay well under that.
    const float width = 940.0f;
    const float bottom = 596.0f;
    float y = kDividerY + 34.0f;
    const std::string text = app.samplePromptText();
    size_t start = 0;
    while (start < text.size() && y < bottom) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string paragraph = text.substr(start, end - start);
        start = end + 1;
        if (paragraph.empty()) {
            y += 10.0f;
            continue;
        }
        for (const std::string& line : wrap(canvas, kTextSmall, paragraph, width, 6)) {
            if (y >= bottom) break;
            canvas.text(Font::Label, kTextSmall, line, kLeft, y, kInk);
            y += 26.0f;
        }
    }
    const std::string brief = app.sampleBriefPath();
    const std::string where = "copy it from the card: " + brief.substr(brief.rfind("songs/")) +
                              ". save the samples in samples/" + app.songFolderName() + "/ and press r";
    for (const std::string& line : wrap(canvas, kTextSmall, where, width, 2)) {
        canvas.text(Font::Label, kTextSmall, line, kLeft, y + 14.0f, app.accent());
        y += 26.0f;
    }
}

std::string SongsPanel::starterStatus(App& app) const {
    if (writing()) {
        const int seconds = static_cast<int>(app.ui.time - jobStarted_);
        const int dots = static_cast<int>(app.ui.time * 3.0) % 4;
        return std::string(petCallName(app.ui.pet)) + (app.keys().splice() ? " is digging in splice" : " is writing") +
               std::string(static_cast<size_t>(dots), '.') + std::string(static_cast<size_t>(3 - dots), ' ') + "  " +
               std::to_string(seconds) + " s";
    }
    if (!error_.empty()) return error_;
    if (havePlan_) return "loaded. press + to play";
    return "";
}

void SongsPanel::draw(App& app) {
    Canvas& canvas = app.canvas();
    const Color accent = app.accent();
    const bool starter = app.keys().songStarter();
    canvas.rect({0.0f, 0.0f, kScreenWidth, kScreenHeight}, kInk.withAlpha(150));
    canvas.outlineRoundRect(kPanel, 30.0f, 4.0f, kInk, kPaper);

    canvas.text(Font::Label, kTextTitle, "songs", kLeft, kTitleY, kInk);
    const char* keysHint =
        starter ? "a: save or open   y: new idea   x: midi   b: close" : "a: save or open   x: midi   b: close";
    canvas.text(Font::Label, kTextSmall, keysHint, kPanel.right() - 32.0f, kTitleY, kInkSoft, AlignX::Right);
    canvas.rect({kPanel.x + 4.0f, kDividerY, kPanel.w - 8.0f, 3.0f}, kPutty);

    // ---- The song starter -------------------------------------------------
    if (starter) {
        canvas.text(Font::Label, kTextBody, "what do you want to make today?", kLeft, kPrompt.y - 30.0f, kInk);
        canvas.outlineRoundRect(kPrompt, 18.0f, 3.0f, kInk, kPaperDim);
        if (prompt_.empty()) {
            canvas.text(Font::Label, kTextBody, "tap here and tell me, like:", kPrompt.x + 22.0f, kPrompt.y + 34.0f,
                        kInkSoft);
            canvas.text(Font::Label, kTextBody, "a jazzy drum and bass track", kPrompt.x + 22.0f, kPrompt.y + 70.0f,
                        kInkSoft);
        } else {
            const std::vector<std::string> lines = wrap(canvas, kTextBody, prompt_, kPrompt.w - 44.0f, 3);
            for (size_t i = 0; i < lines.size(); ++i) {
                canvas.text(Font::Label, kTextBody, lines[i], kPrompt.x + 22.0f,
                            kPrompt.y + 26.0f + 33.0f * static_cast<float>(i), kInk);
            }
        }
        const bool busy = writing();
        drawButton(canvas, kMake, busy ? "making" : (prompt_.empty() ? "type" : "make it"), "y", accent, !busy);
        if (busy) {
            const float pulse = 0.5f + 0.5f * static_cast<float>(std::sin(app.ui.time * 6.0));
            canvas.circle(kMake.right() + 24.0f, kMake.centerY(), 6.0f + 4.0f * pulse, accent);
        }
        const std::vector<std::string> status =
            wrap(canvas, kTextSmall, starterStatus(app), kPrompt.right() - kMake.right() - 56.0f, 2);
        for (size_t i = 0; i < status.size(); ++i) {
            canvas.text(Font::Label, kTextSmall, status[i], kMake.right() + 46.0f,
                        kMake.centerY() + (status.size() == 1 ? 0.0f : (static_cast<float>(i) - 0.5f) * 24.0f),
                        error_.empty() || busy ? kInkSoft : kTomato);
        }

        if (busy) {
            drawSongwriter(app, kLeft + 120.0f, kPlanTop + 92.0f);
        } else if (havePlan_) {
            float y = kPlanTop;
            canvas.text(Font::Label, kTextTitle, canvas.fitText(Font::Label, kTextTitle, plan_.name, kPrompt.w), kLeft,
                        y, kInk);
            y += 38.0f;
            char facts[96];
            std::snprintf(facts, sizeof facts, "%d bpm   %s %s   swing %d%%",
                          static_cast<int>(std::lround(plan_.tempo)), drift::keyName(plan_.key),
                          drift::scale(plan_.scale).name, static_cast<int>(std::lround(plan_.swing * 100.0f)));
            canvas.text(Font::Label, kTextSmall, facts, kLeft, y, accent);
            y += 30.0f;
            for (const std::string& line : wrap(canvas, kTextSmall, plan_.summary, kPrompt.w, 2)) {
                canvas.text(Font::Label, kTextSmall, line, kLeft, y, kInk);
                y += 26.0f;
            }
            if (!plan_.splice.empty()) {
                y += 4.0f;
                std::string ideas = "from splice: ";
                for (size_t i = 0; i < plan_.splice.size(); ++i) ideas += (i ? ", " : "") + plan_.splice[i].name;
                for (const std::string& line : wrap(canvas, kTextSmall, ideas, kPrompt.w, 2)) {
                    canvas.text(Font::Label, kTextSmall, line, kLeft, y, kInkSoft);
                    y += 26.0f;
                }
            }
            // Where the request for Splice is, to paste into Claude on a computer.
            const std::string brief = app.sampleBriefPath();
            const std::string shown = "for splice: " + brief.substr(brief.rfind("songs/"));
            canvas.text(Font::Label, kTextSmall, canvas.fitText(Font::Label, kTextSmall, shown, kPrompt.w), kLeft,
                        y + 4.0f, kInkSoft);
        }
        canvas.rect({kListLeftWithStarter - 22.0f, kDividerY + 20.0f, 3.0f, 470.0f}, kPutty);
    }

    // ---- Your songs ---------------------------------------------------------
    const float listLeft = starter ? kListLeftWithStarter : kLeft;
    canvas.text(Font::Label, kTextBody, "your songs", listLeft, kListTop - 30.0f, kInk);
    for (int visible = 0; visible < kVisibleRows; ++visible) {
        const int row = firstRow_ + visible;
        if (row > static_cast<int>(songs_.size())) break;
        const Rect area = rowRect(visible, starter);
        const bool open = row > 0 && songs_[static_cast<size_t>(row - 1)] == app.currentSong().name;
        const Color fill = open ? mix(kPaper, accent, 0.45f) : kPaperDim;
        if (row == cursor_) {
            canvas.outlineRoundRect(area, 16.0f, 3.0f, kInk, fill);
        } else {
            canvas.roundRect(area, 16.0f, fill);
        }
        if (row == 0) {
            const std::string label = app.currentSong().name.empty()
                                          ? "+ save as a song"
                                          : "+ save as \"" + app.currentSong().name + "\" or new";
            canvas.text(Font::Label, kTextBody, canvas.fitText(Font::Label, kTextBody, label, area.w - 40.0f),
                        area.x + 22.0f, area.centerY(), kInk);
        } else {
            canvas.text(Font::Label, kTextBody, songs_[static_cast<size_t>(row - 1)], area.x + 22.0f, area.centerY(),
                        kInk);
            if (open)
                canvas.text(Font::Label, kTextSmall, "open", area.right() - 22.0f, area.centerY(), kInk, AlignX::Right);
        }
    }
    if (songs_.empty()) {
        canvas.text(Font::Label, kTextSmall, "no songs yet. they go to the songs folder", listLeft + 22.0f,
                    kListTop + kRowHeight + 20.0f, kInkSoft);
    }

    // ---- Buttons ------------------------------------------------------------
    drawButton(canvas, kMidi, "export midi", "x", kPaper, true);
    if (starter) {
        drawButton(canvas, kSamplePrompt, "sample prompt", "l", kPaper, true);
        drawButton(canvas, kMySamples, "use my samples", "r", kPaper, true);
    }
    if (app.canPutBack()) drawButton(canvas, kPutBack, "put back", "-", kPaper, true);
    drawChip(canvas, kClose, accent);
    canvas.text(Font::Label, kTextBody, "close  b", kClose.centerX(), kClose.centerY(), kInk, AlignX::Center);
    if (promptOpen_) drawSamplePrompt(app);
}

}  // namespace siu
