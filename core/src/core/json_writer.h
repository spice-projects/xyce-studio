#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// builds a JSON document with the small surface the live bridge needs
class JsonWriter
{
public:
    JsonWriter() = default;

    JsonWriter(const JsonWriter&) = delete;

    JsonWriter& operator=(const JsonWriter&) = delete;

    // open an object, which the next members fill
    JsonWriter& begin_object();

    // close the object the writer is inside
    JsonWriter& end_object();

    // open an array, which the next values fill
    JsonWriter& begin_array();

    // close the array the writer is inside
    JsonWriter& end_array();

    // write the name of the next object member
    JsonWriter& key(std::string_view name);

    // write a string value, escaping the characters JSON reserves
    JsonWriter& string(std::string_view value);

    // write a finite number, or null when the value is not finite
    JsonWriter& number(double value);

    // write an integer value
    JsonWriter& integer(std::int64_t value);

    // write an unsigned integer value
    JsonWriter& unsigned_integer(std::uint64_t value);

    // write a boolean value
    JsonWriter& boolean(bool value);

    // write the null literal
    JsonWriter& null();

    // hand out the document built so far
    [[nodiscard]] const std::string& text() const;

    // hand out the document and reset the writer
    [[nodiscard]] std::string take();

private:
    // write the separator a value needs
    void before_value();

    // write the separator a key needs
    void before_key();

    // the document under construction
    std::string m_text;

    // whether each open container still waits for its first member
    std::vector<bool> m_first;

    // whether the last token was a key, whose value takes no separator
    bool m_after_key = false;
};
