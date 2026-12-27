#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// one parsed JSON value the live bridge client reads
class JsonValue
{
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;
    using Storage = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;

    JsonValue() = default;

    explicit JsonValue(Storage value);

    [[nodiscard]] bool is_null() const;

    [[nodiscard]] bool is_bool() const;

    [[nodiscard]] bool is_number() const;

    [[nodiscard]] bool is_string() const;

    [[nodiscard]] bool is_array() const;

    [[nodiscard]] bool is_object() const;

    [[nodiscard]] bool boolean() const;

    [[nodiscard]] double number() const;

    [[nodiscard]] const std::string& string() const;

    [[nodiscard]] const Array& array() const;

    [[nodiscard]] const Object& object() const;

    [[nodiscard]] const JsonValue* find(std::string_view key) const;

private:
    Storage m_value = nullptr;
};

// parse one complete JSON document, reporting the failure position when invalid
[[nodiscard]] std::optional<JsonValue> parse_json(std::string_view text, std::string* error = nullptr);
