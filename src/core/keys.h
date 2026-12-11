// The keys that turn on the features that talk to outside services. They live
// in keys.txt in the data folder, which the player writes by hand on a
// computer. Without the file, or without a key in it, the app shows nothing
// of those features: no song starter, no sample prompt, no briefs on the card.
//
//     sway keys 1                  <- or switch-it-up keys 1, from before the new name
//     claude-key sk-ant-...        <- an Anthropic API key: turns on the song starter
//     claude-model claude-opus-5-5 <- optional, the model the song starter asks
//     splice-token ...             <- optional, experimental: lets the song starter
//                                     search Splice for matching samples
//
// Lines the app does not know are skipped. The keys are never written to the
// log or shown on screen.
#pragma once

#include <string>

namespace siu {

constexpr const char* kDefaultClaudeModel = "claude-opus-5-5";

struct Keys {
    std::string claudeKey;
    std::string claudeModel = kDefaultClaudeModel;
    std::string spliceToken;

    bool songStarter() const { return !claudeKey.empty(); }
    bool splice() const { return songStarter() && !spliceToken.empty(); }
};

// Returns false when the text is not a keys file.
bool parseKeys(Keys& keys, const std::string& text);
bool loadKeys(Keys& keys, const std::string& path);

}  // namespace siu
