#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include "ipc/discovery.h"

TEST(DiscoveryChecks, writes_a_record_named_by_the_process) {
    // arrange: a scratch directory and the record the app publishes
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "discovery-write";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    const long long pid = studio::current_process_id();
    const studio::DiscoveryRecord record{.protocol = 1, .endpoint = "http://127.0.0.1:1234", .token = "token", .pid = pid};
    // act: write the record
    const std::optional<std::filesystem::path> path = studio::write_discovery_record(record, directory);
    // assert: the record carries the endpoint and the token
    ASSERT_TRUE(path.has_value());
    EXPECT_EQ(path->filename(), std::to_string(pid) + ".json");
    std::ifstream file(*path);
    const std::string document{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    EXPECT_NE(document.find("\"protocol\":1"), std::string::npos);
    EXPECT_NE(document.find("\"endpoint\":\"http://127.0.0.1:1234\""), std::string::npos);
    EXPECT_NE(document.find("\"token\":\"token\""), std::string::npos);
    // act: close the record before removing it, because Windows refuses to remove an open file
    file.close();
    studio::remove_discovery_record(*path);
    // assert: the process publishes nothing after the shutdown
    EXPECT_FALSE(std::filesystem::exists(*path));
    // release the scratch directory
    std::filesystem::remove_all(directory, error);
}

TEST(DiscoveryChecks, generates_a_hexadecimal_token_of_thirty_two_bytes) {
    // arrange / act: two tokens from the process generator
    const std::string first = studio::generate_token();
    const std::string second = studio::generate_token();
    // assert: every token is sixty four hexadecimal digits
    EXPECT_EQ(first.size(), 64U);
    EXPECT_EQ(second.size(), 64U);
    EXPECT_TRUE(std::all_of(first.begin(), first.end(), [](const char character) { return std::isxdigit(static_cast<unsigned char>(character)) != 0; }));
    EXPECT_TRUE(std::all_of(second.begin(), second.end(), [](const char character) { return std::isxdigit(static_cast<unsigned char>(character)) != 0; }));
    // assert: the generator does not repeat a token
    EXPECT_NE(first, second);
}

TEST(DiscoveryChecks, the_process_identifier_is_positive) {
    // arrange / act: the identifier the record is named by
    const long long pid = studio::current_process_id();
    // assert: a running process names a positive identifier
    EXPECT_GT(pid, 0);
}

TEST(DiscoveryChecks, lists_valid_records_oldest_to_newest) {
    // arrange: two valid records and a malformed record in one directory
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "xyce-studio-tests" / "discovery-list";
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    const studio::DiscoveryRecord older{.protocol = 1, .endpoint = "http://127.0.0.1:1000", .token = "old", .pid = 100};
    const studio::DiscoveryRecord newer{.protocol = 1, .endpoint = "http://127.0.0.1:2000", .token = "new", .pid = 200};
    ASSERT_TRUE(studio::write_discovery_record(older, directory).has_value());
    ASSERT_TRUE(studio::write_discovery_record(newer, directory).has_value());
    {
        // write a malformed record that the scan must skip
        std::ofstream malformed(directory / "300.json");
        malformed << "{not json";
    }
    // make the second record newer explicitly
    const std::filesystem::file_time_type old_time = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(10);
    std::filesystem::last_write_time(directory / "100.json", old_time, error);
    std::filesystem::last_write_time(directory / "200.json", std::filesystem::file_time_type::clock::now(), error);
    // act: list the records
    const std::vector<studio::DiscoveryRecord> records = studio::list_discovery_records(directory);
    // assert: the valid records survive in timestamp order
    ASSERT_EQ(records.size(), 2U);
    EXPECT_EQ(records[0].pid, 100);
    EXPECT_EQ(records[0].token, "old");
    EXPECT_EQ(records[1].pid, 200);
    EXPECT_EQ(records[1].token, "new");
    // release the scratch directory
    std::filesystem::remove_all(directory, error);
}
