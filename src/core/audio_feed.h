// Feeds a sound system that takes its sound in small pieces of a fixed size,
// plays one piece per tick, and tells with some delay how many it has played.
// The audio renderer of the Switch is such a system: a piece is 240 frames
// and a tick is 5 ms.
//
// The fewer pieces are on their way to such a system, the sooner a hit is
// heard. But with none to spare, one late wake-up of the audio thread is a
// hole in the sound. AudioFeed decides at every wake-up how many pieces to
// hand over, so that kSpare pieces are to spare and no more.
//
// How many pieces that takes depends on how old the system's news is: a
// piece it reports as waiting may already have been played. That delay is
// not written down anywhere, so the feed measures it first. It hands over
// one piece on its own and counts the ticks until that piece is reported as
// played, a few times over. Then it keeps that many pieces on their way,
// plus the spare ones.
//
// It also keeps count of the holes it could not prevent. A few of them make
// it keep one more piece on its way. If that is not enough, or the system
// does not behave as expected at all, it gives up, and the caller should
// use another way to play sound.
//
// The system does not say when it ran out of sound, so the feed keeps books:
// what it handed over, when, and how many ticks went by since. And it holds
// those books against the system's own count at every wake-up. A system that
// has played fewer pieces than the books say had nothing to play on a tick
// where it should have had something, or did not play what it had. Such
// ticks are holes like the others.
//
// No allocation, no locks, no I/O: this runs on the audio thread.
#pragma once

#include <cstdint>

namespace siu {

// Tells how many ticks went by between two wake-ups of the audio thread.
// The system wakes the thread once per tick, but a thread that was held up
// finds a single wake-up waiting for it however many ticks it missed. So the
// ticks are counted on a clock.
//
// The system's clock and the device's clock do not run at quite the same
// speed, and no wake-up comes at the very moment of its tick, so this keeps
// its own idea of when the latest tick was: on the grid of ticks, and never
// later than the wake-up that tick caused.
class TickClock {
public:
    // The length of a tick, in the unit of the times given to wake(). The usual: 5 ms in nanoseconds.
    explicit TickClock(uint64_t period = 5000000);

    void reset();

    // Call at every wake-up with the time on a steady clock. Returns how many
    // ticks have passed since the wake-up before: 1 when all is well, and 1
    // for the very first.
    int wake(uint64_t now);

    // How many more ticks there have been by `now`, since the tick behind the
    // latest wake-up. 0 as long as the thread is still within that tick.
    int passed(uint64_t now) const;

private:
    uint64_t period_;
    bool started_ = false;
    uint64_t tick_ = 0;  // when the tick behind the latest wake-up was, as well as that can be known
};

class AudioFeed {
public:
    static constexpr int kMostAhead = 4;         // pieces on their way at most: what the Switch holds per voice
    static constexpr int kSpare = 1;             // pieces to spare: a wake-up that is one tick late does no harm
    static constexpr int kProbes = 4;            // times the delay of the news is measured
    static constexpr int kProbeTries = 16;       // probes sent at most: one that a late wake-up disturbed is sent again
    static constexpr int kProbeLimit = 60;       // ticks to wait for a probe to be played: 0.3 s
    static constexpr int kStallLimit = 400;      // wake-ups without anything played while pieces wait: 2 s
    static constexpr int kTroubleWindow = 2000;  // three holes within these many ticks, 10 s, are too many
    static constexpr int kRateWindow = 200;      // ticks over which the pieces handed over are counted: 1 s
    static constexpr int kRateSlack = 4;         // pieces more than a window can play that are still believed
    static constexpr int kPause = 100;           // a wake-up this many ticks late is the app coming back, not a hole
    static constexpr int kBooksSlack = 1;        // pieces the system's count may be behind the books before it counts

    enum class GaveUp {
        No,
        NoAnswer,    // a piece handed over was never reported as played
        Unsteady,    // too many late wake-ups to measure anything
        TooLate,     // the news is too old for kMostAhead pieces to be enough
        Stalled,     // the system stopped playing while pieces were waiting
        Holes,       // holes in the sound even with kMostAhead pieces on their way
        TooFast,     // the system takes pieces faster than it can play them: it throws them away
        Unexpected,  // the count of played pieces is not one this feed could have caused
        NoTicks,     // set by the caller: the system stopped waking the thread
        Refused,     // set by the caller: the system would not take the pieces
    };

    AudioFeed() { reset(); }

    // Starts from nothing: the measuring comes first again. `playedSoFar` is
    // the count of played pieces the system reports before it was given any.
    void reset(uint32_t playedSoFar = 0);

    // Call at every wake-up, once the news has been fetched.
    //   played  how many pieces the system reports as played so far
    //   ticks   how many ticks have passed since the call before: 1, or more after a late wake-up
    //   room    how many pieces can be handed over now at most
    // Returns how many pieces to hand over now. While measured() is still
    // false after the call, those pieces are probes and should be silent.
    int step(uint32_t played, int ticks, int room);

    // Call after step() when the pieces it asked for reached the system so
    // late that `ticks` ticks had gone by since the wake-up: the thread was
    // held up in the middle of its work. Those ticks had to do without them.
    void lateHandOver(int ticks);

    // For what only the caller can notice. The feed hands over nothing from then on.
    void giveUp(GaveUp reason);

    bool measured() const { return probes_ >= kProbes; }
    GaveUp gaveUp() const { return gaveUp_; }

    // Pieces kept on their way, 0 until the measuring is done.
    int ahead() const { return ahead_; }
    // Ticks from handing a piece over to the news that it was played: the longest and the shortest measured.
    int newsDelay() const { return newsDelay_; }
    int shortestNewsDelay() const { return shortestNewsDelay_; }

    uint32_t handed() const { return handed_; }          // pieces handed over so far, the probes included
    uint32_t holes() const { return holes_; }            // times the system ran out of sound, or played none
    uint32_t emptyTicks() const { return emptyTicks_; }  // ticks without sound, all holes together
    uint32_t lateWakes() const { return lateWakes_; }
    int latestWake() const { return latestWake_; }  // the worst of them, in ticks
    uint32_t pauses() const { return pauses_; }
    uint32_t raised() const { return raised_; }  // times a piece more was put on the way
    // The system's count against the books, summed over all wake-ups: pieces it should have
    // played by then and had not, and pieces it had played before the books say it could
    // have. Both are 0 for a system that works the way core/pretend_renderer.h says.
    uint32_t behind() const { return behind_; }
    uint32_t early() const { return early_; }

private:
    int measure(int inFlight, int ticks, int room);
    int sendProbe(int room);
    void noteHole();

    uint64_t now_;     // ticks since reset()
    uint32_t handed_;  // pieces handed over so far, counted the way the system counts the played ones
    GaveUp gaveUp_;

    // Measuring
    int probes_;  // measurements that count
    int tries_;   // probes sent
    bool probeOut_;
    bool probeDisturbed_;
    uint64_t probeAt_;
    int newsDelay_;
    int shortestNewsDelay_;

    // Running
    int ahead_;
    // The latest hand-over: what the system still had before it, how many pieces it
    // brought, and how many ticks late it came.
    int before_;
    int added_;
    int late_;
    uint32_t dry_;  // bit 0: the latest tick had nothing to play, bit 1: the one before it, and so on
    // How far the system's count has fallen behind the books, all wake-ups together, and how
    // much of that is settled: the lowest it has been, moved up by every tick without sound
    // that came of it.
    int32_t deficit_;
    int32_t deficitFloor_;
    bool unexplainedLast_;  // the wake-up before this one found the system further behind
    uint32_t lastPlayed_;
    int stalled_;
    int64_t windowTicks_;
    int64_t windowHanded_;

    uint32_t holes_;
    uint32_t emptyTicks_;
    uint32_t lateWakes_;
    int latestWake_;
    uint32_t pauses_;
    uint32_t raised_;
    uint32_t behind_;
    uint32_t early_;
    uint64_t holeAt_[3];  // when the latest three holes were
    uint32_t holesAtRaise_;
};

// Why a feed gave up, as a few words for the log. Empty for GaveUp::No.
const char* describe(AudioFeed::GaveUp reason);

}  // namespace siu
