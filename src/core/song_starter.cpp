#include "core/song_starter.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "core/drift.h"
#include "core/json.h"

namespace siu {
namespace {

struct Part {
    const char* name;
    int pad;
    int baseNote;         // the note the pad plays at pitch 0, -1 for drums
    const char* folders;  // library folders a sound for this part may come from, empty for tonal parts
};

// clang-format off
const Part kParts[] = {
    {"kick",       0,  -1, "kicks"},
    {"hat",        1,  -1, "hats"},
    {"perc",       2,  -1, "percussion toms"},
    {"snare",      4,  -1, "snares"},
    {"clap",       5,  -1, "claps snares"},
    {"open hat",   6,  -1, "hats cymbals"},
    {"rim",        7,  -1, "percussion"},
    {"shaker",     9,  -1, "percussion hats"},
    {"crash",      15, -1, "cymbals"},
    {"bass",       12, 36, ""},
    {"lead",       13, 72, ""},
    {"chord low",  28, 48, ""},
    {"chord mid",  29, 51, ""},
    {"chord high", 30, 55, ""},
};
// clang-format on

const Part* findPart(const std::string& name) {
    for (const Part& part : kParts) {
        if (name == part.name) return &part;
    }
    return nullptr;
}

bool folderAllowed(const Part& part, const std::string& category) {
    if (category.empty()) return false;
    const std::string folders = std::string(" ") + part.folders + " ";
    return folders.find(" " + category + " ") != std::string::npos;
}

bool supportsServerFallbacks(const std::string& model) {
    return model == "claude-fable-5-2" || model == "claude-fable-5-1" || model == "claude-opus-5-5" ||
           model == "claude-opus-5" || model == "claude-sonnet-5-5";
}

// A note brought into the pitch range of a pad by whole octaves.
int pitchFor(int note, int baseNote) {
    int pitch = note - baseNote;
    while (pitch > kMaxStepPitch) pitch -= 12;
    while (pitch < -kMaxStepPitch) pitch += 12;
    return pitch;
}

std::string enumOf(const std::vector<std::string>& values) {
    std::string out = "[";
    for (size_t i = 0; i < values.size(); ++i) out += (i ? "," : "") + jsonString(values[i]);
    return out + "]";
}

std::string objectSchema(const std::string& properties, const std::string& required) {
    return R"({"type":"object","additionalProperties":false,"properties":{)" + properties + R"(},"required":[)" +
           required + "]}";
}

std::string planSchema() {
    std::vector<std::string> parts, drumParts, keys, scales;
    for (const Part& part : kParts) {
        parts.push_back(part.name);
        if (part.baseNote < 0) drumParts.push_back(part.name);
    }
    for (int key = 0; key < 12; ++key) keys.push_back(drift::keyName(key));
    for (int scale = 0; scale < drift::kNumScales; ++scale) scales.push_back(drift::scale(scale).name);

    const std::string hit = objectSchema(
        R"("step":{"type":"integer","description":"1 to 16, sixteenth notes of one 4/4 bar"},)"
        R"("velocity":{"type":"integer","description":"1 to 127"},)"
        R"("note":{"type":"integer","description":"MIDI note for bass, lead and chord parts, 0 for drums"})",
        R"("step","velocity","note")");
    const std::string part = objectSchema(R"("part":{"type":"string","enum":)" + enumOf(parts) +
                                              R"(},"pattern":{"type":"integer","enum":[1,2]},)"
                                              R"("hits":{"type":"array","items":)" +
                                              hit + "}",
                                          R"("part","pattern","hits")");
    const std::string sound =
        objectSchema(R"("part":{"type":"string","enum":)" + enumOf(drumParts) + R"(},"library_path":{"type":"string"})",
                     R"("part","library_path")");
    const std::string idea = objectSchema(R"("part":{"type":"string"},"name":{"type":"string"},)"
                                          R"("url":{"type":"string"})",
                                          R"("part","name","url")");
    return objectSchema(R"("name":{"type":"string","description":"2 to 4 lowercase words"},)"
                        R"("summary":{"type":"string","description":"one short lowercase sentence"},)"
                        R"("tempo":{"type":"integer"},)"
                        R"("swing":{"type":"integer","description":"percent, 50 is straight, 66 is a triplet feel"},)"
                        R"("key":{"type":"string","enum":)" +
                            enumOf(keys) + R"(},"scale":{"type":"string","enum":)" + enumOf(scales) +
                            R"(},"drone":{"type":"boolean"},)"
                            R"("parts":{"type":"array","items":)" +
                            part + R"(},"sounds":{"type":"array","items":)" + sound +
                            R"(},"splice":{"type":"array","items":)" + idea + "}",
                        R"("name","summary","tempo","swing","key","scale","drone","parts","sounds","splice")");
}

const char* const kSystemPrompt =
    "You write starting points for songs on a small groovebox, a homebrew app on a Nintendo Switch. "
    "The player describes what they want to make today and you answer with a beat they can play at once "
    "and then change.\n\n"
    "The groovebox has a step sequencer: one bar of 16 sixteenth notes per pattern, with swing. "
    "You fill pattern 1 with the main groove and pattern 2 with a variation of it, such as a busier bar or a fill. "
    "Every part is one pad that plays one note at a time:\n"
    "- drums: kick, hat, perc, snare, clap, open hat, rim, shaker, crash. Their note is 0.\n"
    "- bass: MIDI notes 28 to 55.\n"
    "- lead: a short melody or hook, MIDI notes 60 to 84. Leave it out if it does not fit the style.\n"
    "- chord low, chord mid, chord high: three voices that together play the chords, MIDI notes 43 to 79. "
    "Give them hits on the same steps to sound a chord.\n\n"
    "Stay in the key and scale you choose, which also tunes the app's ambient drone. Set drone to true only when "
    "a sustained pad under the beat suits the style. Use velocity for groove: ghost notes around 40, accents "
    "around 120. Leave room: a starting point should feel good, not full. Tempo is in BPM between 60 and 200; "
    "write double-time styles such as drum and bass at their real tempo.\n\n"
    "The name is 2 to 4 lowercase words and the summary one short lowercase sentence, both written for the "
    "player.";

}  // namespace

std::vector<int> starterPads() {
    std::vector<int> pads;
    for (const Part& part : kParts) pads.push_back(part.pad);
    return pads;
}

std::vector<std::string> starterHeaders(const std::string& apiKey, bool splice) {
    std::vector<std::string> headers = {
        "content-type: application/json",
        "x-api-key: " + apiKey,
        std::string("anthropic-version: ") + kClaudeApiVersion,
    };
    // Betas: server-side fallbacks for models that may decline, and the MCP connector for Splice.
    std::string betas = "server-side-fallback-2026-07-01";
    if (splice) betas += ",mcp-client-2025-11-20";
    headers.push_back("anthropic-beta: " + betas);
    return headers;
}

std::string starterRequestBody(const StarterRequest& request) {
    std::string user = "What I want to make today: " + request.prompt + "\n\n";

    std::string library;
    for (const LibrarySound& sound : request.library) {
        for (const Part& part : kParts) {
            if (part.baseNote < 0 && folderAllowed(part, sound.category)) {
                library += sound.path + "\n";
                break;
            }
        }
    }
    if (!library.empty()) {
        user +=
            "These drum sounds are in the app's free sound library. For each drum part you use, you may pick one "
            "whose name fits the style better than the built-in kit and put its exact path in sounds. Leave a "
            "part out of sounds to keep the built-in sound.\n" +
            library + "\n";
    } else {
        user += "There is no sound library on this console: leave sounds empty.\n";
    }
    const bool splice = !request.spliceToken.empty();
    if (splice) {
        user +=
            "Use the Splice tools to search the Splice catalog for 3 to 6 samples that would suit this song, such "
            "as drum loops, a bass or a chord stab. Only search: do not download, buy or share anything. Put each "
            "sample's name and its Splice link in splice, with the part it is for.\n";
    } else {
        user += "Leave splice empty.\n";
    }

    std::string body = "{";
    body += "\"model\":" + jsonString(request.model);
    body += ",\"max_tokens\":16000";
    body += ",\"system\":" + jsonString(kSystemPrompt);
    body += ",\"messages\":[{\"role\":\"user\",\"content\":" + jsonString(user) + "}]";
    body +=
        ",\"output_config\":{\"effort\":\"medium\",\"format\":{\"type\":\"json_schema\",\"schema\":" + planSchema() +
        "}}";
    if (supportsServerFallbacks(request.model)) body += ",\"fallbacks\":\"default\"";
    if (splice) {
        body += ",\"mcp_servers\":[{\"type\":\"url\",\"url\":" + jsonString(kSpliceMcpUrl) +
                ",\"name\":\"splice\",\"authorization_token\":" + jsonString(request.spliceToken) + "}]";
        body += ",\"tools\":[{\"type\":\"mcp_toolset\",\"mcp_server_name\":\"splice\"}]";
    }
    body += "}";
    return body;
}

bool parseStarterResponse(const std::string& body, int httpStatus, StarterPlan& plan, std::string& error) {
    JsonValue response;
    const bool isJson = parseJson(body, response);
    if (httpStatus != 200) {
        const std::string& message = response["error"]["message"].asString();
        if (httpStatus == 401) {
            error = "claude did not accept the key in keys.txt";
        } else if (httpStatus == 429 || httpStatus == 529) {
            error = "claude is busy right now. try again in a minute";
        } else if (!message.empty()) {
            error = "claude: " + message;
        } else {
            error = "claude answered " + std::to_string(httpStatus);
        }
        return false;
    }
    if (!isJson) {
        error = "claude's answer could not be read";
        return false;
    }
    const std::string& stop = response["stop_reason"].asString();
    if (stop == "refusal") {
        error = "claude would not make this one. try other words";
        return false;
    }
    if (stop == "max_tokens") {
        error = "claude's answer was cut off. try a shorter idea";
        return false;
    }
    if (stop == "pause_turn") {
        error = "the search took too long. try again";
        return false;
    }

    // The plan is the last text block: tool calls and their results come before it.
    const JsonValue* text = nullptr;
    for (const JsonValue& block : response["content"].items()) {
        if (block["type"].asString() == "text") text = &block;
    }
    JsonValue answer;
    if (!text || !parseJson((*text)["text"].asString(), answer) || !answer.isObject()) {
        error = "claude's answer was not a beat";
        return false;
    }

    plan = StarterPlan{};
    plan.name = answer["name"].asString();
    plan.summary = answer["summary"].asString();
    plan.tempo = std::max(kMinTempo, std::min(kMaxTempo, static_cast<float>(answer["tempo"].asNumber(120.0))));
    plan.swing = std::max(kMinSwing, std::min(kMaxSwing, static_cast<float>(answer["swing"].asNumber(50.0)) / 100.0f));
    for (int key = 0; key < 12; ++key) {
        if (answer["key"].asString() == drift::keyName(key)) plan.key = key;
    }
    for (int scale = 0; scale < drift::kNumScales; ++scale) {
        if (answer["scale"].asString() == drift::scale(scale).name) plan.scale = scale;
    }
    plan.drone = answer["drone"].asBool();

    for (const JsonValue& part : answer["parts"].items()) {
        const Part* known = findPart(part["part"].asString());
        const int pattern = part["pattern"].asInt(1) - 1;
        if (!known || pattern < 0 || pattern > 1) continue;
        for (const JsonValue& hit : part["hits"].items()) {
            const int step = hit["step"].asInt(0) - 1;
            const int velocity = hit["velocity"].asInt(100);
            if (step < 0 || step >= kNumSteps) continue;
            StarterHit out;
            out.pattern = pattern;
            out.pad = known->pad;
            out.step = step;
            out.value.velocity = static_cast<uint8_t>(std::max(1, std::min(127, velocity)));
            out.value.pitch = static_cast<int8_t>(
                known->baseNote < 0 ? 0 : pitchFor(hit["note"].asInt(known->baseNote), known->baseNote));
            plan.hits.push_back(out);
        }
    }
    if (plan.hits.empty()) {
        error = "claude's beat came back empty. try again";
        return false;
    }

    for (const JsonValue& sound : answer["sounds"].items()) {
        const Part* known = findPart(sound["part"].asString());
        const std::string& path = sound["library_path"].asString();
        if (!known || known->baseNote >= 0 || !isSafeLibraryPath(path)) continue;
        plan.sounds.push_back({known->pad, path});
    }
    for (const JsonValue& idea : answer["splice"].items()) {
        SpliceIdea out;
        out.part = idea["part"].asString();
        out.name = idea["name"].asString();
        out.url = idea["url"].asString();
        if (!out.name.empty()) plan.splice.push_back(out);
    }
    return true;
}

std::string partForSampleFile(const std::string& fileName) {
    // "Open_Hat.WAV" is the open hat, "chords.wav" the chords, also in a song's folder.
    std::string stem = fileName.substr(fileName.find_last_of('/') + 1);
    const size_t dot = stem.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string extension = stem.substr(dot);
    for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (extension != ".wav") return "";
    stem.erase(dot);
    std::string name;
    for (char c : stem) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        name += (c == '_' || c == '-') ? ' ' : c;
    }
    if (name == "chord" || name == "chords") return "chord";
    if (name == "openhat") return "open hat";
    if (name.size() > 1 && name.back() == 's' && findPart(name.substr(0, name.size() - 1))) name.pop_back();
    const Part* part = findPart(name);
    return part && std::strncmp(part->name, "chord ", 6) != 0 ? part->name : "";
}

std::vector<PartSample> matchPartSamples(const std::vector<std::string>& fileNames) {
    std::vector<PartSample> matches;
    std::vector<std::string> taken;  // the first file for a part wins
    for (const std::string& file : fileNames) {
        const std::string part = partForSampleFile(file);
        if (part.empty() || std::find(taken.begin(), taken.end(), part) != taken.end()) continue;
        taken.push_back(part);
        if (part == "chord") {
            // One chord instrument rooted on C on all three voices: each voice moves to where its kit note was.
            for (const char* voice : {"chord low", "chord mid", "chord high"}) {
                const Part* known = findPart(voice);
                matches.push_back({known->pad, file, known->baseNote - 48});
            }
            continue;
        }
        const Part* known = findPart(part);
        // A C anywhere: the bass and the lead keep their octave, the octave of the sample decides.
        matches.push_back({known->pad, file, known->baseNote < 0 ? 0 : (known->baseNote % 12)});
    }
    return matches;
}

std::vector<std::string> partsInUse(const Engine& engine) {
    std::vector<std::string> parts;
    bool chords = false;
    for (const Part& part : kParts) {
        bool used = false;
        for (int pattern = 0; pattern < kNumPatterns && !used; ++pattern) {
            for (int step = 0; step < kNumSteps && !used; ++step) used = engine.step(pattern, part.pad, step).on();
        }
        if (!used) continue;
        if (std::strncmp(part.name, "chord ", 6) == 0) {
            if (!chords) parts.push_back("chord");
            chords = true;
        } else {
            parts.push_back(part.name);
        }
    }
    return parts;
}

std::string samplePrompt(const Engine& engine, const std::string& songName, const std::string& prompt) {
    std::vector<std::string> parts = partsInUse(engine);
    if (parts.empty()) parts = {"kick", "snare", "hat", "bass"};
    const Drift& drift = engine.drift();
    const std::string title = songName.empty() ? "my beat" : songName;
    const int tempo = static_cast<int>(std::lround(engine.tempo()));
    const int swing = static_cast<int>(std::lround(engine.swing() * 100.0f));
    std::string key = drift::keyName(drift.key());
    key[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(key[0])));  // "F#", as musicians write it

    std::string text =
        "I'm making a song called \"" + title + "\" on Switch It Up, a small groovebox on the Nintendo Switch.";
    if (!prompt.empty()) text += " The idea: " + prompt + ".";
    text += " It runs at " + std::to_string(tempo) + " BPM in " + key + " " + drift::scale(drift.scale()).name;
    text += swing > 50 ? ", with " + std::to_string(swing) + "% swing.\n\n" : ".\n\n";
    text +=
        "Help me find one-shot samples on Splice (a single hit or a single note, not loops) for these parts. "
        "Each plays on a pad of the groovebox:\n\n";
    std::string files;
    for (const std::string& part : parts) {
        text += "- " + part;
        if (part == "bass")
            text += ": one sustained bass note, rooted on C. The groovebox plays the bass line by pitching it";
        if (part == "lead") text += ": one note of a lead or melody instrument, rooted on C";
        if (part == "chord") {
            text +=
                ": one note of a chord instrument such as a Rhodes, piano or pad, rooted on C. The groovebox "
                "plays it three times at once to make the chords";
        }
        text += "\n";
        files += (files.empty() ? "" : ", ") + part + ".wav";
    }
    text +=
        "\nIf you can search Splice, give me two or three samples per part with their links and say which fits "
        "best. If you can't, give me the search words and filters (instrument, genre, key, BPM) to type into "
        "splice.com for each part, and what to listen for. Then remind me to save my picks as WAV files named " +
        files + ", each under 20 seconds.\n";
    return text;
}

std::string sampleBrief(const Engine& engine, const std::string& songName, const std::string& prompt,
                        const std::string& folder) {
    const std::string title = songName.empty() ? "my beat" : songName;
    std::string text = "# Sample brief: " + title + "\n\n";
    text +=
        "Paste everything between the lines into ChatGPT, Claude or another assistant. Claude with the Splice "
        "connector turned on searches Splice for you; others suggest what to search for on splice.com. "
        "Download the samples you like, save them under the names given, and copy them to `" +
        folder +
        "` on the SD card. Then open songs in the app (ZL and +) and press R: \"use my samples\" puts each one on "
        "its pad. The app shows this prompt too: L in the songs panel.\n\n---\n\n";
    text += samplePrompt(engine, songName, prompt);
    text += "\n---\n";
    return text;
}

void applyStarterPlan(Engine& engine, const StarterPlan& plan) {
    for (int pattern = 0; pattern < kNumPatterns; ++pattern) engine.clearPattern(pattern);
    engine.setTempo(plan.tempo);
    engine.setSwing(plan.swing);
    Drift& drift = engine.drift();
    drift.setKey(plan.key);
    drift.setScale(plan.scale);
    drift.setOn(plan.drone);
    for (const StarterHit& hit : plan.hits) engine.setStep(hit.pattern, hit.pad, hit.step, hit.value);
    engine.requestPattern(0);
}

}  // namespace siu
