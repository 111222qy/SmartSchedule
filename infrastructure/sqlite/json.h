#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace smartschedule {
namespace json {

// Minimal JSON document model. Only integers are modelled as numbers: the
// snapshot contract forbids reading IDs, revisions, penalties or counters
// through a floating point type.
class JsonError : public std::runtime_error {
public:
    explicit JsonError(const std::string& message) : std::runtime_error(message) {}
};

class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::vector<std::pair<std::string, JsonValue>>;

    JsonValue() = default;
    static JsonValue null() { return JsonValue(); }
    static JsonValue boolean(bool value);
    static JsonValue number(std::int64_t value);
    static JsonValue text(std::string value);
    static JsonValue array(Array value);
    static JsonValue object(Object value);

    bool isNull() const noexcept { return kind_ == Kind::Null; }
    bool isBoolean() const noexcept { return kind_ == Kind::Bool; }
    bool isNumber() const noexcept { return kind_ == Kind::Number; }
    bool isText() const noexcept { return kind_ == Kind::String; }
    bool isArray() const noexcept { return kind_ == Kind::Array; }
    bool isObject() const noexcept { return kind_ == Kind::Object; }

    bool asBoolean() const;
    std::int64_t asNumber() const;
    const std::string& asText() const;
    const Array& asArray() const;
    const Object& asObject() const;

    // Returns nullptr when the key is absent; a present-but-null member is
    // returned as a null JsonValue.
    const JsonValue* find(const std::string& key) const;

    std::string dump() const;
    static JsonValue parse(const std::string& text);

private:
    enum class Kind { Null, Bool, Number, String, Array, Object };
    void append(std::string& out) const;

    Kind kind_ = Kind::Null;
    bool boolean_ = false;
    std::int64_t number_ = 0;
    std::string text_;
    Array array_;
    Object object_;
};

}  // namespace json
}  // namespace smartschedule
