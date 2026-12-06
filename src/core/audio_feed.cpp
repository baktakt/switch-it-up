#include "core/audio_feed.h"

#include <algorithm>

namespace siu {
namespace {

// A wake-up may come this much of a tick before its place on the grid and still count for that tick.
constexpr uint64_t kEarlyShare = 8;
// The grid moves later by this share of a tick, every tick: about 500 parts in a million,
// more than two clocks of this kind ever differ.
constexpr uint64_t kCreepShare = 2048;
// After this many ticks without a wake-up nothing is left of the grid.
constexpr uint64_t kLongAway = 1000;
constexpr uint64_t kMostTicks = 1000000000;

}  // namespace

TickClock::TickClock(uint64_t period) : period_(std::max<uint64_t>(period, 1)) {}

void TickClock::reset() { started_ = false; }

int TickClock::wake(uint64_t now) {
    if (!started_ || now < tick_) {  // the first wake-up, or a clock that ran backwards
        started_ = true;
        tick_ = now;
        return 1;
    }
    const uint64_t ticks = std::max<uint64_t>(1, (now - tick_ + period_ / kEarlyShare) / period_);
    if (ticks >= kLongAway) {
        tick_ = now;
        return static_cast<int>(std::min(ticks, kMostTicks));
    }
    // Where on the grid the tick behind this wake-up was. The grid creeps later a little, so
    // that it follows a system whose ticks are longer than period_. For one whose ticks are
    // shorter, a wake-up arrives before its place on the grid and pulls the grid back at once:
    // no tick is later than its wake-up.
    const uint64_t onGrid = tick_ + ticks * (period_ + std::max<uint64_t>(period_ / kCreepShare, 1));
    tick_ = std::min(onGrid, now);
    return static_cast<int>(ticks);
}

int TickClock::passed(uint64_t now) const {
    if (!started_ || now < tick_) return 0;
    return static_cast<int>(std::min((now - tick_) / period_, kMostTicks));
}

void AudioFeed::reset(uint32_t playedSoFar) {
    now_ = 0;
    handed_ = playedSoFar;
    gaveUp_ = GaveUp::No;

    probes_ = 0;
    tries_ = 0;
    probeOut_ = false;
    probeDisturbed_ = false;
    probeAt_ = 0;
    newsDelay_ = 0;
    shortestNewsDelay_ = 0;

    ahead_ = 0;
    before_ = 0;
    added_ = 0;
    late_ = 0;
    dry_ = ~0u;
    deficit_ = 0;
    deficitFloor_ = 0;
    unexplainedLast_ = false;
    lastPlayed_ = playedSoFar;
    stalled_ = 0;
    windowTicks_ = 0;
    windowHanded_ = 0;

    holes_ = 0;
    emptyTicks_ = 0;
    lateWakes_ = 0;
    latestWake_ = 0;
    pauses_ = 0;
    raised_ = 0;
    behind_ = 0;
    early_ = 0;
    holeAt_[0] = holeAt_[1] = holeAt_[2] = 0;
    holesAtRaise_ = 0;
}

void AudioFeed::giveUp(GaveUp reason) {
    if (gaveUp_ == GaveUp::No) gaveUp_ = reason;
}

void AudioFeed::lateHandOver(int ticks) {
    if (ticks < 1) return;
    late_ = std::max(late_, ticks);
    probeDisturbed_ = true;  // a probe that left late says nothing about the news
}

int AudioFeed::step(uint32_t played, int ticks, int room) {
    if (gaveUp_ != GaveUp::No) return 0;
    ticks = std::max(1, ticks);
    room = std::max(0, room);
    now_ += static_cast<uint64_t>(ticks);

    // Pieces handed over and not reported as played. Both counters may wrap, their difference
    // does not. The feed never has more than kMostAhead on their way, and the system cannot
    // have played what it was not given: any other number is not about these pieces.
    const int32_t inFlight = static_cast<int32_t>(handed_ - played);
    if (inFlight < 0 || inFlight > kMostAhead) {
        gaveUp_ = GaveUp::Unexpected;
        return 0;
    }

    if (!measured()) return measure(inFlight, ticks, room);

    // The books. Every tick since the latest hand-over took a piece, if there was one. The
    // ticks before that hand-over arrived, should it have been late, had what was there
    // before it. The ticks after it had what was left of that, and the new pieces.
    const int late = std::min(late_, ticks);
    const int left = std::max(0, before_ - late);
    const int empty = std::max(0, late - before_) + std::max(0, ticks - late - (left + added_));
    const int expected = std::max(0, left + added_ - (ticks - late));  // what the system should have left
    // Which of the latest ticks went without: the news does not cover those ticks yet, and
    // only a tick that had a piece has taken one.
    for (int tick = std::max(1, ticks - kMostAhead + 1); tick <= ticks; ++tick) {
        const bool dry = tick <= late ? tick > before_ : tick - late > left + added_;
        dry_ = (dry_ << 1) | (dry ? 1u : 0u);
    }
    // What the system has left by its own count. Of the pieces that seem to be on their way,
    // the latest newsDelay_ - 1 ticks have taken one each without the news saying so yet,
    // unless they went without.
    int taken = 0;
    for (int tick = 0; tick < newsDelay_ - 1; ++tick) taken += (dry_ >> tick) & 1u ? 0 : 1;
    const int has = inFlight - taken;

    if (ticks >= kPause) {
        // The app was in the background or the console asleep: nobody heard that, and what
        // the system did in the meantime is not in the books. They start again from its count.
        ++pauses_;
        deficit_ = 0;
        deficitFloor_ = 0;
        unexplainedLast_ = false;
    } else {
        if (ticks > 1) {
            ++lateWakes_;
            latestWake_ = std::max(latestWake_, ticks - 1);
        }
        // The system's count against the books. More pieces left than the books say: on some
        // tick it played nothing, though by the books it had a piece to play. Fewer: it has
        // played one before the books say it could have.
        const int off = has - expected;
        if (off > 0) {
            behind_ += static_cast<uint32_t>(off);
        } else {
            early_ += static_cast<uint32_t>(-off);
        }
        deficit_ += off;
        deficitFloor_ = std::min(deficitFloor_, deficit_);
        // News that is a tick older for once looks like a piece behind, and takes itself back
        // at the next wake-up. So one piece behind is let go, and every further one is a tick
        // without sound that the books did not see coming.
        const int unexplained = std::max(0, deficit_ - deficitFloor_ - kBooksSlack);
        if (unexplained > 0) deficitFloor_ = deficit_ - kBooksSlack;
        if (empty + unexplained > 0) {
            emptyTicks_ += static_cast<uint32_t>(empty + unexplained);
            // A system that stands still for a while makes one hole, however many wake-ups it lasts.
            if (empty > 0 || !unexplainedLast_) {
                noteHole();
                if (gaveUp_ != GaveUp::No) return 0;
            }
        }
        unexplainedLast_ = unexplained > 0;
    }

    // A system that takes nothing while pieces are waiting for it is not playing at all.
    if (played == lastPlayed_ && inFlight > 0) {
        if (++stalled_ >= kStallLimit) {
            gaveUp_ = GaveUp::Stalled;
            return 0;
        }
    } else {
        stalled_ = 0;
    }
    lastPlayed_ = played;

    const int add = std::max(0, std::min(ahead_ - inFlight, room));

    // A system that plays what it gets cannot take more than one piece per tick. One that
    // asks for more is not playing them: it found something wrong with the pieces and
    // drops them, and nothing is heard.
    windowTicks_ += ticks;
    windowHanded_ += add;
    if (windowTicks_ >= kRateWindow) {
        if (windowHanded_ > windowTicks_ + kMostAhead + kRateSlack) {
            gaveUp_ = GaveUp::TooFast;
            return 0;
        }
        windowTicks_ = 0;
        windowHanded_ = 0;
    }

    handed_ += static_cast<uint32_t>(add);
    // The books go on from what the system says it has.
    before_ = std::max(0, has);
    added_ = add;
    late_ = 0;
    return add;
}

// One piece on its own: the ticks until the news says it was played are the delay of the news.
int AudioFeed::measure(int inFlight, int ticks, int room) {
    if (!probeOut_) return sendProbe(room);

    if (ticks > 1) probeDisturbed_ = true;  // a late wake-up in between: this probe says nothing
    if (inFlight > 0) {
        if (now_ - probeAt_ >= static_cast<uint64_t>(kProbeLimit)) gaveUp_ = GaveUp::NoAnswer;
        return 0;
    }

    // The probe has been played.
    probeOut_ = false;
    if (!probeDisturbed_) {
        const int delay = static_cast<int>(now_ - probeAt_);
        shortestNewsDelay_ = probes_ == 0 ? delay : std::min(shortestNewsDelay_, delay);
        newsDelay_ = std::max(newsDelay_, delay);
        ++probes_;
    }
    if (!measured()) return sendProbe(room);

    // Measured. The oldest news decides how many pieces it takes.
    if (newsDelay_ + kSpare > kMostAhead) {
        gaveUp_ = GaveUp::TooLate;
        return 0;
    }
    ahead_ = std::max(2, newsDelay_ + kSpare);
    lastPlayed_ = handed_;
    stalled_ = 0;
    const int add = std::min(ahead_, room);
    handed_ += static_cast<uint32_t>(add);
    // Nothing was on its way before these, and the latest ticks had nothing to play.
    before_ = 0;
    added_ = add;
    late_ = 0;
    dry_ = ~0u;
    deficit_ = 0;
    deficitFloor_ = 0;
    unexplainedLast_ = false;
    windowTicks_ = 0;
    windowHanded_ = add;
    return add;
}

int AudioFeed::sendProbe(int room) {
    if (room < 1) return 0;  // next time
    if (tries_ >= kProbeTries) {
        gaveUp_ = GaveUp::Unsteady;
        return 0;
    }
    ++tries_;
    late_ = 0;
    probeOut_ = true;
    probeDisturbed_ = false;
    probeAt_ = now_;
    ++handed_;
    return 1;
}

// A hole now and then is bad luck. Three within kTroubleWindow mean that the spare pieces are
// not enough: one more goes on the way, and when there is no room for more, the feed gives up.
void AudioFeed::noteHole() {
    ++holes_;
    holeAt_[holes_ % 3] = now_;
    const uint64_t third = holeAt_[(holes_ + 1) % 3];  // the oldest of the latest three
    if (holes_ - holesAtRaise_ < 3 || now_ - third > static_cast<uint64_t>(kTroubleWindow)) return;
    if (ahead_ < kMostAhead) {
        ++ahead_;
        ++raised_;
        holesAtRaise_ = holes_;
    } else {
        gaveUp_ = GaveUp::Holes;
    }
}

const char* describe(AudioFeed::GaveUp reason) {
    switch (reason) {
        case AudioFeed::GaveUp::No: break;
        case AudioFeed::GaveUp::NoAnswer: return "a piece of sound handed over was never played";
        case AudioFeed::GaveUp::Unsteady: return "the audio thread woke up late too often to measure anything";
        case AudioFeed::GaveUp::TooLate: return "the system tells too late what it has played";
        case AudioFeed::GaveUp::Stalled: return "the system stopped playing";
        case AudioFeed::GaveUp::Holes: return "the sound kept breaking up";
        case AudioFeed::GaveUp::TooFast: return "the system took the sound faster than it can play it";
        case AudioFeed::GaveUp::Unexpected: return "the system's count of what it has played made no sense";
        case AudioFeed::GaveUp::NoTicks: return "the system stopped waking the audio thread";
        case AudioFeed::GaveUp::Refused: return "the system would not take the sound";
    }
    return "";
}

}  // namespace siu
