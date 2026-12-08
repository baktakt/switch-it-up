#include "core/project.h"

#include <cstdio>
#include <cstring>
#include <sstream>

#include "core/files.h"

namespace siu {
namespace {

constexpr const char* kHeader = "switch-it-up project";
constexpr int kFormatVersion = 1;

bool fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}

// Settings out of range are clamped by the setters, unknown names are skipped.
void applyDriftSetting(Drift& drift, const char* name, int value) {
    if (std::strcmp(name, "on") == 0) drift.setOn(value != 0);
    if (std::strcmp(name, "key") == 0) drift.setKey(value);
    if (std::strcmp(name, "scale") == 0) drift.setScale(value);
    if (std::strcmp(name, "octave") == 0) drift.setOctave(value);
    if (std::strcmp(name, "level") == 0) drift.setLevel(value);
    if (std::strcmp(name, "tone") == 0) drift.setTone(value);
    if (std::strcmp(name, "sound") == 0 && value >= 0 && value < drift::kNumDroneSounds) drift.setDroneSound(value);
    if (std::strcmp(name, "bell") == 0 && value >= 0 && value < drift::kNumBellSounds) drift.setBellSound(value);
    if (std::strcmp(name, "motion") == 0) drift.setMotion(value);
    if (std::strcmp(name, "fireflies") == 0) drift.setFireflies(value);
    if (std::strcmp(name, "wander") == 0) drift.setWander(value);
    if (std::strcmp(name, "sparkle") == 0) drift.setSparkle(value);
    if (std::strcmp(name, "haze") == 0) drift.setHaze(value);
}

// The named settings go round in a circle in their setters, so a number from
// a newer build that this one does not know is left out instead.
void applySwaySetting(Sway& sway, const char* name, int value) {
    if (std::strcmp(name, "octave") == 0) sway.setOctave(value);
    if (std::strcmp(name, "chords") == 0 && value >= 0 && value < sway::kNumShapes) sway.setShape(value);
    if (std::strcmp(name, "sound") == 0 && value >= 0 && value < sway::kNumChordSounds) sway.setChordSound(value);
    if (std::strcmp(name, "level") == 0) sway.setChordLevel(value);
    if (std::strcmp(name, "note") == 0 && value >= 0 && value < sway::kNumNoteSounds) sway.setNoteSound(value);
    if (std::strcmp(name, "tone") == 0) sway.setTone(value);
    if (std::strcmp(name, "echo") == 0) sway.setEcho(value);
    if (std::strcmp(name, "arp") == 0 && value >= 0 && value < sway::kNumArps) sway.setArp(value);
    if (std::strcmp(name, "pace") == 0 && value >= 0 && value < sway::kNumPaces) sway.setPace(value);
}

const char* const kBusNames[kNumBuses] = {"drums", "drift", "sway", "click", "main"};

void applyMixSetting(Engine& engine, const char* name, int value) {
    for (int bus = 0; bus < kNumBuses; ++bus) {
        if (std::strcmp(name, kBusNames[bus]) == 0) engine.setBusLevel(static_cast<Bus>(bus), value);
    }
}

}  // namespace

std::string serializeProject(const Engine& engine) {
    std::ostringstream out;
    out << kHeader << ' ' << kFormatVersion << '\n';
    out << "tempo " << engine.tempo() << '\n';
    out << "swing " << engine.swing() << '\n';
    out << "pattern " << (engine.currentPattern() + 1) << '\n';
    const Drift& drift = engine.drift();
    out << "# drift <setting> <value>: the ambient machine\n";
    out << "drift on " << (drift.on() ? 1 : 0) << '\n';
    out << "drift key " << drift.key() << '\n';
    out << "drift scale " << drift.scale() << '\n';
    out << "drift octave " << drift.octave() << '\n';
    out << "drift level " << drift.level() << '\n';
    out << "drift tone " << drift.tone() << '\n';
    out << "drift sound " << drift.droneSound() << '\n';
    out << "drift bell " << drift.bellSound() << '\n';
    out << "drift motion " << drift.motion() << '\n';
    out << "drift fireflies " << drift.fireflies() << '\n';
    out << "drift wander " << drift.wander() << '\n';
    out << "drift sparkle " << drift.sparkle() << '\n';
    out << "drift haze " << drift.haze() << '\n';
    const Sway& sway = engine.sway();
    out << "# sway <setting> <value>: the instrument for two hands. It plays in drift's key and scale\n";
    out << "sway octave " << sway.octave() << '\n';
    out << "sway chords " << sway.shape() << '\n';
    out << "sway sound " << sway.chordSound() << '\n';
    out << "sway level " << sway.chordLevel() << '\n';
    out << "sway note " << sway.noteSound() << '\n';
    out << "sway tone " << sway.tone() << '\n';
    out << "sway echo " << sway.echo() << '\n';
    out << "sway arp " << sway.arp() << '\n';
    out << "sway pace " << sway.pace() << '\n';
    out << "# mix <bus> <level 0-10> and mix pad <pad> <level 0-10>: the mixer, 8 plays a sound as it is\n";
    for (int bus = 0; bus < kNumBuses; ++bus) {
        out << "mix " << kBusNames[bus] << ' ' << engine.busLevel(static_cast<Bus>(bus)) << '\n';
    }
    for (int pad = 0; pad < kNumPads; ++pad) {
        if (engine.padLevel(pad) != kUnityMixLevel)
            out << "mix pad " << (pad + 1) << ' ' << engine.padLevel(pad) << '\n';
    }
    out << "# step <pattern> <pad> <step> <velocity 1-127> <pitch in semitones>\n";
    for (int pattern = 0; pattern < kNumPatterns; ++pattern) {
        for (int pad = 0; pad < kNumPads; ++pad) {
            for (int index = 0; index < kNumSteps; ++index) {
                const Step step = engine.step(pattern, pad, index);
                if (!step.on()) continue;
                out << "step " << (pattern + 1) << ' ' << (pad + 1) << ' ' << (index + 1) << ' '
                    << static_cast<int>(step.velocity) << ' ' << static_cast<int>(step.pitch) << '\n';
            }
        }
    }
    return out.str();
}

bool parseProject(Engine& engine, const std::string& text, std::string* error) {
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.compare(0, std::strlen(kHeader), kHeader) != 0) {
        return fail(error, "not a switch-it-up project");
    }

    for (int pattern = 0; pattern < kNumPatterns; ++pattern) engine.clearPattern(pattern);
    engine.resetMix();  // a project from before the mixer plays everything as it is

    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        float number = 0.0f;
        int pattern = 0, pad = 0, index = 0, velocity = 0, pitch = 0;
        char name[16] = {};
        int setting = 0;
        if (std::sscanf(line.c_str(), "tempo %f", &number) == 1) {
            engine.setTempo(number);
        } else if (std::sscanf(line.c_str(), "swing %f", &number) == 1) {
            engine.setSwing(number);
        } else if (std::sscanf(line.c_str(), "pattern %d", &pattern) == 1) {
            engine.requestPattern(pattern - 1);
        } else if (std::sscanf(line.c_str(), "step %d %d %d %d %d", &pattern, &pad, &index, &velocity, &pitch) == 5) {
            if (velocity < 1 || velocity > 127) continue;
            Step step;
            step.velocity = static_cast<uint8_t>(velocity);
            step.pitch = static_cast<int8_t>(pitch < -kMaxStepPitch ? -kMaxStepPitch
                                                                    : (pitch > kMaxStepPitch ? kMaxStepPitch : pitch));
            engine.setStep(pattern - 1, pad - 1, index - 1, step);  // out of range cells are ignored
        } else if (std::sscanf(line.c_str(), "drift %15s %d", name, &setting) == 2) {
            applyDriftSetting(engine.drift(), name, setting);
        } else if (std::sscanf(line.c_str(), "sway %15s %d", name, &setting) == 2) {
            applySwaySetting(engine.sway(), name, setting);
        } else if (std::sscanf(line.c_str(), "mix pad %d %d", &pad, &setting) == 2) {
            engine.setPadLevel(pad - 1, setting);  // out of range pads are ignored
        } else if (std::sscanf(line.c_str(), "mix %15s %d", name, &setting) == 2) {
            applyMixSetting(engine, name, setting);
        }
        // Unknown lines are skipped so newer files still open in older builds.
    }
    return true;
}

bool saveProject(const Engine& engine, const std::string& path, std::string* error) {
    return writeTextFile(path, serializeProject(engine)) ? true : fail(error, "cannot write project file");
}

bool loadProject(Engine& engine, const std::string& path, std::string* error) {
    std::string text;
    recoverTextFile(path);
    if (!readTextFile(path, text)) return fail(error, "cannot read project file");
    return parseProject(engine, text, error);
}

void loadDemoProject(Engine& engine) {
    struct Hit {
        int pattern, pad, step, velocity, pitch;
    };
    // Pads are counted from 0 here: 0-15 is the blob kit, 16-31 the bolt kit.
    // clang-format off
    static const Hit kHits[] = {
        // Pattern 1: the groove
        {0, 0, 0, 120, 0},  {0, 0, 7, 90, 0},   {0, 0, 10, 115, 0},                       // kick
        {0, 4, 4, 115, 0},  {0, 4, 12, 118, 0},                                           // snare
        {0, 1, 0, 90, 0},   {0, 1, 2, 64, 0},   {0, 1, 4, 92, 0},   {0, 1, 6, 60, 0},     // hat
        {0, 1, 8, 90, 0},   {0, 1, 10, 64, 0},  {0, 1, 12, 92, 0},
        {0, 6, 14, 85, 0},                                                                // open hat
        {0, 7, 15, 55, 0},                                                                // rim
        {0, 12, 0, 110, 0}, {0, 12, 3, 85, 0},  {0, 12, 7, 95, 3},  {0, 12, 10, 105, -2}, // bass
        {0, 12, 14, 90, -5},
        {0, 30, 2, 80, 0},  {0, 29, 6, 75, 0},  {0, 28, 11, 85, 0},                       // notes g, eb, c
        // Pattern 2: a busier variation
        {1, 0, 0, 120, 0},  {1, 0, 3, 85, 0},   {1, 0, 8, 110, 0},  {1, 0, 10, 100, 0},   // kick
        {1, 4, 4, 115, 0},  {1, 4, 12, 118, 0}, {1, 4, 15, 60, 0},                        // snare
        {1, 5, 12, 90, 0},                                                                // clap
        {1, 1, 0, 85, 0},   {1, 1, 1, 50, 0},   {1, 1, 2, 85, 0},   {1, 1, 3, 50, 0},     // hat
        {1, 1, 4, 85, 0},   {1, 1, 5, 50, 0},   {1, 1, 8, 85, 0},   {1, 1, 9, 50, 0},
        {1, 1, 10, 85, 0},  {1, 1, 11, 50, 0},  {1, 1, 12, 85, 0},  {1, 1, 13, 50, 0},
        {1, 6, 6, 80, 0},   {1, 6, 14, 85, 0},                                            // open hat
        {1, 8, 2, 70, 0},   {1, 8, 9, 60, 0},                                             // bell
        {1, 12, 0, 110, 0}, {1, 12, 6, 90, -5}, {1, 12, 8, 100, -4}, {1, 12, 11, 95, -2}, // bass
        {1, 12, 14, 90, -5},
        {1, 31, 0, 80, 0},  {1, 31, 10, 70, 0},                                           // stab
        {1, 27, 13, 70, 0},                                                               // hey
    };
    // clang-format on

    for (int pattern = 0; pattern < kNumPatterns; ++pattern) engine.clearPattern(pattern);
    for (const Hit& hit : kHits) {
        Step step;
        step.velocity = static_cast<uint8_t>(hit.velocity);
        step.pitch = static_cast<int8_t>(hit.pitch);
        engine.setStep(hit.pattern, hit.pad, hit.step, step);
    }
    engine.setTempo(96.0f);
    engine.setSwing(0.56f);
    engine.requestPattern(0);
}

}  // namespace siu
