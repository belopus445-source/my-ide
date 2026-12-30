#include "json.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>

namespace json {
namespace {

void append_utf8(std::string& out, unsigned int cp) {
    if (cp <= 0x7f) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7ff) {
        out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp <= 0xffff) {
        out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

class Parser {
public:
    Parser(std::string_view text, std::string* error)
        : text_(text), error_(error) {}

    bool run(Value& result) {
        skip_space();
        if (!parse_value(result, 0)) return false;
        skip_space();
        if (pos_ != text_.size()) return fail("лишние данные после JSON");
        return true;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
    std::string* error_;

    bool fail(const std::string& message) {
        if (error_ && error_->empty()) {
            std::ostringstream ss;
            ss << message << " (байтовое смещение " << pos_ << ")";
            *error_ = ss.str();
        }
        return false;
    }

    void skip_space() {
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool consume(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parse_value(Value& out, int depth) {
        if (depth > 128) return fail("слишком большая вложенность JSON");
        if (pos_ >= text_.size()) return fail("неожиданный конец JSON");
        char c = text_[pos_];
        if (c == '{') return parse_object(out, depth + 1);
        if (c == '[') return parse_array(out, depth + 1);
        if (c == '"') {
            out.type = Type::String;
            return parse_string(out.string);
        }
        if (c == 't' && text_.substr(pos_, 4) == "true") {
            pos_ += 4; out.type = Type::Bool; out.boolean = true; return true;
        }
        if (c == 'f' && text_.substr(pos_, 5) == "false") {
            pos_ += 5; out.type = Type::Bool; out.boolean = false; return true;
        }
        if (c == 'n' && text_.substr(pos_, 4) == "null") {
            pos_ += 4; out.type = Type::Null; return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number(out);
        return fail("ожидалось значение JSON");
    }

    bool parse_string(std::string& out) {
        if (!consume('"')) return fail("ожидалась строка");
        out.clear();
        while (pos_ < text_.size()) {
            unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return fail("управляющий символ в строке");
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= text_.size()) return fail("неизвестный escape");
            char esc = text_[pos_++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    unsigned int cp = 0;
                    if (!read_hex4(cp)) return false;
                    if (cp >= 0xd800 && cp <= 0xdbff) {
                        if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u')
                            return fail("отсутствует low surrogate");
                        pos_ += 2;
                        unsigned int low = 0;
                        if (!read_hex4(low)) return false;
                        if (low < 0xdc00 || low > 0xdfff) return fail("неправильный low surrogate");
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                        return fail("неожиданный low surrogate");
                    }
                    append_utf8(out, cp);
                    break;
                }
                default: return fail("неизвестный escape");
            }
        }
        return fail("незакрытая строка");
    }

    bool read_hex4(unsigned int& value) {
        if (pos_ + 4 > text_.size()) return fail("короткий Unicode escape");
        value = 0;
        for (int i = 0; i < 4; ++i) {
            int d = hex_digit(text_[pos_++]);
            if (d < 0) return fail("неправильный Unicode escape");
            value = (value << 4) | static_cast<unsigned int>(d);
        }
        return true;
    }

    bool parse_number(Value& out) {
        size_t start = pos_;
        if (consume('-') && pos_ >= text_.size()) return fail("короткое число");
        if (consume('0')) {
            if (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
                return fail("ведущий ноль в числе");
        } else {
            if (pos_ >= text_.size() || text_[pos_] < '1' || text_[pos_] > '9')
                return fail("неправильное число");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (consume('.')) {
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9')
                return fail("неправильная дробная часть");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9')
                return fail("неправильная степень");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        std::string token(text_.substr(start, pos_ - start));
        char* end = nullptr;
        errno = 0;
        double value = std::strtod(token.c_str(), &end);
        if (errno == ERANGE || end != token.c_str() + token.size() || !std::isfinite(value))
            return fail("число вне допустимого диапазона");
        out.type = Type::Number;
        out.number = value;
        return true;
    }

    bool parse_array(Value& out, int depth) {
        consume('[');
        out.type = Type::Array;
        out.array.clear();
        skip_space();
        if (consume(']')) return true;
        while (pos_ < text_.size()) {
            Value item;
            if (!parse_value(item, depth)) return false;
            out.array.push_back(std::move(item));
            skip_space();
            if (consume(']')) return true;
            if (!consume(',')) return fail("ожидалась запятая в массиве");
            skip_space();
        }
        return fail("незакрытый массив");
    }

    bool parse_object(Value& out, int depth) {
        consume('{');
        out.type = Type::Object;
        out.object.clear();
        skip_space();
        if (consume('}')) return true;
        while (pos_ < text_.size()) {
            std::string key;
            if (!parse_string(key)) return false;
            skip_space();
            if (!consume(':')) return fail("ожидалось : после ключа");
            skip_space();
            Value value;
            if (!parse_value(value, depth)) return false;
            out.object[key] = std::move(value);
            skip_space();
            if (consume('}')) return true;
            if (!consume(',')) return fail("ожидалась запятая в объекте");
            skip_space();
        }
        return fail("незакрытый объект");
    }
};

void stringify_value(const Value& value, std::string& out) {
    switch (value.type) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += value.boolean ? "true" : "false"; break;
        case Type::Number: {
            std::ostringstream ss;
            ss << std::setprecision(15) << value.number;
            out += ss.str();
            break;
        }
        case Type::String: out += quote(value.string); break;
        case Type::Array: {
            out.push_back('[');
            for (size_t i = 0; i < value.array.size(); ++i) {
                if (i) out.push_back(',');
                stringify_value(value.array[i], out);
            }
            out.push_back(']');
            break;
        }
        case Type::Object: {
            out.push_back('{');
            bool first = true;
            for (const auto& [key, item] : value.object) {
                if (!first) out.push_back(',');
                first = false;
                out += quote(key);
                out.push_back(':');
                stringify_value(item, out);
            }
            out.push_back('}');
            break;
        }
    }
}

} // namespace

const Value* Value::get(std::string_view key) const {
    if (type != Type::Object) return nullptr;
    auto it = object.find(std::string(key));
    return it == object.end() ? nullptr : &it->second;
}

Value* Value::get(std::string_view key) {
    if (type != Type::Object) return nullptr;
    auto it = object.find(std::string(key));
    return it == object.end() ? nullptr : &it->second;
}

std::string Value::as_string() const {
    if (type == Type::String) return string;
    if (type == Type::Number) {
        std::ostringstream ss;
        ss << std::setprecision(15) << number;
        return ss.str();
    }
    if (type == Type::Bool) return boolean ? "true" : "false";
    return {};
}

bool Value::as_bool(bool fallback) const {
    return type == Type::Bool ? boolean : fallback;
}

double Value::as_number(double fallback) const {
    return type == Type::Number ? number : fallback;
}

bool parse(std::string_view text, Value& result, std::string* error) {
    if (error) error->clear();
    Parser parser(text, error);
    Value parsed;
    if (!parser.run(parsed)) return false;
    result = std::move(parsed);
    return true;
}

std::string quote(std::string_view utf8) {
    std::string out;
    out.push_back('"');
    for (unsigned char c : utf8) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    const char* digits = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(digits[c >> 4]);
                    out.push_back(digits[c & 15]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
    return out;
}

std::string stringify(const Value& value) {
    std::string out;
    stringify_value(value, out);
    return out;
}

} // namespace json
