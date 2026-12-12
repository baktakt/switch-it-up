// Pads that do not wait for the picture.
//
// The app reads its buttons and its touch screen once per picture, sixty
// times a second. That is plenty for everything except a hit on a pad: the
// hit waits up to 17 ms for the next picture before its sound even starts,
// and longer when a picture takes long to draw. Where the sound is fed
// directly (see app/audio_output.h), the thread that feeds it wakes up 200
// times a second anyway. So that thread reads the buttons and the touch
// screen as well, and when it finds a new press on a pad, it starts the sound
// right there, in the piece it renders next.
//
// Who reads
// ---------
// Two threads that look at the same buttons at different moments would both
// find the same press, and it would sound twice, or play a pad and move a
// cursor. So only one of them looks at a time, and the other is told what was
// seen:
//
//  * Without a feeding thread, the UI thread reads for itself, as ever.
//  * The UI thread offers the reading to the feeding thread, together with
//    what it has seen itself. The feeding thread takes the offer at its next
//    turn and starts from there: what was down then is not a new press.
//  * From then on the feeding thread reads at every turn and reports what it
//    saw. The UI thread takes the report in place of what it read itself. A
//    press the feeding thread answered is marked in it, and the UI does not
//    answer it again, neither as a hit nor as anything else that button or
//    finger could mean.
//  * The UI thread takes the reading back when the feeding thread stands
//    still, or is about to go. It can only do that between two turns, never
//    in the middle of one, and so it knows everything the last turn answered.
//
// Whose turn it is to read is one number that both threads change by compare
// and swap (owner_). Each of them reads the device only after it has made
// sure of that number, so all the looks at the device are in one line, each
// later than the one before, whoever took them. None of this depends on a
// thread being on time.
//
// What the feeding thread answers
// -------------------------------
// Only what means a hit on a pad and nothing else, and only while the UI says
// that the pads are showing with nothing over them (caughtUp()): one of the
// eight pad buttons going down, or a finger landing on a pad. With ZL and ZR
// held that clears the pad's track instead: this is the UI's work, so the UI
// is told and nothing sounds. A hit that would be recorded while the UI has
// not armed the recording yet, or the other way around, is left to the UI
// too. That takes ZR and a pad within the same picture, and the UI knows how
// a take starts. Everything else is passed on untouched.
//
// What comes first
// ----------------
// What a hit means is the UI's to say, and other buttons change it: the next
// bank, another screen, a panel that opens. A hit that comes after such a
// press has to mean what it means after it, and the UI gets to that press
// only with its next picture. So the feeding thread answers a hit only when
// the UI has caught up with everything else that came before it: any other
// button that went down or up, any finger that landed off the pads or left
// from there, and any hit that was left to the UI, so that two hits never
// swap places. Until the UI says that it has (caughtUp() again), hits are
// the UI's, the way they always were. ZL and ZR are no such presses: what
// they mean for a hit, the feeding thread reads off them itself.
//
// The order of two presses is the order of the looks that found them. So it
// counts to one turn of the feeding thread now, where it used to count to a
// picture: a pad that goes down a turn before ZL or the button for the next
// bank plays what showed before it. A picture that found both at once took
// the other button first.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "app/input.h"
#include "app/pad_grid.h"
#include "core/config.h"

namespace siu {

// Buttons and touches as the device has them at one moment.
struct QuickSample {
    uint32_t buttons = 0;  // Button bits that are held down
    int touchCount = 0;
    RawInput::Point touches[kMaxTouches];
};

class QuickPads {
public:
    // ---- The UI thread: three calls a frame, in this order ----------------------

    // Before the UI reads its input. `wanted`: the feeding thread runs and
    // should read. `nanoseconds` is the time now, on the clock that turn() is
    // given too.
    void beforeRead(uint64_t nanoseconds, bool wanted);
    // Right after. `raw` holds what the UI just read. It stays as it is while
    // the reading is the UI's. Otherwise its buttons and touches become what
    // the feeding thread saw, with the presses it answered marked.
    void afterRead(RawInput& raw);
    // When the UI has done everything that this input asks for. What a hit
    // means from here on: are the pads showing with nothing over them, which
    // bank, and is recording latched on? The feeding thread goes by this, and
    // takes it as the word that the UI has caught up with what afterRead()
    // gave it: so not before that is true.
    void caughtUp(bool padsShowing, int bank, bool recordLatch);

    // What the feeding thread answered since the frame before: for each, the
    // pad, and whether the pad's track is to be cleared instead of a hit that
    // already sounds. Valid from afterRead() to the next beforeRead().
    struct Answer {
        int pad = 0;
        bool erase = false;
    };
    int answerCount() const { return answerCount_; }
    const Answer& answer(int index) const { return answers_[index]; }

    // True while the feeding thread does the reading.
    bool reading() const { return mode_ == Mode::Theirs; }

    // For the log.
    struct Stats {
        uint32_t terms = 0;      // times the feeding thread took the reading over
        uint32_t takenBack = 0;  // times the UI took it back because that thread stood still
        uint32_t hits = 0;       // hits the feeding thread started
        uint32_t clears = 0;     // tracks it asked the UI to clear
        // Of the hits, those that no frame could have found before the feeding thread did: the press came
        // after the frame before had looked. How long each of them would have waited for the next frame,
        // in microseconds, all together and the longest. (For the others nobody can tell: the frame before
        // looked between the feeding thread's two looks, and the press came before or after it.)
        uint32_t sooner = 0;
        uint64_t soonerSum = 0;
        uint32_t soonest = 0;
    };
    const Stats& stats() const { return stats_; }

    // ---- The thread that feeds the sound ----------------------------------------

    struct Hit {
        int pad = 0;
        float velocity = 0.0f;
        bool record = false;  // write it into the pattern if the beat plays
    };
    static constexpr int kMaxHits = padgrid::kNumButtons + kMaxTouches;

    // True when the buttons are this thread's to read right now. Then it has
    // to read them and call turn(), at once and in that order: the UI thread
    // waits for the end of a turn that has begun.
    bool beginTurn();
    // `now` is what the device shows, read after beginTurn(). `recording`:
    // has the UI armed the recording (Engine::recording())? Fills in the
    // hits to start right away, kMaxHits at most, and returns how many.
    int turn(const QuickSample& now, uint64_t nanoseconds, bool recording, Hit* hits);

    // The feeding thread stands still when its latest report is older than
    // this and this many frames in a row have found no newer one. (An old
    // report alone does not say it: when the whole app was put to sleep, the
    // first frame after it finds one, and the feeding thread is as awake as
    // the UI.)
    static constexpr uint64_t kStaleNanoseconds = 40000000ull;
    static constexpr int kQuietFrames = 2;
    // After that the UI reads for itself for a while before it offers again:
    // this long the first time, twice as long each time after, up to the
    // limit. A feeding thread that then reads for this long without standing
    // still has made up for it, and the next time counts as the first.
    static constexpr uint64_t kFirstBackoffNanoseconds = 1000000000ull;
    static constexpr uint64_t kLongestBackoffNanoseconds = 64000000000ull;
    static constexpr uint64_t kSteadyNanoseconds = 10000000000ull;

private:
    static constexpr int kRing = 16;
    static constexpr uint16_t kLongAgo = 0xFFFF;
    // What a finger's landing came to, where it is not the pad it played.
    static constexpr int32_t kLeftOnPad = -1;  // it landed on a pad and was left to the UI
    static constexpr int32_t kElsewhere = -2;  // it landed off the pads, or before this thread read

    // What the feeding thread saw at a turn, and what it did about it.
    struct Report {
        uint32_t term = 0;      // the offer it works on
        uint32_t answers = 0;   // answers given since it took that offer
        uint64_t turn = 0;      // turns taken since then
        uint64_t at = 0;        // when it looked, in nanoseconds
        uint32_t buttons = 0;   // held
        uint32_t answered = 0;  // of those: the presses it answered
        int32_t touchCount = 0;
        struct Finger {
            int32_t id = 0;
            float x = 0.0f, y = 0.0f;
            int32_t pad = kElsewhere;  // the pad this finger's landing was answered for, or one of the above
        } touches[kMaxTouches];
        struct Note {
            uint32_t micros = 0;  // when, in microseconds: wraps around, only differences mean something
            uint8_t pad = 0;
            uint8_t erase = 0;
            uint16_t sinceLook = 0;  // microseconds since the look before, kLongAgo for more or unknown
        } ring[kRing];               // the latest answers, number n at n % kRing
    };

    // Whose the reading is.
    enum Owner : uint32_t {
        kUi = 0,    // the UI thread reads for itself
        kOffered,   // ...and has offered the reading to the feeding thread
        kFeed,      // the feeding thread reads, and is between two turns
        kFeedBusy,  // ...and is in the middle of a turn
    };

    void publish(const Report& report);
    const Report* latest();  // the latest report of the current term, null while there is none
    void deliver(const Report& report);
    void offer(const RawInput& raw);

    // ---- Shared ----
    std::atomic<uint32_t> owner_{kUi};
    // What a hit means, and up to which turn of which offer the UI had caught up when it said so: all in
    // one number, so that the feeding thread never has the one without the other.
    std::atomic<uint64_t> said_{0};
    // The offer. The UI thread writes it before it offers, and the feeding thread reads it after it has
    // taken the offer. They are atomics so that nobody has to take that on trust.
    std::atomic<uint32_t> offerTerm_{0};
    std::atomic<uint32_t> offerButtons_{0};
    std::atomic<int32_t> offerTouchCount_{0};
    std::atomic<int32_t> offerTouchIds_[kMaxTouches] = {};
    // The report goes over three sheets: one the feeding thread writes on, one the UI thread reads from,
    // and one that lies between them. Whoever is done swaps their sheet for the one between, in one step.
    // So neither ever waits for the other, and a sheet is only ever in one thread's hands.
    static constexpr uint32_t kSheetMask = 3u;
    static constexpr uint32_t kFresh = 4u;  // the sheet between holds a report the UI has not had
    Report sheets_[3];
    std::atomic<uint32_t> between_{1};

    // ---- The feeding thread only ----
    Report work_;  // what it saw at its latest turn: the next report grows out of it
    uint32_t writeSheet_ = 0;
    uint64_t settleAt_ = 0;  // the UI has to have caught up with this turn before a hit is this thread's

    // ---- The UI thread only ----
    uint32_t readSheet_ = 2;
    enum class Mode { Mine, Offering, Theirs };
    Mode mode_ = Mode::Mine;
    bool wanted_ = false;
    bool tookBack_ = false;   // in this frame
    uint64_t now_ = 0;        // this frame's time...
    uint64_t before_ = 0;     // ...and that of the frame before
    uint32_t term_ = 0;       // the latest offer
    uint64_t seenTurn_ = 0;   // the turn of that term this frame goes by, 0: what the offer said
    uint64_t heardTurn_ = 0;  // the turn the frame before found
    int quiet_ = 0;           // frames in a row that found no newer one
    uint32_t delivered_ = 0;  // answers of that term the UI has been told about
    uint64_t since_ = 0;      // when the UI found that offer taken
    uint64_t notBefore_ = 0;  // no new offer before this time
    uint64_t backoff_ = kFirstBackoffNanoseconds;
    QuickSample offered_;  // what the UI had seen when it made that offer
    Answer answers_[kRing];
    int answerCount_ = 0;
    Stats stats_;
};

}  // namespace siu
