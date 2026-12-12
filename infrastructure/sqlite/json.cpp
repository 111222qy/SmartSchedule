#include "infrastructure/sqlite/json.h"

#include <cctype>
#include <cstdio>

namespace smartschedule {
namespace json {
namespace {

void appendEscaped(std::string& out, const std::string& value) {
    out.push_back('"');
    for (const unsigned char character : value) {
        switch (character) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (character < 0x20) {
                char buffer[8]{};
                std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(character));
                out += buffer;
            } else {
                out.push_back(static_cast<char>(character));
            }
        }
    }
    out.push_back('"');
}

void appendUtf8(std::string& out, unsigned codePoint) {
    if (codePoint <= 0x7F) {
        out.push_back(static_cast<char>(codePoint));
    } else if (codePoint <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (codePoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else if (codePoint <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (codePoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (codePoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codePoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codePoint & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    JsonValue document() {
        skipWhitespace();
        JsonValue value = parseValue();
        skipWhitespace();
        if (index_ != text_.size()) fail("Trailing characters after JSON document");
        return value;
    }

private:
    [[noreturn]] void fail(const std::string& message) const {
        throw JsonError(message + " at offset " + std::to_string(index_));
    }

    void skipWhitespace() {
        while (index_ < text_.size()) {
            const char character = text_[index_];
            if (character != ' ' && character != '\t' && character != '\n' && character != '\r') break;
            ++index_;
        }
    }

    char peek() const {
        if (index_ >= text_.size()) throw JsonError("Unexpected end of JSON input");
        return text_[index_];
    }

    void expect(char expected) {
        if (peek() != expected) fail(std::string("Expected '") + expected + "'");
        ++index_;
    }

    JsonValue parseValue() {
        switch (peek()) {
        case '{': return parseObject();
        case '[': return parseArray();
        case '"': return JsonValue::text(parseString());
        case 't': expectWord("true"); return JsonValue::boolean(true);
        case 'f': expectWord("false"); return JsonValue::boolean(false);
        case 'n': expectWord("null"); return JsonValue::null();
        default: return JsonValue::number(parseNumber());
        }
    }

    void expectWord(const char* word) {
        for (const char* cursor = word; *cursor != '\0'; ++cursor, ++index_) {
            if (index_ >= text_.size() || text_[index_] != *cursor) fail(std::string("Expected '") + word + "'");
        }
    }

    JsonValue parseObject() {
        expect('{');
        JsonValue::Object members;
        skipWhitespace();
        if (peek() == '}') { ++index_; return JsonValue::object(std::move(members)); }
        for (;;) {
            skipWhitespace();
            std::string key = parseString();
            skipWhitespace();
            expect(':');
            skipWhitespace();
            members.emplace_back(std::move(key), parseValue());
            skipWhitespace();
            if (peek() == ',') { ++index_; continue; }
            expect('}');
            return JsonValue::object(std::move(members));
        }
    }

    JsonValue parseArray() {
        expect('[');
        JsonValue::Array items;
        skipWhitespace();
        if (peek() == ']') { ++index_; return JsonValue::array(std::move(items)); }
        for (;;) {
            skipWhitespace();
            items.push_back(parseValue());
            skipWhitespace();
            if (peek() == ',') { ++index_; continue; }
            expect(']');
            return JsonValue::array(std::move(items));
        }
    }

    unsigned parseHex4() {
        unsigned value = 0;
        for (int digit = 0; digit < 4; ++digit) {
            if (index_ >= text_.size()) fail("Truncated unicode escape");
            const char character = text_[index_++];
            value <<= 4;
            if (character >= '0' && character <= '9') value |= static_cast<unsigned>(character - '0');
            else if (character >= 'a' && character <= 'f') value |= static_cast<unsigned>(character - 'a') + 10;
            else if (character >= 'A' && character <= 'F') value |= static_cast<unsigned>(character - 'A') + 10;
            else fail("Invalid unicode escape digit");
        }
        return value;
    }

    std::string parseString() {
        expect('"');
        std::string value;
        for (;;) {
            if (index_ >= text_.size()) fail("Unterminated string");
            const char character = text_[index_++];
            if (character == '"') return value;
            if (static_cast<unsigned char>(character) < 0x20) fail("Unescaped control character in string");
            if (character != '\\') { value.push_back(character); continue; }
            if (index_ >= text_.size()) fail("Unterminated escape sequence");
            switch (text_[index_++]) {
            case '"': value.push_back('"'); break;
            case '\\': value.push_back('\\'); break;
            case '/': value.push_back('/'); break;
            case 'b': value.push_back('\b'); break;
            case 'f': value.push_back('\f'); break;
            case 'n': value.push_back('\n'); break;
            case 'r': value.push_back('\r'); break;
            case 't': value.push_back('\t'); break;
            case 'u': {
                unsigned codePoint = parseHex4();
                if (codePoint >= 0xD800 && codePoint <= 0xDBFF) {
                    if (index_ + 1 >= text_.size() || text_[index_] != '\\' || text_[index_ + 1] != 'u')
                        fail("Unpaired high surrogate");
                    index_ += 2;
                    const unsigned low = parseHex4();
                    if (low < 0xDC00 || low > 0xDFFF) fail("Invalid low surrogate");
                    codePoint = 0x10000 + ((codePoint - 0xD800) << 10) + (low - 0xDC00);
                } else if (codePoint >= 0xDC00 && codePoint <= 0xDFFF) {
                    fail("Unpaired low surrogate");
                }
                appendUtf8(value, codePoint);
                break;
            }
            default: fail("Unknown escape sequence");
            }
        }
    }

    std::int64_t parseNumber() {
        const std::size_t begin = index_;
        if (index_ < text_.size() && text_[index_] == '-') ++index_;
        bool digitSeen = false;
        std::int64_t magnitude = 0;
        while (index_ < text_.size() && text_[index_] >= '0' && text_[index_] <= '9') {
            const int digit = text_[index_] - '0';
            if (magnitude > (INT64_MAX - digit) / 10) fail("Integer literal out of 64-bit range");
            magnitude = magnitude * 10 + digit;
            digitSeen = true;
            ++index_;
        }
        if (!digitSeen) fail("Expected an integer literal");
        if (index_ < text_.size() && (text_[index_] == '.' || text_[index_] == 'e' || text_[index_] == 'E'))
            fail("Non-integer numbers are not supported by the snapshot contract");
        if (text_[begin] == '-') {
            if (magnitude == 0) fail("Negative zero is not a valid snapshot value");
            return -magnitude;
        }
        return magnitude;
    }

    const std::string& text_;
    std::size_t index_ = 0;
};

[[noreturn]] void typeMismatch(const char* expected) {
    throw JsonError(std::string("Expected ") + expected + " JSON value");
}

}  // namespace

JsonValue JsonValue::boolean(bool value) {
    JsonValue result;
    result.kind_ = Kind::Bool;
    result.boolean_ = value;
    return result;
}

JsonValue JsonValue::number(std::int64_t value) {
    JsonValue result;
    result.kind_ = Kind::Number;
    result.number_ = value;
    return result;
}

JsonValue JsonValue::text(std::string value) {
    JsonValue result;
    result.kind_ = Kind::String;
    result.text_ = std::move(value);
    return result;
}

JsonValue JsonValue::array(Array value) {
    JsonValue result;
    result.kind_ = Kind::Array;
    result.array_ = std::move(value);
    return result;
}

JsonValue JsonValue::object(Object value) {
    JsonValue result;
    result.kind_ = Kind::Object;
    result.object_ = std::move(value);
    return result;
}

bool JsonValue::asBoolean() const {
    if (kind_ != Kind::Bool) typeMismatch("boolean");
    return boolean_;
}

std::int64_t JsonValue::asNumber() const {
    if (kind_ != Kind::Number) typeMismatch("integer");
    return number_;
}

const std::string& JsonValue::asText() const {
    if (kind_ != Kind::String) typeMismatch("string");
    return text_;
}

const JsonValue::Array& JsonValue::asArray() const {
    if (kind_ != Kind::Array) typeMismatch("array");
    return array_;
}

const JsonValue::Object& JsonValue::asObject() const {
    if (kind_ != Kind::Object) typeMismatch("object");
    return object_;
}

const JsonValue* JsonValue::find(const std::string& key) const {
    if (kind_ != Kind::Object) return nullptr;
    for (const auto& [name, value] : object_)
        if (name == key) return &value;
    return nullptr;
}

void JsonValue::append(std::string& out) const {
    switch (kind_) {
    case Kind::Null: out += "null"; break;
    case Kind::Bool: out += boolean_ ? "true" : "false"; break;
    case Kind::Number: out += std::to_string(number_); break;
    case Kind::String: appendEscaped(out, text_); break;
    case Kind::Array: {
        out.push_back('[');
        bool first = true;
        for (const auto& item : array_) {
            if (!first) out.push_back(',');
            first = false;
            item.append(out);
        }
        out.push_back(']');
        break;
    }
    case Kind::Object: {
        out.push_back('{');
        bool first = true;
        for (const auto& [name, value] : object_) {
            if (!first) out.push_back(',');
            first = false;
            appendEscaped(out, name);
            out.push_back(':');
            value.append(out);
        }
        out.push_back('}');
        break;
    }
    }
}

std::string JsonValue::dump() const {
    std::string out;
    append(out);
    return out;
}

JsonValue JsonValue::parse(const std::string& text) { return Parser(text).document(); }

}  // namespace json
}  // namespace smartschedule
