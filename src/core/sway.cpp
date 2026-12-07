#include "core/sway.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/config.h"
#include "core/dsp.h"

namespace siu {
namespace sway {
namespace {

// The order is what project files store: add new ones at the end.
enum Shape : int { Plain, Rich, Open };

const char* const kShapeNames[kNumShapes] = {"plain", "rich", "open"};
const char* const kChordSoundNames[kNumChordSounds] = {"warm", "hollow", "organ", "glass"};
const char* const kNoteSoundNames[kNumNoteSounds] = {"harp", "pick", "felt", "keys", "glow"};
const char* const kArpNames[kNumArps] = {"off", "up", "down", "bounce", "scatter"};
const char* const kPaceNames[kNumPaces] = {"4th", "8th", "16th"};

// A slot stands on a note of the scale.
struct Slot {
    int8_t degree;
    uint8_t flags;
};
// Home again in its other colour: open where the chords are plain or rich, plain where they are open.
// Among rich chords it keeps a seventh, so that all eight have four notes and the reeds stay where they are.
constexpr uint8_t kOtherColour = 1;
// Where the scale has no third above a note, the second and the fourth are equally far: take the fourth.
constexpr uint8_t kUpper = 2;

// Down, left, up, right, and then the shade of each. A shade shares two of
// its three notes with the chord it stands behind, so the two layers of the
// d-pad feel like one.
// clang-format off
const Slot kSlots[drift::kNumScales][kNumChords] = {
    /* major       */ {{0, 0}, {3, 0}, {5, 0}, {4, 0},  {0, kOtherColour}, {1, 0},      {2, 0}, {6, 0}},
    /* minor       */ {{0, 0}, {5, 0}, {2, 0}, {6, 0},  {0, kOtherColour}, {3, 0},      {4, 0}, {1, 0}},
    /* dorian      */ {{0, 0}, {3, 0}, {2, 0}, {6, 0},  {0, kOtherColour}, {5, 0},      {4, 0}, {1, 0}},
    /* lydian      */ {{0, 0}, {1, 0}, {5, 0}, {4, 0},  {0, kOtherColour}, {6, 0},      {3, 0}, {2, 0}},
    /* mixolydian  */ {{0, 0}, {3, 0}, {5, 0}, {6, 0},  {0, kOtherColour}, {1, 0},      {2, 0}, {4, 0}},
    /* phrygian    */ {{0, 0}, {1, 0}, {2, 0}, {6, 0},  {0, kOtherColour}, {3, 0},      {5, 0}, {4, 0}},
    /* penta major */ {{0, 0}, {1, 0}, {4, 0}, {3, 0},  {0, kOtherColour}, {1, kUpper}, {2, 0}, {3, kUpper}},
    /* penta minor */ {{0, 0}, {2, 0}, {1, 0}, {4, 0},  {0, kOtherColour}, {2, kUpper}, {3, 0}, {4, kUpper}},
};
// clang-format on

// What a chord is called, by the semitones of its notes above the root.
struct Suffix {
    uint16_t intervals;
    const char* text;
};

constexpr uint16_t bits(int a, int b, int c = 0) {
    return static_cast<uint16_t>((1u << a) | (1u << b) | (c > 0 ? 1u << c : 0u));
}

const Suffix kSuffixes[] = {
    {bits(4, 7), ""},         {bits(3, 7), "m"},         {bits(3, 6), "dim"},          {bits(4, 8), "aug"},
    {bits(2, 7), "sus2"},     {bits(5, 7), "sus4"},      {bits(5, 10), "7sus4"},       {bits(4, 7, 11), "maj7"},
    {bits(4, 7, 10), "7"},    {bits(3, 7, 10), "m7"},    {bits(3, 6, 10), "m7b5"},     {bits(4, 7, 9), "6"},
    {bits(3, 7, 9), "m6"},    {bits(2, 7, 10), "7sus2"}, {bits(5, 7, 10), "7sus4"},    {bits(2, 7, 9), "6sus2"},
    {bits(5, 7, 9), "6sus4"}, {bits(2, 4, 7), "add9"},   {bits(2, 7, 11), "maj7sus2"}, {bits(5, 7, 11), "maj7sus4"},
};

int wrap12(int value) { return ((value % 12) + 12) % 12; }

const char* suffixFor(const Chord& chord, int root) {
    uint16_t mask = 0;
    for (int i = 0; i < chord.count; ++i) {
        const int interval = wrap12(chord.tones[i] - root);
        if (interval != 0) mask = static_cast<uint16_t>(mask | (1u << interval));
    }
    for (const Suffix& suffix : kSuffixes) {
        if (suffix.intervals == mask) return suffix.text;
    }
    return nullptr;
}

void append(char* target, size_t size, const char* text) {
    size_t length = std::strlen(target);
    while (*text != '\0' && length + 1 < size) target[length++] = *text++;
    target[length] = '\0';
}

void nameChord(Chord& chord) {
    chord.name[0] = '\0';
    const int root = chord.tones[0];
    if (const char* suffix = suffixFor(chord, root)) {
        append(chord.name, sizeof(chord.name), drift::keyName(root));
        append(chord.name, sizeof(chord.name), suffix);
        return;
    }
    // No name of its own: it is another chord with this note under it. The
    // note that stands where the fifth would be is the likeliest owner.
    const int order[kMaxChordNotes - 1] = {2, 1, 3};
    for (int index : order) {
        if (index >= chord.count) continue;
        if (const char* suffix = suffixFor(chord, chord.tones[index])) {
            append(chord.name, sizeof(chord.name), drift::keyName(chord.tones[index]));
            append(chord.name, sizeof(chord.name), suffix);
            append(chord.name, sizeof(chord.name), "/");
            append(chord.name, sizeof(chord.name), drift::keyName(root));
            return;
        }
    }
    append(chord.name, sizeof(chord.name), drift::keyName(root));
    append(chord.name, sizeof(chord.name), "?");
}

// The lowest note at or above `low` that is the note `tone` of the octave.
int foldUp(int tone, int low) { return low + wrap12(tone - low); }

template <size_t N>
const char* nameAt(const char* const (&names)[N], int index) {
    return names[std::max(0, std::min(static_cast<int>(N) - 1, index))];
}

}  // namespace

const char* shapeName(int index) { return nameAt(kShapeNames, index); }
const char* chordSoundName(int index) { return nameAt(kChordSoundNames, index); }
const char* noteSoundName(int index) { return nameAt(kNoteSoundNames, index); }
const char* arpName(int index) { return nameAt(kArpNames, index); }
const char* paceName(int index) { return nameAt(kPaceNames, index); }

Chord chord(int key, int scaleIndex, int shape, int slot) {
    scaleIndex = std::max(0, std::min(drift::kNumScales - 1, scaleIndex));
    slot = std::max(0, std::min(kNumChords - 1, slot));
    shape = std::max(0, std::min(kNumShapes - 1, shape));
    const drift::Scale& s = drift::scale(scaleIndex);
    const Slot& entry = kSlots[scaleIndex][slot];
    const int root = s.semitones[entry.degree];
    const bool seventh = shape == Rich;  // a rich chord has a seventh on top, in whatever colour it comes
    if ((entry.flags & kOtherColour) != 0) shape = shape == Open ? Plain : Open;
    const bool upper = (entry.flags & kUpper) != 0;

    // The other notes of the scale, as semitones above the root.
    int above[drift::kMaxScaleNotes] = {};
    int others = 0;
    for (int i = 0; i < s.count; ++i) {
        if (i != entry.degree) above[others++] = wrap12(s.semitones[i] - root);
    }
    const auto has = [&](int interval) {
        for (int i = 0; i < others; ++i) {
            if (above[i] == interval) return true;
        }
        return false;
    };
    // The note of the scale closest to `target` semitones above the root.
    // Of two that are equally far the lower one wins, unless asked otherwise.
    const auto closest = [&](float target, bool preferUpper, int takenA, int takenB) {
        int best = -1;
        for (int i = 0; i < others; ++i) {
            const int interval = above[i];
            if (interval == takenA || interval == takenB) continue;
            if (best < 0) {
                best = interval;
                continue;
            }
            const float distance = std::fabs(static_cast<float>(interval) - target);
            const float bestDistance = std::fabs(static_cast<float>(best) - target);
            const bool better = distance < bestDistance ||
                                (distance == bestDistance && (preferUpper ? interval > best : interval < best));
            if (better) best = interval;
        }
        return best < 0 ? 7 : best;
    };

    int intervals[kMaxChordNotes] = {};
    int count = 1;
    if (shape == Open) {
        if (has(7)) {
            // No third: the second where it is a whole tone away, else the fourth.
            int second = has(2) ? 2 : closest(5.0f, false, -1, -1);
            if (upper && has(5)) second = 5;
            intervals[count++] = second;
            intervals[count++] = 7;
            if (seventh) intervals[count++] = closest(10.5f, false, second, 7);
        } else {
            // No fifth to lean on either: a stack of fourths.
            intervals[count++] = has(5) ? 5 : closest(5.0f, false, -1, -1);
            intervals[count] = has(10) ? 10 : closest(10.0f, false, intervals[1], -1);
            ++count;
        }
    } else {
        // A third and a fifth, as the scale has them. Halfway between a minor
        // and a major third is 3.5 semitones.
        const int third = closest(3.5f, upper, -1, -1);
        const int fifth = closest(7.0f, false, third, -1);
        intervals[count++] = third;
        intervals[count++] = fifth;
        if (seventh) intervals[count++] = closest(10.5f, false, third, fifth);
    }

    Chord result;
    result.count = count;
    for (int i = 0; i < count; ++i) result.tones[i] = static_cast<int8_t>(wrap12(key + root + intervals[i]));
    nameChord(result);
    return result;
}

int stringNote(const Chord& chord, int key, int octave, int string) {
    const int count = std::min(chord.count, kMaxChordNotes);
    if (count <= 0) return drift::droneRoot(key, octave);
    const int low = drift::droneRoot(key, octave);
    // The notes of the chord in the octave above the key note, lowest first.
    int notes[kMaxChordNotes] = {};
    for (int i = 0; i < count; ++i) {
        const int note = foldUp(chord.tones[i], low);
        int at = i;
        for (; at > 0 && notes[at - 1] > note; --at) notes[at] = notes[at - 1];
        notes[at] = note;
    }
    string = std::max(0, std::min(kNumStrings - 1, string));
    return notes[string % count] + 12 * (string / count);
}

bool stringIsRoot(const Chord& chord, int key, int octave, int string) {
    return chord.count > 0 && wrap12(stringNote(chord, key, octave, string)) == chord.tones[0];
}

int padNotes(const Chord& chord, int key, int octave, int lift, int* notes) {
    const int tones = std::min(chord.count, kMaxChordNotes);
    if (tones <= 0) return 0;
    const int low = drift::droneRoot(key, octave);
    lift = std::max(-kMaxLift, std::min(kMaxLift, lift));
    int count = 0;
    notes[count++] = foldUp(chord.tones[0], low - 5);  // the bass: the root, close to the key note
    for (int i = 0; i < tones; ++i) {
        const int note = foldUp(chord.tones[i], low + 7 + lift);
        bool known = false;
        for (int n = 0; n < count; ++n) known = known || notes[n] == note;
        if (!known) notes[count++] = note;
    }
    return count;
}

}  // namespace sway

namespace {

using namespace sway;
using namespace dsp;

enum ChordSound : int { Warm, Hollow, Organ, Glass };
enum NoteSound : int { Harp, Pick, Felt, Keys, Glow };
enum ArpMode : int { ArpOff, ArpUp, ArpDown, ArpBounce, ArpScatter };

constexpr int kLineSize = 1024;         // per string, a power of two: room for one turn of the lowest note
constexpr int kWobbleSize = 512;        // per channel, a power of two
constexpr int kEchoSize = 65536;        // per channel, a power of two: a dotted eighth at the slowest tempo
constexpr float kWobbleRate = 5.6f;     // turns per second
constexpr float kWobbleFrames = 26.0f;  // at full shimmer the pitch swings about a third of a semitone each way
constexpr int kHighestNote = 108;       // above this a string is a few samples long and no longer a string
constexpr int kNever = 1 << 30;

// Where a step sits in the bar, in steps: the same as the sequencer's clock.
double stepTime(int index, double swing) {
    if (index % 2 == 0) return static_cast<double>(index);
    return static_cast<double>(index - 1) + 2.0 * swing;
}

int wrapIndex(int index, int count) { return ((index % count) + count) % count; }

float clampUnit(float value, float low, float high) { return value > low ? (value < high ? value : high) : low; }

// Reads a delay line `delay` frames behind `write`, between two frames.
inline float readLine(const float* line, int mask, int write, float delay) {
    const int whole = static_cast<int>(delay);
    const float fraction = delay - static_cast<float>(whole);
    const float a = line[(write - whole) & mask];
    const float b = line[(write - whole - 1) & mask];
    return a + (b - a) * fraction;
}

}  // namespace

Sway::Sway(const Drift& drift) : drift_(drift) {
    buildSineTable();
    for (auto& count : stringTriggers_) count.store(0, std::memory_order_relaxed);
    for (auto& value : stringVelocities_) value.store(0.0f, std::memory_order_relaxed);
    lines_.assign(static_cast<size_t>(kPluckVoices) * kLineSize, 0.0f);
    wobble_.assign(static_cast<size_t>(2) * kWobbleSize, 0.0f);
    echoLines_.assign(static_cast<size_t>(2) * kEchoSize, 0.0f);
    // Every chord voice is a little out of tune with itself in its own way.
    for (int v = 0; v < kPadVoices; ++v) {
        pad_[static_cast<size_t>(v)].detune = 1.0024f + 0.0006f * static_cast<float>(v % 4);
        pad_[static_cast<size_t>(v)].phaseA = random();
        pad_[static_cast<size_t>(v)].phaseB = random();
    }
}

// ---- Settings -------------------------------------------------------------------

void Sway::setOctave(int octave) { octave_.store(clampInt(octave, kMinOctave, kMaxOctave)); }
int Sway::octave() const { return octave_.load(); }
void Sway::setShape(int index) { shape_.store(wrapIndex(index, kNumShapes)); }
int Sway::shape() const { return shape_.load(); }
void Sway::setChordSound(int index) { chordSound_.store(wrapIndex(index, kNumChordSounds)); }
int Sway::chordSound() const { return chordSound_.load(); }
void Sway::setChordLevel(int level) { chordLevel_.store(clampInt(level, 0, kMaxLevel)); }
int Sway::chordLevel() const { return chordLevel_.load(); }
void Sway::setNoteSound(int index) { noteSound_.store(wrapIndex(index, kNumNoteSounds)); }
int Sway::noteSound() const { return noteSound_.load(); }
void Sway::setTone(int tone) { tone_.store(clampInt(tone, 0, kMaxLevel)); }
int Sway::tone() const { return tone_.load(); }
void Sway::setEcho(int echo) { echo_.store(clampInt(echo, 0, kMaxLevel)); }
int Sway::echo() const { return echo_.load(); }
void Sway::setArp(int index) { arp_.store(wrapIndex(index, kNumArps)); }
int Sway::arp() const { return arp_.load(); }
void Sway::setPace(int index) { pace_.store(wrapIndex(index, kNumPaces)); }
int Sway::pace() const { return pace_.load(); }

// ---- Playing --------------------------------------------------------------------

void Sway::holdChord(int slot) {
    if (slot < 0 || slot >= kNumChords) return;
    chordSlot_.store(slot);
    chordHeld_.store(true);
}

void Sway::releaseChord() { chordHeld_.store(false); }
bool Sway::chordHeld() const { return chordHeld_.load(); }
int Sway::chordSlot() const { return chordSlot_.load(); }

Chord Sway::chordNow() const { return chord(drift_.key(), drift_.scale(), shape_.load(), chordSlot_.load()); }

void Sway::pluck(int string, float velocity, int delayFrames) {
    if (string < 0 || string >= kNumStrings || !std::isfinite(velocity)) return;
    PluckCommand command;
    command.string = static_cast<int8_t>(string);
    command.velocity = clampUnit(velocity, 0.0f, 1.0f);
    command.delay = clampInt(delayFrames, 0, kSampleRate);
    plucks_.push(command);
}

void Sway::setDamped(bool damped) { damped_.store(damped); }
bool Sway::damped() const { return damped_.load(); }

void Sway::setHandStart(int string) { handStart_.store(clampInt(string, 0, kNumStrings - kHandSize)); }
int Sway::handStart() const { return handStart_.load(); }

void Sway::setBloom(float notes, float chord) {
    if (std::isfinite(notes)) noteBloom_.store(clampUnit(notes, -1.0f, 1.0f));
    if (std::isfinite(chord)) chordBloom_.store(clampUnit(chord, -1.0f, 1.0f));
}

void Sway::setLift(float lift) {
    if (std::isfinite(lift)) lift_.store(clampUnit(lift, -1.0f, 1.0f));
}

void Sway::setShimmer(float amount) {
    if (std::isfinite(amount)) shimmer_.store(clampUnit(amount, 0.0f, 1.0f));
}

// ---- Published state ------------------------------------------------------------

uint32_t Sway::stringTriggerCount(int string) const {
    return string >= 0 && string < kNumStrings
               ? stringTriggers_[static_cast<size_t>(string)].load(std::memory_order_relaxed)
               : 0;
}

float Sway::stringTriggerVelocity(int string) const {
    return string >= 0 && string < kNumStrings
               ? stringVelocities_[static_cast<size_t>(string)].load(std::memory_order_relaxed)
               : 0.0f;
}

float Sway::padLevel() const { return padLevel_.load(std::memory_order_relaxed); }

// ---- Audio thread -----------------------------------------------------------------

float Sway::random() {
    // xorshift32: cheap, and the same every run, which keeps the tests repeatable.
    seed_ ^= seed_ << 13;
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return static_cast<float>(seed_ >> 8) * (1.0f / 16777216.0f);
}

// Works out the chord again when the key, the scale, the shape or the slot changed.
void Sway::refreshChord() {
    const int key = drift_.key();
    const int scaleIndex = drift_.scale();
    const int shape = clampInt(shape_.load(std::memory_order_relaxed), 0, kNumShapes - 1);
    const int slot = clampInt(chordSlot_.load(std::memory_order_relaxed), 0, kNumChords - 1);
    keyNow_ = key;
    octaveNow_ = clampInt(octave_.load(std::memory_order_relaxed), kMinOctave, kMaxOctave);
    const uint32_t id = static_cast<uint32_t>(key | (scaleIndex << 4) | (shape << 8) | (slot << 12));
    if (id == chordId_) return;
    chordId_ = id;
    chordNow_ = chord(key, scaleIndex, shape, slot);

    // Notes that still ring and have no place in the new chord fade away, as
    // a harpist's hand would stop them. Notes the two chords share ring on.
    for (PluckVoice& voice : voices_) {
        if (!voice.active || voice.fadeStep > 0.0f) continue;
        bool fits = false;
        for (int i = 0; i < chordNow_.count; ++i) fits = fits || voice.note % 12 == chordNow_.tones[i];
        if (!fits) voice.fadeStep = 1.0f / (0.2f * kSampleRate);
    }
}

void Sway::startPluck(int string, float velocity) {
    string = clampInt(string, 0, kNumStrings - 1);
    velocity = clampUnit(velocity, 0.02f, 1.0f);
    const int note = std::min(kHighestNote, stringNote(chordNow_, keyNow_, octaveNow_, string));
    const int sound = clampInt(noteSound_.load(std::memory_order_relaxed), 0, kNumNoteSounds - 1);

    // The reed rings already: a finger lands on it first, which stops the old note.
    PluckVoice* slot = nullptr;
    for (PluckVoice& voice : voices_) {
        if (voice.active && voice.string == string && voice.fadeStep <= 0.0f) {
            voice.fadeStep = 1.0f / (0.008f * kSampleRate);
        }
        if (!voice.active && !slot) slot = &voice;
    }
    if (!slot) {
        // Every voice is busy: the quietest one will be missed least.
        for (PluckVoice& voice : voices_) {
            if (!slot || voice.level < slot->level) slot = &voice;
        }
    }

    const float tone = static_cast<float>(tone_.load(std::memory_order_relaxed)) / kMaxLevel;
    // A hard pluck is a bright one, and so is one with the hand raised.
    const float bright = clampUnit(0.15f + 0.45f * tone + 0.3f * velocity + 0.3f * noteBloomNow_, 0.0f, 1.0f);
    const float gain = std::pow(velocity, 1.4f);
    const float hz = noteToHz(static_cast<float>(note));
    // Low notes ring longer than high ones, as they do on anything with strings.
    const float reach = clampUnit(std::pow(220.0f / hz, 0.3f), 0.5f, 1.5f);
    const float pan = (static_cast<float>(string) - 0.5f * (kNumStrings - 1)) / (0.5f * (kNumStrings - 1)) * 0.55f;
    const float angle = (pan + 1.0f) * 0.25f * kPi;
    // Seconds until a note has faded by 60 dB.
    const auto fadeIn = [](float seconds) { return std::exp(-6.908f / (seconds * kSampleRate)); };

    PluckVoice& voice = *slot;
    voice.sound = sound;
    voice.string = string;
    voice.note = note;
    voice.gainLeft = std::cos(angle) * 1.41421356f;
    voice.gainRight = std::sin(angle) * 1.41421356f;
    voice.attack = 1.0f;
    voice.attackStep = 0.0f;
    voice.fade = 1.0f;
    voice.fadeStep = 0.0f;
    voice.level = 1.0f;
    voice.startedAt = ++clock_;
    voice.active = true;

    if (sound == Keys) {
        // Two sine waves, one bending the other: hard at the start, then nearly pure.
        const float tame = std::min(1.0f, 1500.0f / hz);  // high notes get less: the overtones would fold back
        voice.carrier = 0.0f;
        voice.modulator = 0.0f;
        voice.carrierStep = hz / kSampleRate;
        voice.modulatorStep = hz / kSampleRate;
        voice.amp = 0.3f * gain;
        voice.ampDecay = fadeIn(3.2f * reach);
        voice.index = (0.3f + 2.4f * bright) * tame;
        voice.indexDecay = std::exp(-1.0f / (0.2f * kSampleRate));
        voice.indexFloor = 0.2f * (0.4f + bright) * tame;
        voice.attack = 0.0f;
        voice.attackStep = 1.0f / (0.002f * kSampleRate);
    } else if (sound == Glow) {
        // A sine that swells in and fades slowly, with its octave on top.
        voice.carrier = 0.0f;
        voice.modulator = 0.0f;
        voice.carrierStep = hz / kSampleRate;
        voice.modulatorStep = 2.0f * hz / kSampleRate;
        voice.amp = 0.24f * gain;
        voice.ampDecay = fadeIn(3.6f * reach);
        voice.index = 0.05f + 0.7f * bright;  // how much of the octave
        voice.indexDecay = 1.0f;
        voice.indexFloor = 0.0f;
        voice.attack = 0.0f;
        voice.attackStep = 1.0f / (0.025f * kSampleRate);
    } else {
        // A string: a burst of noise goes round a delay line that is one turn
        // of the note long. A filter in the loop takes a little of the top
        // away on every turn, so the note starts bright and ends pure.
        float seconds, damp, pickAt, burstHz, level;
        switch (sound) {
            case Pick:  // close to the bridge, with a nail: thin and bright, soon over
                seconds = 1.7f * reach;
                damp = 0.26f - 0.2f * bright;
                pickAt = 0.13f;
                burstHz = 3500.0f + 9000.0f * bright;
                level = 0.24f;
                break;
            case Felt:  // a soft hammer: dark, with no edge at the start
                seconds = 2.6f * reach;
                damp = 0.5f - 0.12f * bright;
                pickAt = 0.42f;
                burstHz = 600.0f + 2000.0f * bright;
                level = 0.2f;
                voice.attack = 0.0f;
                voice.attackStep = 1.0f / (0.004f * kSampleRate);
                break;
            default:  // the harp: a finger a third of the way along, rings for a long time
                seconds = 4.5f * reach;
                damp = 0.3f - 0.24f * bright;
                pickAt = 0.28f;
                burstHz = 2000.0f + 7000.0f * bright;
                level = 0.22f;
                break;
        }

        const float omega = kTwoPi * hz / kSampleRate;
        const float halfSine = std::sin(0.5f * omega);
        const float oneMinusCos = 2.0f * halfSine * halfSine;
        // What one turn may keep of the note for it to ring `seconds` long.
        const float wanted = std::exp(-6.908f / (hz * seconds));
        // The filter alone must not take more than that: high notes get less of it.
        const float room = (1.0f - wanted * wanted) / (2.0f * oneMinusCos);
        if (room < 0.25f) damp = std::min(damp, 0.5f * (1.0f - std::sqrt(1.0f - 4.0f * room)));
        damp = std::max(0.0f, damp);
        const float kept = std::sqrt(1.0f - 2.0f * damp * (1.0f - damp) * oneMinusCos);
        voice.damp = damp;
        voice.loss = std::min(1.0f, wanted / kept);

        // The loop must be exactly one turn long, or the note is out of tune:
        // whole frames in the delay line, the rest in an all-pass filter,
        // minus the time the damping filter takes.
        const float filterDelay = std::atan2(damp * std::sin(omega), 1.0f - damp + damp * std::cos(omega)) / omega;
        const float total = kSampleRate / hz - filterDelay;
        const int length = clampInt(static_cast<int>(total - 0.2f), 2, kLineSize - 2);
        const float fraction = total - static_cast<float>(length);
        voice.allpass = std::sin(0.5f * (1.0f - fraction) * omega) / std::sin(0.5f * (1.0f + fraction) * omega);
        voice.allpassIn = 0.0f;
        voice.allpassOut = 0.0f;
        voice.dampIn = 0.0f;
        voice.length = length;
        voice.write = length;

        // The burst: noise with its top taken off, darker for a soft pluck.
        const float pole = 1.0f - std::exp(-kTwoPi * burstHz / kSampleRate);
        float low1 = 0.0f, low2 = 0.0f;
        for (int n = -32; n < length; ++n) {  // a few frames early, so the filter has settled
            const float noise = 2.0f * random() - 1.0f;
            low1 += pole * (noise - low1);
            low2 += pole * (low1 - low2);
            if (n >= 0) excite_[n] = low2;
        }
        // Plucked part of the way along: the overtones that would stand still there are missing.
        const int offset = std::max(1, static_cast<int>(std::lround(pickAt * static_cast<float>(length))));
        float* line = lines_.data() + static_cast<size_t>(slot - voices_.data()) * kLineSize;
        float sum = 0.0f;
        for (int n = 0; n < length; ++n) {
            line[n] = excite_[n] - excite_[(n + length - offset) % length];
            sum += line[n];
        }
        // No standing offset (it would thump), and the same loudness whatever the noise was.
        const float mean = sum / static_cast<float>(length);
        float power = 0.0f;
        for (int n = 0; n < length; ++n) {
            line[n] -= mean;
            power += line[n] * line[n];
        }
        const float scale = level * gain / std::sqrt(power / static_cast<float>(length) + 1e-12f);
        for (int n = 0; n < length; ++n) line[n] *= scale;
    }

    // Under a flat hand a note has no room to ring.
    if (damped_.load(std::memory_order_relaxed)) voice.fadeStep = 1.0f / (0.16f * kSampleRate);

    stringVelocities_[static_cast<size_t>(string)].store(velocity, std::memory_order_relaxed);
    stringTriggers_[static_cast<size_t>(string)].fetch_add(1, std::memory_order_relaxed);
}

// The next note of the arpeggio: one of the reeds under the hand.
void Sway::arpNote(int index) {
    const int start = clampInt(handStart_.load(std::memory_order_relaxed), 0, kNumStrings - kHandSize);
    int offset = 0;
    switch (arp_.load(std::memory_order_relaxed)) {
        case ArpUp: offset = arpCount_ % kHandSize; break;
        case ArpDown: offset = kHandSize - 1 - arpCount_ % kHandSize; break;
        case ArpBounce: {
            const int at = arpCount_ % (2 * kHandSize - 2);
            offset = at < kHandSize ? at : 2 * kHandSize - 2 - at;
            break;
        }
        default:  // scatter: any reed but the one that just rang
            do {
                offset = std::min(kHandSize - 1, static_cast<int>(random() * kHandSize));
            } while (offset == lastScatter_);
            lastScatter_ = offset;
            break;
    }
    arpCount_ = (arpCount_ + 1) % (kHandSize * (2 * kHandSize - 2));
    // The beat is the loudest, the 16th notes between the 8ths the softest.
    const float velocity = index % 4 == 0 ? 0.82f : (index % 2 == 0 ? 0.62f : 0.5f);
    startPluck(start + offset, velocity);
}

void Sway::step(int index) {
    const int every = 4 >> clampInt(pace_.load(std::memory_order_relaxed), 0, kNumPaces - 1);
    if (index % every != 0) return;
    lastTick_ = index;
    framesSinceTick_ = 0;
    const bool held = chordHeld_.load(std::memory_order_relaxed);
    if (held && !wasHeld_) arpCount_ = 0;  // a new chord starts the pattern over
    wasHeld_ = held;
    if (!held || arp_.load(std::memory_order_relaxed) == ArpOff) return;
    refreshChord();
    arpNote(index);
}

// Nothing sounds, and nothing is on its way out of the echo either.
bool Sway::silent() const {
    if (pendingCount_ > 0) return false;
    for (const PadVoice& voice : pad_) {
        if (voice.active) return false;
    }
    for (const PluckVoice& voice : voices_) {
        if (voice.active) return false;
    }
    return quietFrames_ > kWobbleSize && echoQuiet_ > kEchoSize;
}

void Sway::render(float* out, int frames, double stepsPerFrame, double swing, bool playing) {
    const bool wasSilent = silent();
    if (wasSilent) {
        // Nobody can hear a jump now: what follows the hands goes straight to
        // where they are, so the next note starts from there.
        noteBloomNow_ = noteBloom_.load(std::memory_order_relaxed);
        chordBloomNow_ = chordBloom_.load(std::memory_order_relaxed);
        shimmerNow_ = shimmer_.load(std::memory_order_relaxed);
        liftNow_ = static_cast<int>(std::lround(lift_.load(std::memory_order_relaxed) * kMaxLift));
        wobbleDepth_ = shimmerNow_ * kWobbleFrames;
        echoDelay_ = 0.0f;  // and the echo takes the tempo of this moment, without gliding there
    }

    PluckCommand command;
    while (plucks_.pop(command)) {
        if (pendingCount_ < kMaxPending) pending_[static_cast<size_t>(pendingCount_++)] = command;
    }

    if (playing != wasPlaying_) {
        wasPlaying_ = playing;
        freePosition_ = 0.0;
        freeNext_ = 0;
    }
    const bool held = chordHeld_.load(std::memory_order_relaxed);
    const bool arpOn = arp_.load(std::memory_order_relaxed) != ArpOff;
    if (held && !wasHeld_) {
        arpCount_ = 0;
        if (arpOn && !playing) {
            // No beat to wait for: the arpeggio starts with the chord.
            freePosition_ = 0.0;
            freeNext_ = 0;
        } else if (arpOn) {
            // The chord came a moment after a beat: better a note that is a
            // little late than a hole until the next one.
            const int every = 4 >> clampInt(pace_.load(std::memory_order_relaxed), 0, kNumPaces - 1);
            const double late = std::min(0.07 * kSampleRate, 0.3 * every / stepsPerFrame);
            if (framesSinceTick_ < static_cast<int>(late)) {
                refreshChord();
                arpNote(lastTick_);
            }
        }
    }
    wasHeld_ = held;
    const bool freeClock = !playing && held && arpOn;

    if (wasSilent && !held && pendingCount_ == 0) {
        // And nothing is about to sound: skip the work.
        padLevel_.store(0.0f, std::memory_order_relaxed);
        framesSinceTick_ = std::min(framesSinceTick_ + frames, kNever);
        return;
    }

    int done = 0;
    while (done < frames) {
        int count = std::min(frames - done, kBlock);
        if (freeClock) {
            const double framesLeft = (stepTime(freeNext_, swing) - freePosition_) / stepsPerFrame;
            const int untilStep = static_cast<int>(std::ceil(framesLeft - 1e-6));
            if (untilStep <= 0) {
                if (freeNext_ >= kNumSteps) {
                    freePosition_ -= kNumSteps;
                    freeNext_ = 0;
                } else {
                    step(freeNext_);
                    ++freeNext_;
                }
                continue;
            }
            count = std::min(count, untilStep);
        }
        renderBlock(out + static_cast<size_t>(done) * 2, count, stepsPerFrame);
        if (freeClock) freePosition_ += count * stepsPerFrame;
        framesSinceTick_ = std::min(framesSinceTick_ + count, kNever);
        done += count;
    }
}

void Sway::renderBlock(float* out, int frames, double stepsPerFrame) {
    const float seconds = static_cast<float>(frames) / kSampleRate;
    refreshChord();

    // The hand comes down on the reeds: everything that rings stops.
    const bool damped = damped_.load(std::memory_order_relaxed);
    if (damped && !wasDamped_) {
        for (PluckVoice& voice : voices_) {
            if (voice.active && voice.fadeStep <= 0.0f) voice.fadeStep = 1.0f / (0.06f * kSampleRate);
        }
    }
    wasDamped_ = damped;

    // Notes that were waiting for their turn in a strum.
    int waiting = 0;
    for (int i = 0; i < pendingCount_; ++i) {
        PluckCommand command = pending_[static_cast<size_t>(i)];
        if (command.delay < frames / 2) {
            startPluck(command.string, command.velocity);
        } else {
            command.delay -= frames;
            pending_[static_cast<size_t>(waiting++)] = command;
        }
    }
    pendingCount_ = waiting;

    // Follow the hands, but not faster than the ear likes.
    const float follow = 1.0f - std::exp(-seconds / 0.03f);
    noteBloomNow_ += (noteBloom_.load(std::memory_order_relaxed) - noteBloomNow_) * follow;
    chordBloomNow_ += (chordBloom_.load(std::memory_order_relaxed) - chordBloomNow_) * follow;
    shimmerNow_ += (shimmer_.load(std::memory_order_relaxed) - shimmerNow_) * (1.0f - std::exp(-seconds / 0.08f));
    // The chord climbs a semitone at a time, and only when the hand means it.
    const float lift = lift_.load(std::memory_order_relaxed) * kMaxLift;
    if (std::fabs(lift - static_cast<float>(liftNow_)) > 0.75f) liftNow_ = static_cast<int>(std::lround(lift));

    std::fill(busLeft_, busLeft_ + frames, 0.0f);
    std::fill(busRight_, busRight_ + frames, 0.0f);
    renderPad(busLeft_, busRight_, frames, chordHeld_.load(std::memory_order_relaxed));
    renderPlucks(busLeft_, busRight_, frames);

    bool sounding = false;
    for (int i = 0; i < frames; ++i) {
        sounding = sounding || std::fabs(busLeft_[i]) > 1e-6f || std::fabs(busRight_[i]) > 1e-6f;
    }
    quietFrames_ = sounding ? 0 : std::min(quietFrames_ + frames, kNever);

    renderWobble(busLeft_, busRight_, frames);
    renderEcho(busLeft_, busRight_, frames, stepsPerFrame);

    for (int i = 0; i < frames; ++i) {
        out[2 * i] += busLeft_[i];
        out[2 * i + 1] += busRight_[i];
    }
}

// The chord: one voice for each of its notes, all through one filter that the
// raised hand opens. When the chord changes, notes that stay ring on, notes
// that leave fade out and new ones fade in.
void Sway::renderPad(float* left, float* right, int frames, bool held) {
    const float seconds = static_cast<float>(frames) / kSampleRate;
    const float level = static_cast<float>(chordLevel_.load(std::memory_order_relaxed)) / kMaxLevel;

    int notes[kMaxPadNotes];
    const int count = held && level > 0.0f ? padNotes(chordNow_, keyNow_, octaveNow_, liftNow_, notes) : 0;
    static const float kPans[kMaxPadNotes] = {0.0f, -0.5f, 0.5f, -0.2f, 0.25f};
    static const float kGains[kMaxPadNotes] = {0.85f, 0.6f, 0.6f, 0.6f, 0.55f};

    bool wasQuiet = true;
    for (PadVoice& voice : pad_) {
        voice.gate = false;
        if (!voice.active) continue;
        wasQuiet = false;
        for (int i = 0; i < count; ++i) voice.gate = voice.gate || voice.note == notes[i];
    }
    for (int i = 0; i < count; ++i) {
        bool sounds = false;
        for (const PadVoice& voice : pad_) sounds = sounds || (voice.active && voice.note == notes[i]);
        if (sounds) continue;
        // A voice that is silent, or else the one that has faded furthest.
        // Its wave carries on where it was, so taking it over does not click.
        PadVoice* slot = nullptr;
        for (PadVoice& voice : pad_) {
            if (!voice.active) {
                slot = &voice;
                break;
            }
            if (!voice.gate && (!slot || voice.env < slot->env)) slot = &voice;
        }
        if (!slot) continue;
        if (!slot->active) slot->env = 0.0f;
        const float angle = (kPans[i] + 1.0f) * 0.25f * kPi;
        slot->note = notes[i];
        slot->gainLeft = kGains[i] * std::cos(angle) * 1.41421356f;
        slot->gainRight = kGains[i] * std::sin(angle) * 1.41421356f;
        slot->gate = true;
        slot->active = true;
    }

    const int wantedSound = clampInt(chordSound_.load(std::memory_order_relaxed), 0, kNumChordSounds - 1);
    // The same height of wave is not the same loudness: these even the sounds out.
    static const float kLoudness[kNumChordSounds] = {1.0f, 1.0f, 0.95f, 0.9f};
    const float bloom = chordBloomNow_;
    const float gainTarget = 0.34f * level * std::sqrt(level) * std::exp2(0.7f * bloom);

    if (wasQuiet) {
        // No chord sounded until now: nothing to hide a change of sound or of level from.
        padSoundNow_ = wantedSound;
        padSoundFade_ = 1.0f;
        padGain_ = gainTarget;
        padLow_[0] = padLow_[1] = padBand_[0] = padBand_[1] = 0.0f;
        if (count == 0) {
            padLevel_.store(0.0f, std::memory_order_relaxed);
            return;
        }
    }

    // Another sound was chosen: the chord dips to silence in about 30 ms,
    // swaps, and comes back, which is quicker than a click is loud.
    const float dipStart = padSoundFade_;
    const float dipStep = seconds / 0.03f;
    padSoundFade_ =
        wantedSound != padSoundNow_ ? std::max(0.0f, dipStart - dipStep) : std::min(1.0f, dipStart + dipStep);
    const int sound = padSoundNow_;

    const float tone = static_cast<float>(tone_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float bright = clampUnit(tone + 0.4f * bloom, 0.0f, 1.3f);
    const float pipes = 0.2f * std::max(0.0f, bright - 0.3f);  // organ: tone pulls out two small high pipes
    const float bend = (0.2f + 1.2f * bright) * 0.159f;        // glass: how far one wave bends the other, in turns
    const float attack = 1.0f - std::exp(-1.0f / (0.018f * kSampleRate));
    const float release = 1.0f - std::exp(-1.0f / (0.12f * kSampleRate));

    std::fill(scratchLeft_, scratchLeft_ + frames, 0.0f);
    std::fill(scratchRight_, scratchRight_ + frames, 0.0f);
    float loudest = 0.0f;
    for (PadVoice& voice : pad_) {
        if (!voice.active) continue;
        const float hz = noteToHz(static_cast<float>(voice.note));
        const float stepA = hz * voice.detune / kSampleRate;
        const float stepB = hz / voice.detune / kSampleRate;
        const float target = voice.gate ? 1.0f : 0.0f;
        const float pace = voice.gate ? attack : release;
        float phaseA = voice.phaseA, phaseB = voice.phaseB, env = voice.env;
        for (int i = 0; i < frames; ++i) {
            float value;
            switch (sound) {
                case Hollow: {
                    // Two square waves, each made of a saw minus the same saw half a turn on.
                    const float halfA = phaseA + 0.5f - (phaseA >= 0.5f ? 1.0f : 0.0f);
                    const float halfB = phaseB + 0.5f - (phaseB >= 0.5f ? 1.0f : 0.0f);
                    value = 0.3f * (saw(phaseA, stepA) - saw(halfA, stepA) + saw(phaseB, stepB) - saw(halfB, stepB));
                    break;
                }
                case Organ:
                    // Pipes: the note, its octave, the fifth above that and two octaves, and a second rank beside it.
                    value = 0.5f * sine(phaseA) + 0.28f * sine(2.0f * phaseA) + 0.16f * sine(3.0f * phaseA) +
                            0.1f * sine(4.0f * phaseA) + 0.22f * sine(phaseB) +
                            pipes * (sine(6.0f * phaseA) + 0.6f * sine(8.0f * phaseB));
                    break;
                case Glass:
                    // One sine bent by another an octave up, a hair out of tune so the colour keeps turning.
                    value = 0.8f * sine(wrap(phaseA + bend * sine(2.0f * phaseB)));
                    break;
                default: value = 0.5f * (saw(phaseA, stepA) + saw(phaseB, stepB)); break;
            }
            phaseA += stepA;
            phaseA -= phaseA >= 1.0f ? 1.0f : 0.0f;
            phaseB += stepB;
            phaseB -= phaseB >= 1.0f ? 1.0f : 0.0f;
            env += (target - env) * pace;
            value *= env;
            scratchLeft_[i] += value * voice.gainLeft;
            scratchRight_[i] += value * voice.gainRight;
        }
        voice.phaseA = phaseA;
        voice.phaseB = phaseB;
        voice.env = env;
        loudest = std::max(loudest, env);
        if (!voice.gate && env < 1e-4f) {
            voice.active = false;
            voice.env = 0.0f;
        }
    }
    padLevel_.store(loudest, std::memory_order_relaxed);

    // One low-pass for the whole chord (state variable, trapezoidal: stable at any cutoff).
    const float cutoff = clampUnit(260.0f * std::exp2(4.0f * tone + 1.8f * bloom), 120.0f, 14000.0f);
    const float g = std::tan(kPi * cutoff / kSampleRate);
    const float k = 1.3f;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;
    const float gainStart = padGain_ * dipStart * kLoudness[sound];
    const float gainEnd = gainTarget * padSoundFade_ * kLoudness[sound];
    const float gainStep = (gainEnd - gainStart) / static_cast<float>(frames);
    float* const channels[2] = {scratchLeft_, scratchRight_};
    float* const outputs[2] = {left, right};
    for (int c = 0; c < 2; ++c) {
        float ic1 = padLow_[c], ic2 = padBand_[c];
        for (int i = 0; i < frames; ++i) {
            const float v3 = channels[c][i] - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            outputs[c][i] += v2 * (gainStart + gainStep * static_cast<float>(i));
        }
        padLow_[c] = std::fabs(ic1) < 1e-15f ? 0.0f : ic1;
        padBand_[c] = std::fabs(ic2) < 1e-15f ? 0.0f : ic2;
    }
    padGain_ = gainTarget;
    if (padSoundFade_ <= 0.0f) padSoundNow_ = wantedSound;
}

void Sway::renderPlucks(float* left, float* right, int frames) {
    bool any = false;
    for (const PluckVoice& voice : voices_) any = any || voice.active;
    if (!any) {
        noteLow_[0] = noteLow_[1] = noteBand_[0] = noteBand_[1] = 0.0f;
        return;
    }

    std::fill(scratchLeft_, scratchLeft_ + frames, 0.0f);
    std::fill(scratchRight_, scratchRight_ + frames, 0.0f);
    for (size_t v = 0; v < voices_.size(); ++v) {
        PluckVoice& voice = voices_[v];
        if (!voice.active) continue;
        float peak = 0.0f;
        int i = 0;
        if (voice.sound == Keys || voice.sound == Glow) {
            const bool keys = voice.sound == Keys;
            for (; i < frames; ++i) {
                float value;
                if (keys) {
                    const float bend = (voice.indexFloor + voice.index) * 0.159f;
                    value = sine(wrap(voice.carrier + bend * sine(voice.modulator)));
                } else {
                    value = sine(voice.carrier) + voice.index * sine(voice.modulator);
                }
                value *= voice.amp * voice.attack * voice.fade;
                scratchLeft_[i] += value * voice.gainLeft;
                scratchRight_[i] += value * voice.gainRight;
                peak = std::max(peak, std::fabs(value));

                voice.carrier += voice.carrierStep;
                voice.carrier -= voice.carrier >= 1.0f ? 1.0f : 0.0f;
                voice.modulator += voice.modulatorStep;
                voice.modulator -= voice.modulator >= 1.0f ? 1.0f : 0.0f;
                voice.attack = std::min(1.0f, voice.attack + voice.attackStep);
                voice.amp *= voice.ampDecay;
                voice.index *= voice.indexDecay;
                voice.fade -= voice.fadeStep;
                if (voice.fade <= 0.0f) break;
            }
            if (voice.amp < 1e-4f) voice.active = false;
        } else {
            float* line = lines_.data() + v * kLineSize;
            const int mask = kLineSize - 1;
            const float allpass = voice.allpass, damp = voice.damp, loss = voice.loss;
            float allpassIn = voice.allpassIn, allpassOut = voice.allpassOut, dampIn = voice.dampIn;
            int write = voice.write;
            for (; i < frames; ++i) {
                const float delayed = line[(write - voice.length) & mask];
                // The all-pass: the part of a frame the delay line cannot hold.
                const float tuned = allpass * (delayed - allpassOut) + allpassIn;
                allpassIn = delayed;
                allpassOut = tuned;
                // The damping: a little of the frame before, which dulls the top.
                line[write] = loss * (tuned + damp * (dampIn - tuned));
                dampIn = tuned;
                write = (write + 1) & mask;

                const float value = tuned * voice.attack * voice.fade;
                scratchLeft_[i] += value * voice.gainLeft;
                scratchRight_[i] += value * voice.gainRight;
                peak = std::max(peak, std::fabs(value));
                voice.attack = std::min(1.0f, voice.attack + voice.attackStep);
                voice.fade -= voice.fadeStep;
                if (voice.fade <= 0.0f) break;
            }
            voice.allpassIn = allpassIn;
            voice.allpassOut = allpassOut;
            voice.dampIn = dampIn;
            voice.write = write;
            if (peak < 2e-5f && voice.attack >= 1.0f) voice.active = false;
        }
        voice.level = peak;
        if (voice.fade <= 0.0f) voice.active = false;
    }

    // One low-pass for all the notes: the raised hand opens it, the lowered hand closes it.
    // It sits higher when the whole instrument is tuned higher, or a high key would sound dull.
    const float tone = static_cast<float>(tone_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float tuning = static_cast<float>(keyNow_ + 12 * octaveNow_) / 12.0f;
    const float cutoff =
        clampUnit(800.0f * std::exp2(3.0f * tone + 2.0f * noteBloomNow_ + 0.7f * tuning), 500.0f, 16000.0f);
    const float g = std::tan(kPi * cutoff / kSampleRate);
    const float k = 1.1f;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    const float a3 = g * a2;
    float* const channels[2] = {scratchLeft_, scratchRight_};
    float* const outputs[2] = {left, right};
    for (int c = 0; c < 2; ++c) {
        float ic1 = noteLow_[c], ic2 = noteBand_[c];
        for (int i = 0; i < frames; ++i) {
            const float v3 = channels[c][i] - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            outputs[c][i] += v2;
        }
        noteLow_[c] = std::fabs(ic1) < 1e-15f ? 0.0f : ic1;
        noteBand_[c] = std::fabs(ic2) < 1e-15f ? 0.0f : ic2;
    }
}

// The wobble: everything is read from a short delay line at a point that
// swings back and forth, which bends the pitch up and down. The two channels
// swing a quarter turn apart, so the sound moves as well.
void Sway::renderWobble(float* left, float* right, int frames) {
    const float target = shimmerNow_ * kWobbleFrames;
    if (target < 1e-3f && wobbleDepth_ < 1e-3f) {
        // Nothing of this shake may be left in the line for the next one to find.
        if (wobbleUsed_) std::fill(wobble_.begin(), wobble_.end(), 0.0f);
        wobbleUsed_ = false;
        wobbleDepth_ = 0.0f;
        return;
    }
    wobbleUsed_ = true;
    const float depthStep = (target - wobbleDepth_) / static_cast<float>(frames);
    float* lineLeft = wobble_.data();
    float* lineRight = lineLeft + kWobbleSize;
    const int mask = kWobbleSize - 1;
    const float phaseStep = kWobbleRate / kSampleRate;
    for (int i = 0; i < frames; ++i) {
        wobbleDepth_ += depthStep;
        lineLeft[wobbleWrite_] = left[i];
        lineRight[wobbleWrite_] = right[i];
        left[i] = readLine(lineLeft, mask, wobbleWrite_, wobbleDepth_ * (1.0f + sine(wobblePhase_)));
        right[i] = readLine(lineRight, mask, wobbleWrite_, wobbleDepth_ * (1.0f + sine(wrap(wobblePhase_ + 0.25f))));
        wobbleWrite_ = (wobbleWrite_ + 1) & mask;
        wobblePhase_ += phaseStep;
        wobblePhase_ -= wobblePhase_ >= 1.0f ? 1.0f : 0.0f;
    }
}

// The echo: three 16th notes long, so its repeats fall between the notes of
// a beat instead of on them, and it bounces from left to right. Every bounce
// loses some of its top and its bottom.
void Sway::renderEcho(float* left, float* right, int frames, double stepsPerFrame) {
    const float amount = static_cast<float>(echo_.load(std::memory_order_relaxed)) / kMaxLevel;
    const float sendTarget = 0.6f * amount * std::sqrt(amount);
    const float feedback = 0.28f + 0.3f * amount;
    const float wantedDelay =
        clampUnit(static_cast<float>(3.0 / std::max(1e-9, stepsPerFrame)), 2400.0f, static_cast<float>(kEchoSize - 8));
    if (echoDelay_ <= 0.0f) {
        echoDelay_ = wantedDelay;
        echoSend_ = sendTarget;
    }

    bool input = false;
    for (int i = 0; i < frames; ++i) input = input || std::fabs(left[i]) > 1e-6f || std::fabs(right[i]) > 1e-6f;
    if ((!input || sendTarget <= 0.0f) && echoQuiet_ > kEchoSize) {
        // Nothing goes round any more, and silence has been written over all of
        // both lines, so an echo of another length finds nothing old in them.
        // A new tempo or amount takes over at once.
        echoDelay_ = wantedDelay;
        echoSend_ = sendTarget;
        echoQuiet_ = std::min(echoQuiet_ + frames, kNever);
        return;
    }

    float* lineLeft = echoLines_.data();
    float* lineRight = lineLeft + kEchoSize;
    const int mask = kEchoSize - 1;
    const float glide = 1.0f - std::exp(-1.0f / (0.2f * kSampleRate));
    const float lowPole = 1.0f - std::exp(-kTwoPi * 3400.0f / kSampleRate);
    const float highPole = 1.0f - std::exp(-kTwoPi * 160.0f / kSampleRate);
    const float sendStep = (sendTarget - echoSend_) / static_cast<float>(frames);
    float peak = 0.0f;
    for (int i = 0; i < frames; ++i) {
        echoDelay_ += (wantedDelay - echoDelay_) * glide;
        echoSend_ += sendStep;
        float taps[2] = {readLine(lineLeft, mask, echoWrite_, echoDelay_),
                         readLine(lineRight, mask, echoWrite_, echoDelay_)};
        for (int c = 0; c < 2; ++c) {
            echoLow_[c] += lowPole * (taps[c] - echoLow_[c]);
            echoHigh_[c] += highPole * (echoLow_[c] - echoHigh_[c]);
            taps[c] = echoLow_[c] - echoHigh_[c];
        }
        const float in = 0.5f * (left[i] + right[i]) * echoSend_;
        lineLeft[echoWrite_] = in + taps[1] * feedback;
        lineRight[echoWrite_] = taps[0] * feedback;
        echoWrite_ = (echoWrite_ + 1) & mask;
        left[i] += taps[0] + 0.3f * taps[1];
        right[i] += taps[1] + 0.3f * taps[0];
        peak = std::max(peak, std::max(std::fabs(in), std::max(std::fabs(taps[0]), std::fabs(taps[1]))));
    }
    for (int c = 0; c < 2; ++c) {
        if (std::fabs(echoLow_[c]) < 1e-15f) echoLow_[c] = 0.0f;
        if (std::fabs(echoHigh_[c]) < 1e-15f) echoHigh_[c] = 0.0f;
    }
    echoQuiet_ = peak > 1e-5f ? 0 : std::min(echoQuiet_ + frames, kNever);
}

}  // namespace siu
