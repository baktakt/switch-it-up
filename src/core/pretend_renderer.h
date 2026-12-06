// A model of the audio renderer of the Switch, as far as feeding it goes:
// what core/audio_feed.h is written against. It is here for two reasons. The
// tests run the feed against it, and platform_desktop.cpp can put it in the
// place of the console's sound system, so that the code around the feed can
// be tried on a computer. It plays nothing.
//
// What the model says. Every tick, the renderer
//   1. makes known what it had played by then: the news an update brings back,
//   2. takes in the pieces it was told about since the tick before, and plays one,
//   3. wakes the app.
// So a piece handed over after the wake-up of tick k is played by tick k + 1
// at the earliest, and the update after tick k + 2 is the first to say so.
#pragma once

#include <algorithm>
#include <cstdint>

namespace siu {

class PretendRenderer {
public:
    enum class Fault {
        None,
        Deaf,      // takes pieces and never plays one
        Stops,     // plays for kStopsAfter ticks and then no more
        Swallows,  // "plays" all it has at every tick: what a renderer does with pieces it cannot read
        Skips,     // plays nothing at every kSkipsEvery-th tick, whatever it has
        Wavers,    // its news is a tick older than usual at some ticks, no telling which
    };
    static constexpr int kMostStale = 4;
    static constexpr int kStopsAfter = 600;
    static constexpr int kSkipsEvery = 150;

    // `staleness`: how many ticks older than in the model above the news is.
    // `countFrom`: what its count of played pieces starts at.
    // `chance`: where the dice of Fault::Wavers start.
    explicit PretendRenderer(int staleness = 0, Fault fault = Fault::None, uint32_t countFrom = 0, uint32_t chance = 1)
        : staleness_(std::max(0, std::min(staleness, kMostStale))),
          fault_(fault),
          played_(countFrom),
          news_(countFrom),
          chance_(chance) {
        for (uint32_t& past : past_) past = countFrom;
    }

    // One tick: steps 1 and 2.
    void tick() {
        for (int i = kMostStale; i > 0; --i) past_[i] = past_[i - 1];
        past_[0] = played_;
        int stale = staleness_;
        if (fault_ == Fault::Wavers && stale < kMostStale) {
            chance_ = chance_ * 1664525u + 1013904223u;
            stale += static_cast<int>((chance_ >> 16) & 1u);
        }
        news_ = past_[stale];

        waiting_ += arriving_;
        arriving_ = 0;
        bool plays = fault_ != Fault::Deaf;
        if (fault_ == Fault::Stops && ticks_ >= static_cast<uint64_t>(kStopsAfter)) plays = false;
        if (fault_ == Fault::Skips && ticks_ % static_cast<uint64_t>(kSkipsEvery) == kSkipsEvery - 1u) plays = false;
        if (plays && waiting_ > 0) {
            const int take = fault_ == Fault::Swallows ? waiting_ : 1;
            for (int i = 0; i < take; ++i) {
                const int waited = static_cast<int>(ticks_ + 1 - handedAt_[first_ % kRing]);
                ++first_;
                shortestWait_ = waits_ == 0 ? waited : std::min(shortestWait_, waited);
                longestWait_ = std::max(longestWait_, waited);
                ++waits_;
            }
            waiting_ -= take;
            played_ += static_cast<uint32_t>(take);
        } else if (countEmpty_) {
            ++emptyTicks_;
        }
        ++ticks_;
    }

    // An update that brings these many new pieces.
    void handOver(int pieces) {
        for (int i = 0; i < pieces; ++i)
            handedAt_[(first_ + static_cast<uint32_t>(waiting_ + arriving_ + i)) % kRing] = ticks_;
        arriving_ += pieces;
    }

    // What an update brings back: how many pieces were played, as far as the renderer tells.
    uint32_t news() const { return news_; }

    // What a test wants to know and the app cannot.
    uint32_t played() const { return played_; }
    int waiting() const { return waiting_ + arriving_; }
    uint64_t ticks() const { return ticks_; }
    // Ticks without a piece to play, counted while this is switched on.
    void countEmptyTicks(bool on) { countEmpty_ = on; }
    uint32_t emptyTicks() const { return emptyTicks_; }
    // Ticks from handing a piece over to playing it, over all pieces since forgetWaits().
    int shortestWait() const { return shortestWait_; }
    int longestWait() const { return longestWait_; }
    void forgetWaits() {
        waits_ = 0;
        shortestWait_ = longestWait_ = 0;
    }

private:
    static constexpr uint32_t kRing = 64;

    int staleness_;
    Fault fault_;
    uint64_t ticks_ = 0;
    uint32_t played_;
    uint32_t news_;
    uint32_t chance_;
    uint32_t past_[kMostStale + 1];  // what had been played at the latest ticks, the newest first
    int waiting_ = 0;                // pieces it knows about
    int arriving_ = 0;               // pieces handed over since the latest tick
    uint64_t handedAt_[kRing] = {};  // how many ticks had run when each waiting piece was handed over
    uint32_t first_ = 0;             // the place of the oldest waiting piece in handedAt_
    bool countEmpty_ = false;
    uint32_t emptyTicks_ = 0;
    uint32_t waits_ = 0;
    int shortestWait_ = 0;
    int longestWait_ = 0;
};

}  // namespace siu
