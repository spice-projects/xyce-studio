#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace studio
{
    // one discovery record a running app publishes for clients
    struct DiscoveryRecord
    {
        // the protocol version the endpoint speaks
        int protocol = 1;

        // the loopback endpoint the server listens on
        std::string endpoint;

        // the bearer token every request must carry
        std::string token;

        // the process that owns the record
        long long pid = 0;
    };

    // hand out the directory the running instances publish their records in
    [[nodiscard]] std::filesystem::path discovery_directory();

    // generate a bearer token for one process
    [[nodiscard]] std::string generate_token();

    // hand out the process identifier the record file is named by
    [[nodiscard]] long long current_process_id();

    // write the record into the directory, returning the file it wrote
    [[nodiscard]] std::optional<std::filesystem::path> write_discovery_record(const DiscoveryRecord& record, const std::filesystem::path& directory);

    // remove the record the process wrote
    void remove_discovery_record(const std::filesystem::path& path);

    // read every valid discovery record in the directory, ordered oldest to newest
    [[nodiscard]] std::vector<DiscoveryRecord> list_discovery_records(const std::filesystem::path& directory = {});
} // namespace studio
