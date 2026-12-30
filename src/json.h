#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace json {

enum class Type { Null, Bool, Number, String, Array, Object };

struct Value {
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    std::map<std::string, Value> object;

    const Value* get(std::string_view key) const;
    Value* get(std::string_view key);
    std::string as_string() const;
    bool as_bool(bool fallback = false) const;
    double as_number(double fallback = 0.0) const;
};

// Parses one complete JSON value. The parser supports UTF-8, all JSON escape
// sequences (including surrogate pairs), and rejects trailing non-whitespace.
bool parse(std::string_view text, Value& result, std::string* error = nullptr);
std::string stringify(const Value& value);
std::string quote(std::string_view utf8);

} // namespace json
