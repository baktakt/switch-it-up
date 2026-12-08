#include "core/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace siu {

namespace {
constexpr int kMaxDepth = 64;
}  // namespace

int JsonValue::asInt(int fallback) const {
    if (type_ != Type::Number || !std::isfinite(number_)) return fallback;
    if (number_ > 2.0e9 || number_ < -2.0e9) return fallback;
    return static_cast<int>(std::lround(number_));
}

const std::string& JsonValue::asString() const {
    static const std::string empty;
    return type_ == Type::String ? string_ : empty;
}

const JsonValue& JsonValue::null() {
    static const JsonValue value;
    return value;
}

const JsonValue& JsonValue::operator[](size_t index) const {
    return (type_ == Type::Array && index < items_.size()) ? items_[index] : null();
}

const JsonValue& JsonValue::operator[](const char* key) const {
    if (type_ != Type::Object) return null();
    for (const auto& member : members_) {
        if (member.first == key) return member.second;
    }
    return null();
}

bool JsonValue::has(const char* key) const {
    if (type_ != Type::Object) return false;
    for (const auto& member : members_) {
        if (member.first == key) return true;
    }
    return false;
}

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    bool parse(JsonValue& out, std::string* error) {
        skipSpace();
        if (!value(out, 0)) return fail(error);
        skipSpace();
        if (pos_ != text_.size()) {
            problem_ = "text after the value";
            return fail(error);
        }
        return true;
    }

private:
    bool fail(std::string* error) {
        if (error) *error = problem_.empty() ? "not json" : problem_;
        return false;
    }

    void skipSpace() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r')) {
            ++pos_;
        }
    }

    bool literal(const char* word) {
        const size_t length = std::strlen(word);
        if (text_.compare(pos_, length, word) != 0) return false;
        pos_ += length;
        return true;
    }

    bool value(JsonValue& out, int depth) {
        if (depth > kMaxDepth) {
            problem_ = "nested too deep";
            return false;
        }
        if (pos_ >= text_.size()) {
            problem_ = "ends too early";
            return false;
        }
        const char c = text_[pos_];
        if (c == '{') return object(out, depth);
        if (c == '[') return array(out, depth);
        if (c == '"') {
            out.type_ = JsonValue::Type::String;
            return string(out.string_);
        }
        if (literal("true")) {
            out.type_ = JsonValue::Type::Bool;
            out.bool_ = true;
            return true;
        }
        if (literal("false")) {
            out.type_ = JsonValue::Type::Bool;
            out.bool_ = false;
            return true;
        }
        if (literal("null")) {
            out.type_ = JsonValue::Type::Null;
            return true;
        }
        return number(out);
    }

    bool number(JsonValue& out) {
        const size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        while (pos_ < text_.size() && (std::strchr("0123456789.eE+-", text_[pos_]) != nullptr)) ++pos_;
        if (pos_ == start) {
            problem_ = "unexpected character";
            return false;
        }
        const std::string digits = text_.substr(start, pos_ - start);
        char* end = nullptr;
        out.number_ = std::strtod(digits.c_str(), &end);
        if (end == digits.c_str() || *end != '\0') {
            problem_ = "bad number";
            return false;
        }
        out.type_ = JsonValue::Type::Number;
        return true;
    }

    static void appendUtf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    bool hex4(unsigned& code) {
        if (pos_ + 4 > text_.size()) return false;
        code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            code <<= 4;
            if (c >= '0' && c <= '9') {
                code |= static_cast<unsigned>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                code |= static_cast<unsigned>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                code |= static_cast<unsigned>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        return true;
    }

    bool string(std::string& out) {
        ++pos_;  // the opening quote
        out.clear();
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= text_.size()) break;
            const char escape = text_[pos_++];
            switch (escape) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned code = 0;
                    if (!hex4(code)) {
                        problem_ = "bad escape";
                        return false;
                    }
                    // A surrogate pair is one character in two escapes.
                    if (code >= 0xD800 && code <= 0xDBFF && text_.compare(pos_, 2, "\\u") == 0) {
                        pos_ += 2;
                        unsigned low = 0;
                        if (!hex4(low)) {
                            problem_ = "bad escape";
                            return false;
                        }
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    }
                    appendUtf8(out, code);
                    break;
                }
                default: problem_ = "bad escape"; return false;
            }
        }
        problem_ = "string never ends";
        return false;
    }

    bool array(JsonValue& out, int depth) {
        ++pos_;
        out.type_ = JsonValue::Type::Array;
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (true) {
            skipSpace();
            out.items_.emplace_back();
            if (!value(out.items_.back(), depth + 1)) return false;
            skipSpace();
            if (pos_ >= text_.size()) break;
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                return true;
            }
            break;
        }
        problem_ = "bad array";
        return false;
    }

    bool object(JsonValue& out, int depth) {
        ++pos_;
        out.type_ = JsonValue::Type::Object;
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (true) {
            skipSpace();
            if (pos_ >= text_.size() || text_[pos_] != '"') break;
            out.members_.emplace_back();
            if (!string(out.members_.back().first)) return false;
            skipSpace();
            if (pos_ >= text_.size() || text_[pos_] != ':') break;
            ++pos_;
            skipSpace();
            if (!value(out.members_.back().second, depth + 1)) return false;
            skipSpace();
            if (pos_ >= text_.size()) break;
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                return true;
            }
            break;
        }
        if (problem_.empty()) problem_ = "bad object";
        return false;
    }

    const std::string& text_;
    size_t pos_ = 0;
    std::string problem_;
};

bool parseJson(const std::string& text, JsonValue& out, std::string* error) {
    out = JsonValue();
    JsonParser parser(text);
    return parser.parse(out, error);
}

std::string jsonString(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char escaped[8];
                    std::snprintf(escaped, sizeof escaped, "\\u%04x", static_cast<unsigned>(c));
                    out += escaped;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
    return out;
}

}  // namespace siu
