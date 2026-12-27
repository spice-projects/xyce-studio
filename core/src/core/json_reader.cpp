#include "core/json_reader.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

JsonValue::JsonValue(std::nullptr_t value) :
    m_value(value) {}

JsonValue::JsonValue(const bool value) :
    m_value(value) {}

JsonValue::JsonValue(const double value) :
    m_value(value) {}

JsonValue::JsonValue(std::string value) :
    m_value(std::move(value)) {}

JsonValue::JsonValue(Array value) :
    m_value(std::make_shared<const Array>(std::move(value))) {}

JsonValue::JsonValue(Object value) :
    m_value(std::make_shared<const Object>(std::move(value))) {}

bool JsonValue::is_null() const { return std::holds_alternative<std::nullptr_t>(m_value); }

bool JsonValue::is_bool() const { return std::holds_alternative<bool>(m_value); }

bool JsonValue::is_number() const { return std::holds_alternative<double>(m_value); }

bool JsonValue::is_string() const { return std::holds_alternative<std::string>(m_value); }

bool JsonValue::is_array() const {
    // check for the array storage pointer
    const auto* array = std::get_if<std::shared_ptr<const Array>>(&m_value);
    // an empty pointer still names a valid array
    return array != nullptr && *array != nullptr;
}

bool JsonValue::is_object() const {
    // check for the object storage pointer
    const auto* object = std::get_if<std::shared_ptr<const Object>>(&m_value);
    // an empty pointer still names a valid object
    return object != nullptr && *object != nullptr;
}

bool JsonValue::boolean() const { return std::get<bool>(m_value); }

double JsonValue::number() const { return std::get<double>(m_value); }

const std::string& JsonValue::string() const { return std::get<std::string>(m_value); }

const JsonValue::Array& JsonValue::array() const { return *std::get<std::shared_ptr<const Array>>(m_value); }

const JsonValue::Object& JsonValue::object() const { return *std::get<std::shared_ptr<const Object>>(m_value); }

const JsonValue* JsonValue::find(const std::string_view key) const {
    // non-object values carry no member
    if (!is_object())
        return nullptr;
    // look up the member by name
    const Object& members = object();
    // find the requested member
    const auto it = members.find(std::string(key));
    // hand out the member or nothing
    return it != members.end() ? &it->second : nullptr;
}

namespace
{
    // parser cursor over one json document
    class Parser
    {
    public:
        explicit Parser(const std::string_view text) :
            m_text(text) {}

        [[nodiscard]] std::optional<JsonValue> parse(std::string* error) {
            // skip leading whitespace before the root value
            skip_whitespace();
            // parse the root value
            std::optional<JsonValue> value = parse_value();
            // reject malformed documents
            if (!value) {
                // report the parser diagnostic
                if (error != nullptr)
                    *error = m_error.empty() ? "invalid json" : m_error;
                // hand out nothing
                return std::nullopt;
            }
            // skip trailing whitespace after the root value
            skip_whitespace();
            // reject trailing garbage
            if (m_position != m_text.size()) {
                // report the trailing text
                if (error != nullptr)
                    *error = "unexpected trailing characters";
                // hand out nothing
                return std::nullopt;
            }
            // hand out the parsed document
            return value;
        }

    private:
        // skip json whitespace characters
        void skip_whitespace() {
            // advance over whitespace
            while (m_position < m_text.size() && std::isspace(static_cast<unsigned char>(m_text[m_position])) != 0)
                ++m_position;
        }

        // record one parse failure
        std::nullopt_t fail(const char* message) {
            // keep the first failure
            if (m_error.empty())
                m_error = message;
            // hand out nothing
            return std::nullopt;
        }

        // parse one value at the cursor
        std::optional<JsonValue> parse_value() {
            // skip whitespace before the value
            skip_whitespace();
            // reject a missing value
            if (m_position >= m_text.size())
                return fail("unexpected end of json");
            // inspect the leading character
            const char character = m_text[m_position];
            // parse a literal value
            if (character == 'n')
                return parse_literal("null", JsonValue(nullptr));
            // parse a boolean literal
            if (character == 't')
                return parse_literal("true", JsonValue(true));
            // parse a false literal
            if (character == 'f')
                return parse_literal("false", JsonValue(false));
            // parse a quoted string
            if (character == '"')
                return parse_string();
            // parse an object
            if (character == '{')
                return parse_object();
            // parse an array
            if (character == '[')
                return parse_array();
            // parse a number
            if (character == '-' || std::isdigit(static_cast<unsigned char>(character)) != 0)
                return parse_number();
            // reject an unsupported token
            return fail("unexpected json value");
        }

        // parse one keyword literal
        std::optional<JsonValue> parse_literal(const std::string_view literal, JsonValue value) {
            // compare the literal text
            if (m_text.substr(m_position, literal.size()) != literal)
                return fail("invalid json literal");
            // advance past the literal
            m_position += literal.size();
            // hand out the literal value
            return value;
        }

        // parse one quoted string
        std::optional<JsonValue> parse_string_value() {
            // skip whitespace before the quote
            skip_whitespace();
            // require an opening quote
            if (m_position >= m_text.size() || m_text[m_position] != '"')
                return fail("expected string");
            // skip the opening quote
            ++m_position;
            // accumulate decoded characters
            std::string result;
            // consume until the closing quote
            while (m_position < m_text.size()) {
                // read one source character
                const char character = m_text[m_position++];
                // finish at the closing quote
                if (character == '"')
                    return JsonValue(std::move(result));
                // decode an escape sequence
                if (character == '\\') {
                    // require an escape character
                    if (m_position >= m_text.size())
                        return fail("unterminated escape");
                    // read the escaped character
                    const char escaped = m_text[m_position++];
                    // decode common escapes
                    if (escaped == '"' || escaped == '\\' || escaped == '/')
                        result.push_back(escaped);
                    // decode whitespace escapes
                    else if (escaped == 'b')
                        result.push_back('\b');
                    // decode form feed
                    else if (escaped == 'f')
                        result.push_back('\f');
                    // decode newline
                    else if (escaped == 'n')
                        result.push_back('\n');
                    // decode carriage return
                    else if (escaped == 'r')
                        result.push_back('\r');
                    // decode tab
                    else if (escaped == 't')
                        result.push_back('\t');
                    // decode a unicode escape as utf-8
                    else if (escaped == 'u') {
                        // read the four hex digits
                        if (m_position + 4 > m_text.size())
                            return fail("truncated unicode escape");
                        // build the code point
                        unsigned int code_point = 0;
                        // decode every hex digit
                        for (int index = 0; index < 4; ++index) {
                            // read one hex digit
                            const char digit = m_text[m_position++];
                            // convert the digit value
                            code_point <<= 4;
                            // decode a decimal digit
                            if (digit >= '0' && digit <= '9')
                                code_point |= static_cast<unsigned int>(digit - '0');
                            // decode a lower hex digit
                            else if (digit >= 'a' && digit <= 'f')
                                code_point |= static_cast<unsigned int>(digit - 'a' + 10);
                            // decode an upper hex digit
                            else if (digit >= 'A' && digit <= 'F')
                                code_point |= static_cast<unsigned int>(digit - 'A' + 10);
                            // reject a non-hex digit
                            else
                                return fail("invalid unicode escape");
                        }
                        // encode one or two utf-8 sequences
                        if (code_point < 0x80)
                            result.push_back(static_cast<char>(code_point));
                        // encode two bytes
                        else if (code_point < 0x800) {
                            // append the two byte encoding
                            result.push_back(static_cast<char>(0xC0U | (code_point >> 6)));
                            result.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
                        }
                        // encode three bytes
                        else {
                            // append the three byte encoding
                            result.push_back(static_cast<char>(0xE0U | (code_point >> 12)));
                            result.push_back(static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
                            result.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
                        }
                    }
                    // reject an unknown escape
                    else
                        return fail("invalid escape sequence");
                }
                // reject a raw control character
                else if (static_cast<unsigned char>(character) < 0x20)
                    return fail("control character in string");
                // keep an ordinary character
                else
                    result.push_back(character);
            }
            // reject an unterminated string
            return fail("unterminated string");
        }

        // parse one string and wrap it as a value
        std::optional<JsonValue> parse_string() {
            // parse the string text
            std::optional<JsonValue> value = parse_string_value();
            // hand out the wrapped string
            return value;
        }

        // parse one number
        std::optional<JsonValue> parse_number() {
            // find the end of the number token
            const size_t start = m_position;
            // consume an optional sign
            if (m_position < m_text.size() && m_text[m_position] == '-')
                ++m_position;
            // consume the integer digits
            while (m_position < m_text.size() && std::isdigit(static_cast<unsigned char>(m_text[m_position])) != 0)
                ++m_position;
            // consume an optional fraction
            if (m_position < m_text.size() && m_text[m_position] == '.') {
                // skip the decimal point
                ++m_position;
                // consume the fraction digits
                while (m_position < m_text.size() && std::isdigit(static_cast<unsigned char>(m_text[m_position])) != 0)
                    ++m_position;
            }
            // consume an optional exponent
            if (m_position < m_text.size() && (m_text[m_position] == 'e' || m_text[m_position] == 'E')) {
                // skip the exponent marker
                ++m_position;
                // consume an optional exponent sign
                if (m_position < m_text.size() && (m_text[m_position] == '+' || m_text[m_position] == '-'))
                    ++m_position;
                // consume the exponent digits
                while (m_position < m_text.size() && std::isdigit(static_cast<unsigned char>(m_text[m_position])) != 0)
                    ++m_position;
            }
            // copy the token text
            const std::string token(m_text.substr(start, m_position - start));
            // parse the complete token
            char* end = nullptr;
            // convert the number
            const double value = std::strtod(token.c_str(), &end);
            // reject a partial or non-finite number
            if (end == token.c_str() || *end != '\0' || !std::isfinite(value))
                return fail("invalid json number");
            // hand out the number value
            return JsonValue(value);
        }

        // parse one array
        std::optional<JsonValue> parse_array() {
            // skip the opening bracket
            ++m_position;
            // collect the array elements
            JsonValue::Array values;
            // skip whitespace before the first element
            skip_whitespace();
            // finish an empty array
            if (m_position < m_text.size() && m_text[m_position] == ']') {
                // skip the closing bracket
                ++m_position;
                // hand out the empty array
                return JsonValue(std::move(values));
            }
            // consume comma-separated elements
            while (true) {
                // parse one element
                std::optional<JsonValue> value = parse_value();
                // stop on a malformed element
                if (!value)
                    return std::nullopt;
                // append the element
                values.push_back(std::move(*value));
                // skip whitespace before the separator
                skip_whitespace();
                // require a separator or closing bracket
                if (m_position >= m_text.size())
                    return fail("unterminated array");
                // finish the array at the closing bracket
                if (m_text[m_position] == ']') {
                    // skip the closing bracket
                    ++m_position;
                    // hand out the array
                    return JsonValue(std::move(values));
                }
                // require a comma between elements
                if (m_text[m_position] != ',')
                    return fail("expected comma in array");
                // skip the comma
                ++m_position;
            }
        }

        // parse one object
        std::optional<JsonValue> parse_object() {
            // skip the opening brace
            ++m_position;
            // collect the object members
            JsonValue::Object members;
            // skip whitespace before the first member
            skip_whitespace();
            // finish an empty object
            if (m_position < m_text.size() && m_text[m_position] == '}') {
                // skip the closing brace
                ++m_position;
                // hand out the empty object
                return JsonValue(std::move(members));
            }
            // consume comma-separated members
            while (true) {
                // parse the member name
                std::optional<JsonValue> key = parse_string_value();
                // stop on a malformed name
                if (!key)
                    return std::nullopt;
                // skip whitespace before the colon
                skip_whitespace();
                // require the colon
                if (m_position >= m_text.size() || m_text[m_position] != ':')
                    return fail("expected colon in object");
                // skip the colon
                ++m_position;
                // parse the member value
                std::optional<JsonValue> value = parse_value();
                // stop on a malformed value
                if (!value)
                    return std::nullopt;
                // store the member
                members.insert_or_assign(key->string(), std::move(*value));
                // skip whitespace before the separator
                skip_whitespace();
                // require a separator or closing brace
                if (m_position >= m_text.size())
                    return fail("unterminated object");
                // finish the object at the closing brace
                if (m_text[m_position] == '}') {
                    // skip the closing brace
                    ++m_position;
                    // hand out the object
                    return JsonValue(std::move(members));
                }
                // require a comma between members
                if (m_text[m_position] != ',')
                    return fail("expected comma in object");
                // skip the comma
                ++m_position;
            }
        }

        // source text under parse
        std::string_view m_text;

        // cursor position in the source text
        size_t m_position = 0;

        // first failure diagnostic
        std::string m_error;
    };
} // namespace

std::optional<JsonValue> parse_json(const std::string_view text, std::string* error) {
    // parse the complete document
    return Parser(text).parse(error);
}
