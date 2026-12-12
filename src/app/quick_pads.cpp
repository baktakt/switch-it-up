#include "app/quick_pads.h"

#include <algorithm>

namespace siu {
namespace {

// What the UI says, in one number: what a hit means in the lowest four bits, then forty bits for the turn
// it has caught up with, and twenty for the offer that turn belongs to. At 200 turns a second forty bits
// last for longer than any console, and an offer is only ever held against the one before.
constexpr uint64_t kSaidShowing = 1u << 0;
constexpr uint64_t kSaidRecordLatch = 1u << 1;
constexpr int kSaidBankShift = 2;
constexpr int kSaidTurnShift = 4;
constexpr int kSaidTermShift = 44;
constexpr uint64_t kSaidBankMask = 3u;
constexpr uint64_t kSaidTurnMask = (1ull << (kSaidTermShift - kSaidTurnShift)) - 1;
constexpr uint64_t kSaidTermMask = (1ull << (64 - kSaidTermShift)) - 1;
static_assert(kNumBanks <= 4, "the bank has two bits in what the UI says");

// The buttons a hit is made of: the eight that play the pads, and the two that say how.
constexpr uint32_t hitButtons() {
    uint32_t all = Button::ZL | Button::ZR;
    for (int i = 0; i < padgrid::kNumButtons; ++i) all |= padgrid::kButtons[i];
    return all;
}
constexpr uint32_t kHitButtons = hitButtons();

uint32_t microseconds(uint64_t nanoseconds) { return static_cast<uint32_t>(nanoseconds / 1000u); }

int touchesIn(int count) { return std::max(0, std::min(count, kMaxTouches)); }

// The pad a finger's landing was answered for, the way the UI is told: -1 for none.
int answeredPad(int32_t pad) { return pad >= 0 ? pad : -1; }

// The thread that feeds the sound must not wait for a lock, and that includes one hidden in an atomic.
static_assert(std::atomic<uint64_t>::is_always_lock_free, "the UI's word has to fit in one lock-free atomic");
static_assert(std::atomic<uint32_t>::is_always_lock_free, "the shared numbers have to be lock-free atomics");

}  // namespace

// ---------------------------------------------------------------------------
// The report
// ---------------------------------------------------------------------------

// The feeding thread fills in the sheet that is its own and swaps it for the one between. The UI thread
// swaps its sheet for the one between whenever that one is fresh. A swap is one step, so a sheet is in one
// thread's hands at any time, and the swaps themselves put the writing and the reading in order.
void QuickPads::publish(const Report& report) {
    sheets_[writeSheet_] = report;
    writeSheet_ = between_.exchange(writeSheet_ | kFresh) & kSheetMask;
}

const QuickPads::Report* QuickPads::latest() {
    if (between_.load() & kFresh) readSheet_ = between_.exchange(readSheet_) & kSheetMask;
    const Report& report = sheets_[readSheet_];
    return report.term == term_ ? &report : nullptr;  // a report of an earlier term says nothing about this one
}

// ---------------------------------------------------------------------------
// The UI thread
// ---------------------------------------------------------------------------

void QuickPads::beforeRead(uint64_t nanoseconds, bool wanted) {
    before_ = now_;
    now_ = nanoseconds;
    wanted_ = wanted;
    tookBack_ = false;
    answerCount_ = 0;

    if (mode_ == Mode::Offering) {
        uint32_t expected = kOffered;
        if (owner_.compare_exchange_strong(expected, kUi)) {
            mode_ = Mode::Mine;  // nobody took the offer: the UI goes on reading
        } else {
            mode_ = Mode::Theirs;
            delivered_ = 0;
            heardTurn_ = 0;
            quiet_ = 0;
            since_ = nanoseconds;
            ++stats_.terms;
        }
    }
    if (mode_ != Mode::Theirs) return;

    // Is the feeding thread still at it, and should it be?
    const Report* report = latest();
    const uint64_t turn = report ? report->turn : 0;
    quiet_ = turn == heardTurn_ ? std::min(quiet_ + 1, kQuietFrames) : 0;
    heardTurn_ = turn;
    const uint64_t heardAt = report ? report->at : since_;
    const bool stale = quiet_ >= kQuietFrames && nanoseconds > heardAt + kStaleNanoseconds;
    if (wanted && !stale) return;
    uint32_t expected = kFeed;
    if (!owner_.compare_exchange_strong(expected, kUi)) return;  // in the middle of a turn: the next frame asks again
    mode_ = Mode::Mine;
    tookBack_ = true;
    if (wanted) {
        // It stood still. It gets the reading offered again, but not at once, and less and less often,
        // unless it had been reading well for a good while.
        ++stats_.takenBack;
        if (nanoseconds - since_ >= kSteadyNanoseconds) backoff_ = kFirstBackoffNanoseconds;
        notBefore_ = nanoseconds + backoff_;
        backoff_ = std::min(backoff_ * 2, kLongestBackoffNanoseconds);
    }
}

void QuickPads::afterRead(RawInput& raw) {
    raw.answeredButtons = 0;
    seenTurn_ = 0;
    if (mode_ == Mode::Theirs) {
        if (const Report* report = latest()) {
            raw.buttons = report->buttons;
            raw.answeredButtons = report->answered;
            raw.touchCount = touchesIn(report->touchCount);
            for (int i = 0; i < raw.touchCount; ++i) {
                const Report::Finger& finger = report->touches[i];
                raw.touches[i].id = finger.id;
                raw.touches[i].x = finger.x;
                raw.touches[i].y = finger.y;
                raw.touches[i].quickPad = answeredPad(finger.pad);
            }
            deliver(*report);
            seenTurn_ = report->turn;
        } else {
            // It has taken the offer and not reported yet. What the device shows now is its to judge: for this
            // frame nothing has changed since the offer.
            raw.buttons = offered_.buttons;
            raw.touchCount = offered_.touchCount;
            for (int i = 0; i < raw.touchCount; ++i) raw.touches[i] = offered_.touches[i];
        }
        return;
    }

    if (tookBack_) {
        // The UI read the device after it took the reading back, so what it read is newer than the last
        // report. What that report answered and the UI has not seen before must not be answered again.
        if (const Report* report = latest()) {
            raw.answeredButtons = report->answered & raw.buttons;
            const int reported = touchesIn(report->touchCount);
            for (int i = 0; i < touchesIn(raw.touchCount); ++i) {
                for (int j = 0; j < reported; ++j) {
                    if (report->touches[j].id == raw.touches[i].id)
                        raw.touches[i].quickPad = answeredPad(report->touches[j].pad);
                }
            }
            deliver(*report);
        }
    }
    if (wanted_ && now_ >= notBefore_) offer(raw);
}

void QuickPads::caughtUp(bool padsShowing, int bank, bool recordLatch) {
    const uint64_t wrapped = static_cast<uint64_t>(((bank % kNumBanks) + kNumBanks) % kNumBanks);
    said_.store((padsShowing ? kSaidShowing : 0u) | (recordLatch ? kSaidRecordLatch : 0u) |
                (wrapped << kSaidBankShift) | ((seenTurn_ & kSaidTurnMask) << kSaidTurnShift) |
                ((term_ & kSaidTermMask) << kSaidTermShift));
}

// Passes on the answers the UI has not been told about yet.
void QuickPads::deliver(const Report& report) {
    // More than fit in the report since the frame before: the oldest are gone. They did sound.
    const uint32_t waiting = report.answers - delivered_;
    if (waiting > static_cast<uint32_t>(kRing)) {
        stats_.hits += waiting - kRing;
        delivered_ = report.answers - kRing;
    }
    const uint32_t nowMicros = microseconds(now_);
    const uint64_t sinceFrame = (now_ - before_) / 1000u;  // microseconds since the frame before looked
    while (delivered_ != report.answers && answerCount_ < kRing) {
        const Report::Note& note = report.ring[delivered_ % kRing];
        ++delivered_;
        Answer& answer = answers_[answerCount_++];
        answer.pad = note.pad;
        answer.erase = note.erase != 0;
        if (answer.erase) {
            ++stats_.clears;
            continue;
        }
        ++stats_.hits;
        // How long this hit would have waited for this frame, if the frame had been the first to see it.
        // That is certain when the feeding thread's look before the hit was no earlier than the frame
        // before: then the press came after that frame had looked. The clock in a note wraps around, and
        // a note can be a moment younger than the frame's own time, which counts as no wait.
        const uint32_t early = nowMicros - note.micros;
        if (early >= 0x80000000u || note.sinceLook == kLongAgo) continue;
        if (static_cast<uint64_t>(early) + note.sinceLook > sinceFrame) continue;
        ++stats_.sooner;
        stats_.soonerSum += early;
        stats_.soonest = std::max(stats_.soonest, early);
    }
}

// Hands the reading to the feeding thread, if it comes by before the next frame. What the UI has seen up
// to here goes along: the feeding thread counts as new only what comes after it.
void QuickPads::offer(const RawInput& raw) {
    offered_.buttons = raw.buttons;
    offered_.touchCount = touchesIn(raw.touchCount);
    for (int i = 0; i < offered_.touchCount; ++i) {
        offered_.touches[i] = raw.touches[i];
        offered_.touches[i].quickPad = -1;  // whatever it was answered with, the UI has been told
    }
    offerButtons_.store(offered_.buttons);
    offerTouchCount_.store(offered_.touchCount);
    for (int i = 0; i < offered_.touchCount; ++i) offerTouchIds_[i].store(offered_.touches[i].id);
    offerTerm_.store(++term_);
    owner_.store(kOffered);
    mode_ = Mode::Offering;
}

// ---------------------------------------------------------------------------
// The thread that feeds the sound
// ---------------------------------------------------------------------------

bool QuickPads::beginTurn() {
    uint32_t owner = owner_.load();
    if (owner == kOffered) {
        if (!owner_.compare_exchange_strong(owner, kFeedBusy)) return false;  // taken away this instant
        // The offer is taken, and the UI does not touch it any more. This thread starts from what the UI
        // had seen: nothing of that is a new press. Where those fingers landed it cannot know.
        work_ = Report();
        work_.term = offerTerm_.load();
        work_.buttons = offerButtons_.load();
        work_.touchCount = touchesIn(offerTouchCount_.load());
        for (int i = 0; i < work_.touchCount; ++i) work_.touches[i].id = offerTouchIds_[i].load();
        settleAt_ = 0;  // the UI has to have done what follows from all that, and no more
        return true;
    }
    if (owner == kFeed) return owner_.compare_exchange_strong(owner, kFeedBusy);
    return false;
}

int QuickPads::turn(const QuickSample& now, uint64_t nanoseconds, bool recording, Hit* hits) {
    const uint64_t said = said_.load();
    ++work_.turn;
    const bool showing = (said & kSaidShowing) != 0;
    const bool latch = (said & kSaidRecordLatch) != 0;
    const int first = static_cast<int>((said >> kSaidBankShift) & kSaidBankMask) * kPadsPerBank;
    // What the two shoulder buttons mean, the way App::update() has it.
    const bool zl = (now.buttons & Button::ZL) != 0;
    const bool zr = (now.buttons & Button::ZR) != 0;
    const bool erase = zl && zr;
    const bool record = latch || (zr && !zl);

    // How long ago this thread looked before. Unknown at the first turn after an offer: the UI looked then.
    const uint64_t sinceLook = work_.at != 0 && nanoseconds > work_.at ? (nanoseconds - work_.at) / 1000u : kLongAgo;

    int count = 0;
    const auto answer = [&](int pad, float velocity) {
        if (!erase && count < kMaxHits) {
            hits[count].pad = pad;
            hits[count].velocity = velocity;
            hits[count].record = record;
            ++count;
        }
        Report::Note& note = work_.ring[work_.answers % kRing];
        note.micros = microseconds(nanoseconds);
        note.pad = static_cast<uint8_t>(pad);
        note.erase = erase ? 1 : 0;
        note.sinceLook = static_cast<uint16_t>(std::min<uint64_t>(sinceLook, kLongAgo));
        ++work_.answers;
    };

    // First what is new and is not a hit. That is the UI's, and it may change what a hit means: another
    // button that went down or up, a finger that landed off the pads, or one that left from there.
    const uint32_t down = now.buttons & ~work_.buttons;
    bool others = ((now.buttons ^ work_.buttons) & ~kHitButtons) != 0;
    Report::Finger fingers[kMaxTouches];
    int landedOn[kMaxTouches];  // for a finger that landed on a pad: which pad of the bank, -1 for any other
    const int touchCount = touchesIn(now.touchCount);
    for (int i = 0; i < touchCount; ++i) {
        const RawInput::Point& point = now.touches[i];
        Report::Finger& finger = fingers[i];
        finger.id = point.id;
        finger.x = point.x;
        finger.y = point.y;
        landedOn[i] = -1;
        bool known = false;
        for (int j = 0; j < work_.touchCount && !known; ++j) {
            if (work_.touches[j].id != point.id) continue;
            known = true;
            finger.pad = work_.touches[j].pad;  // it keeps what its landing came to
        }
        if (known) continue;
        landedOn[i] = showing ? padgrid::at(point.x, point.y) : -1;
        finger.pad = landedOn[i] >= 0 ? kLeftOnPad : kElsewhere;
        if (landedOn[i] < 0) others = true;
    }
    for (int j = 0; j < work_.touchCount && !others; ++j) {
        if (work_.touches[j].pad != kElsewhere) continue;
        bool still = false;
        for (int i = 0; i < touchCount && !still; ++i) still = now.touches[i].id == work_.touches[j].id;
        others = !still;
    }

    // A hit is this thread's to answer when the UI has caught up with everything of that kind, so that
    // its map says what a hit means now, and when the UI would do the same with it.
    const bool caught = (said >> kSaidTermShift) == (work_.term & kSaidTermMask) &&
                        ((said >> kSaidTurnShift) & kSaidTurnMask) >= settleAt_;
    const bool mine = showing && caught && !others && (erase || record == recording);
    bool left = false;  // a hit was left to the UI

    // Buttons: a hold that ended takes its mark along, one that began may get one.
    work_.answered &= now.buttons;
    for (int i = 0; i < padgrid::kNumButtons; ++i) {
        if (!(down & padgrid::kButtons[i])) continue;
        if (!mine) {
            left = true;
            continue;
        }
        answer(first + (zl ? padgrid::kShiftedBy : 0) + i, 1.0f);
        work_.answered |= padgrid::kButtons[i];
    }
    work_.buttons = now.buttons;

    // Fingers that landed on a pad.
    for (int i = 0; i < touchCount; ++i) {
        if (landedOn[i] < 0) continue;
        if (!mine) {
            left = true;
            continue;
        }
        fingers[i].pad = first + landedOn[i];
        answer(fingers[i].pad, padgrid::velocityAt(landedOn[i], now.touches[i].x, now.touches[i].y));
    }
    work_.touchCount = touchCount;
    for (int i = 0; i < touchCount; ++i) work_.touches[i] = fingers[i];

    // Whatever was left to the UI at this turn, the UI has to get to before the next hit is answered here:
    // it may change what that hit means, and a hit that was left must not sound after one that came later.
    if (others || left) settleAt_ = work_.turn;

    work_.at = nanoseconds;
    publish(work_);
    owner_.store(kFeed);  // the turn is over: from here the UI may take the reading back
    return count;
}

}  // namespace siu
