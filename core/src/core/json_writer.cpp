#include "core/json_writer.h"

#include <charconv>
#include <cmath>
#include <iterator>
#include <system_error>

namespace
{
    // append one string with the characters JSON reserves escaped
    void append_escaped(std::string& target, const std::string_view value) {
        // the hexadecimal digits a control character escape uses
        constexpr char HEX[] = "0123456789abcdef";
        // walk the input one byte at a time, so utf-8 passes through unchanged
        for (const char character : value) {
            // switch over the characters that need a short escape
            switch (character) {
            case '"':
                target += "\\\"";
                break;
            case '\\':
                target += "\\\\";
                break;
            case '\b':
                target += "\\b";
                break;
            case '\f':
                target += "\\f";
                break;
            case '\n':
                target += "\\n";
                break;
            case '\r':
                target += "\\r";
                break;
            case '\t':
                target += "\\t";
                break;
            default:
                // a control character becomes a unicode escape
                if (static_cast<unsigned char>(character) < 0x20) {
                    target += "\\u00";
                    target += HEX[(static_cast<unsigned char>(character) >> 4) & 0x0f];
                    target += HEX[static_cast<unsigned char>(character) & 0x0f];
                }
                else {
                    target += character;
                }
                break;
            }
        }
    }

    // append a number in the shortest form that round-trips
    void append_number(std::string& target, const double value) {
        // json has no representation for a non-finite number
        if (!std::isfinite(value)) {
            target += "null";
            return;
        }
        // the buffer the conversion writes into
        char buffer[64] = {};
        // convert with the general format, which keeps small values short
        const std::to_chars_result result = std::to_chars(buffer, buffer + std::size(buffer), value, std::chars_format::general);
        // fall back to zero if the conversion failed
        if (result.ec != std::errc{}) {
            target += "0";
            return;
        }
        // append the converted token
        target.append(buffer, result.ptr);
    }
} // namespace

JsonWriter& JsonWriter::begin_object() {
    // a value takes the separator the container state requires
    before_value();
    // open the object
    m_text += '{';
    // the object waits for its first member
    m_first.push_back(true);
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::end_object() {
    // close the object
    m_text += '}';
    // leave the object state
    if (!m_first.empty())
        m_first.pop_back();
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::begin_array() {
    // a value takes the separator the container state requires
    before_value();
    // open the array
    m_text += '[';
    // the array waits for its first value
    m_first.push_back(true);
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::end_array() {
    // close the array
    m_text += ']';
    // leave the array state
    if (!m_first.empty())
        m_first.pop_back();
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::key(const std::string_view name) {
    // a key takes the separator the object state requires
    before_key();
    // open the quoted key
    m_text += '"';
    // append the escaped key
    append_escaped(m_text, name);
    // close the key and start its value
    m_text += "\":";
    // the next value belongs to this key
    m_after_key = true;
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::string(const std::string_view value) {
    // a value takes the separator the container state requires
    before_value();
    // open the quoted value
    m_text += '"';
    // append the escaped content
    append_escaped(m_text, value);
    // close the value
    m_text += '"';
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::number(const double value) {
    // a value takes the separator the container state requires
    before_value();
    // append the converted number
    append_number(m_text, value);
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::integer(const std::int64_t value) {
    // a value takes the separator the container state requires
    before_value();
    // append the converted integer
    m_text += std::to_string(value);
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::unsigned_integer(const std::uint64_t value) {
    // a value takes the separator the container state requires
    before_value();
    // append the converted integer
    m_text += std::to_string(value);
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::boolean(const bool value) {
    // a value takes the separator the container state requires
    before_value();
    // append the boolean literal
    m_text += value ? "true" : "false";
    // hand the writer back for chaining
    return *this;
}

JsonWriter& JsonWriter::null() {
    // a value takes the separator the container state requires
    before_value();
    // append the null literal
    m_text += "null";
    // hand the writer back for chaining
    return *this;
}

const std::string& JsonWriter::text() const { return m_text; }

std::string JsonWriter::take() {
    // hand the document to the caller
    return std::move(m_text);
}

void JsonWriter::before_value() {
    // a value that follows a key takes no separator
    if (m_after_key) {
        m_after_key = false;
        return;
    }
    // the document root takes no separator
    if (m_first.empty())
        return;
    // every member after the first takes a comma
    if (!m_first.back())
        m_text += ',';
    // the container no longer waits for its first member
    m_first.back() = false;
}

void JsonWriter::before_key() {
    // the document root takes no separator
    if (m_first.empty())
        return;
    // every member after the first takes a comma
    if (!m_first.back())
        m_text += ',';
    // the object no longer waits for its first member
    m_first.back() = false;
}
