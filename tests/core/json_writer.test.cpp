#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>

#include "core/json_writer.h"

TEST(JsonWriterChecks, writes_nested_objects_and_arrays) {
    // arrange: a writer over an object with an array member
    JsonWriter writer;
    // act: write the document
    writer.begin_object();
    writer.key("name").string("run");
    writer.key("values").begin_array().integer(1).unsigned_integer(2).number(3.5).end_array();
    writer.end_object();
    // assert: the document carries the members in order
    EXPECT_EQ(writer.text(), "{\"name\":\"run\",\"values\":[1,2,3.5]}");
}

TEST(JsonWriterChecks, escapes_reserved_string_characters) {
    // arrange: a writer with a string holding every reserved character
    JsonWriter writer;
    // act: write the string
    writer.begin_object();
    writer.key("text").string("a\"b\\c\nd\te\x01");
    writer.end_object();
    // assert: the reserved characters are escaped and the control byte becomes a unicode escape
    EXPECT_EQ(writer.text(), "{\"text\":\"a\\\"b\\\\c\\nd\\te\\u0001\"}");
}

TEST(JsonWriterChecks, writes_non_finite_numbers_as_null) {
    // arrange: a writer with the non-finite values
    JsonWriter writer;
    // act: write the values
    writer.begin_array().number(std::numeric_limits<double>::infinity()).number(std::numeric_limits<double>::quiet_NaN()).end_array();
    // assert: both non-finite values read as null
    EXPECT_EQ(writer.text(), "[null,null]");
}

TEST(JsonWriterChecks, writes_booleans_and_null) {
    // arrange: a writer over an object
    JsonWriter writer;
    // act: write the literals
    writer.begin_object();
    writer.key("enabled").boolean(true);
    writer.key("disabled").boolean(false);
    writer.key("missing").null();
    writer.end_object();
    // assert: the document carries the literals
    EXPECT_EQ(writer.text(), "{\"enabled\":true,\"disabled\":false,\"missing\":null}");
}
