#include <gtest/gtest.h>

#include <string>
#include <variant>

#include "core/json_reader.h"

TEST(JsonReaderChecks, parses_objects_arrays_and_strings) {
    // arrange: a document carrying the field shapes the bridge uses
    const std::string text = R"({"protocol":1,"endpoint":"http://127.0.0.1:1234","ok":true,"missing":null,"items":[2,"a\nb",false],"nested":{"value":-1.5}})";
    // act: parse the document
    const std::optional<JsonValue> document = parse_json(text);
    // assert: the root object and its members match the source
    ASSERT_TRUE(document.has_value());
    ASSERT_TRUE(document->is_object());
    const JsonValue* protocol = document->find("protocol");
    ASSERT_NE(protocol, nullptr);
    EXPECT_DOUBLE_EQ(protocol->number(), 1.0);
    const JsonValue* endpoint = document->find("endpoint");
    ASSERT_NE(endpoint, nullptr);
    EXPECT_EQ(endpoint->string(), "http://127.0.0.1:1234");
    const JsonValue* ok = document->find("ok");
    ASSERT_NE(ok, nullptr);
    EXPECT_TRUE(ok->boolean());
    const JsonValue* missing = document->find("missing");
    ASSERT_NE(missing, nullptr);
    EXPECT_TRUE(missing->is_null());
    const JsonValue* items = document->find("items");
    ASSERT_NE(items, nullptr);
    ASSERT_EQ(items->array().size(), 3U);
    EXPECT_DOUBLE_EQ(items->array()[0].number(), 2.0);
    EXPECT_EQ(items->array()[1].string(), "a\nb");
    EXPECT_FALSE(items->array()[2].boolean());
    const JsonValue* nested = document->find("nested");
    ASSERT_NE(nested, nullptr);
    const JsonValue* value = nested->find("value");
    ASSERT_NE(value, nullptr);
    EXPECT_DOUBLE_EQ(value->number(), -1.5);
}

TEST(JsonReaderChecks, rejects_malformed_documents) {
    // arrange: malformed, truncated and trailing-garbage inputs
    std::string error;
    // act / assert: a truncated object reports a diagnostic
    EXPECT_FALSE(parse_json("{\"a\":", &error).has_value());
    EXPECT_FALSE(error.empty());
    // act / assert: trailing characters are rejected
    EXPECT_FALSE(parse_json("{} trailing").has_value());
    // act / assert: a bad escape is rejected
    EXPECT_FALSE(parse_json("\"\\q\"").has_value());
}
