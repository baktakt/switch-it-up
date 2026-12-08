// A small JSON reader and the escaping a JSON writer needs. Enough for the
// answers of a web API: no exceptions, a depth limit, and numbers as double.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace siu {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isString() const { return type_ == Type::String; }
    bool isNumber() const { return type_ == Type::Number; }

    // The value, or the fallback when it has another type.
    bool asBool(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    double asNumber(double fallback = 0.0) const { return type_ == Type::Number ? number_ : fallback; }
    int asInt(int fallback = 0) const;
    const std::string& asString() const;  // empty when not a string

    // Arrays.
    size_t size() const { return items_.size(); }
    const JsonValue& operator[](size_t index) const;
    const JsonValue& operator[](int index) const { return index < 0 ? null() : (*this)[static_cast<size_t>(index)]; }
    const std::vector<JsonValue>& items() const { return items_; }

    // Objects: a missing key gives a null value.
    const JsonValue& operator[](const char* key) const;
    bool has(const char* key) const;
    const std::vector<std::pair<std::string, JsonValue>>& members() const { return members_; }

    static const JsonValue& null();

private:
    friend class JsonParser;
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<JsonValue> items_;
    std::vector<std::pair<std::string, JsonValue>> members_;
};

// Returns false with a short reason in `error` when the text is not one JSON value.
bool parseJson(const std::string& text, JsonValue& out, std::string* error = nullptr);

// "say \"hi\"" with the quotes around it, ready to put into JSON.
std::string jsonString(const std::string& text);

}  // namespace siu
