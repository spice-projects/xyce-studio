#include "ipc/discovery.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "config/plugin_config.h"
#include "core/json_reader.h"
#include "core/json_writer.h"
#include "core/util.h"

namespace
{
    // the protocol version this tree speaks
    constexpr int PROTOCOL_VERSION = 1;

    // read one complete file into memory
    std::optional<std::string> read_file(const std::filesystem::path& path) {
        // open the file in binary mode
        std::ifstream file(path, std::ios::in | std::ios::binary);
        // a missing file has no content
        if (!file.is_open())
            return std::nullopt;
        // read the complete content
        std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        // hand out the content
        return content;
    }

    // one scanned record with its ordering timestamp
    struct ScannedRecord
    {
        // the record the file named
        studio::DiscoveryRecord record;

        // the file modification time in clock ticks
        std::filesystem::file_time_type modified{};
    };
} // namespace

std::filesystem::path studio::discovery_directory() {
    // an explicit override wins, which clients and scenarios isolate
    const std::optional<std::string> override = get_environment_variable("XYCE_STUDIO_IPC_DIR");
    // keep a non-empty override
    if (override.has_value() && !override->empty())
        return std::filesystem::path(*override);
    // otherwise follow the application configuration directory
    return PluginConfig::config_directory() / "ipc";
}

std::string studio::generate_token() {
    // the source of the token bytes
    std::random_device device;
    // the hexadecimal digits a byte expands to
    constexpr char HEX[] = "0123456789abcdef";
    // the token under construction
    std::string token;
    token.reserve(64);
    // every token carries thirty two random bytes
    for (int index = 0; index < 32; ++index) {
        // one random byte from the operating system source
        const auto byte = static_cast<unsigned char>(device() & 0xff);
        // append the two hexadecimal digits
        token += HEX[(byte >> 4) & 0x0f];
        token += HEX[byte & 0x0f];
    }
    // hand out the token
    return token;
}

long long studio::current_process_id() {
#if defined(_WIN32)
    // the Windows process identifier
    return static_cast<long long>(GetCurrentProcessId());
#else
    // the POSIX process identifier
    return static_cast<long long>(getpid());
#endif
}

std::optional<std::filesystem::path> studio::write_discovery_record(const DiscoveryRecord& record, const std::filesystem::path& directory) {
    // make the discovery directory before writing into it
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    // a missing directory has no record to write
    if (error) {
        spdlog::warn("Live bridge discovery directory could not be created: {} ({})", directory.string(), error.message());
        return std::nullopt;
    }
    // keep the directory private to its owner where the filesystem supports it
    std::filesystem::permissions(directory, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, error);
    // a filesystem without permission support keeps the default mode
    if (error)
        error.clear();
    // the record belongs to the process that publishes it
    const std::filesystem::path path = directory / (std::to_string(record.pid) + ".json");
    // build the record document
    JsonWriter writer;
    writer.begin_object();
    writer.key("protocol").integer(record.protocol);
    writer.key("endpoint").string(record.endpoint);
    writer.key("token").string(record.token);
    writer.key("pid").integer(record.pid);
    writer.end_object();
    // write the record as utf-8 bytes
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    // an unopenable file leaves no record
    if (!file.is_open()) {
        spdlog::warn("Live bridge discovery record could not be opened: {}", path.string());
        return std::nullopt;
    }
    // write the complete document
    const std::string text = writer.take();
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    // a failed write leaves no record
    if (!file.good()) {
        file.close();
        std::filesystem::remove(path, error);
        spdlog::warn("Live bridge discovery record could not be written: {}", path.string());
        return std::nullopt;
    }
    // close the record before the permissions apply
    file.close();
    // keep the token readable by its owner only
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, std::filesystem::perm_options::replace, error);
    // a filesystem without permission support keeps the default mode
    if (error)
        error.clear();
    // log where the client discovers the app, never the token
    spdlog::info("Live bridge discovery record: {}", path.string());
    // hand out the file the client reads
    return path;
}

void studio::remove_discovery_record(const std::filesystem::path& path) {
    // an empty path names no record
    if (path.empty())
        return;
    // remove the record, tolerating one another process already removed
    std::error_code error;
    std::filesystem::remove(path, error);
    // a failed removal leaves a stale record the client ignores
    if (error)
        spdlog::debug("Live bridge discovery record left behind: {} ({})", path.string(), error.message());
}

std::vector<studio::DiscoveryRecord> studio::list_discovery_records(const std::filesystem::path& directory) {
    // the records the scan accepted
    std::vector<ScannedRecord> scanned;
    // resolve the directory to scan
    const std::filesystem::path root = directory.empty() ? discovery_directory() : directory;
    // a missing directory holds no app
    std::error_code error;
    // reject a missing directory
    if (!std::filesystem::is_directory(root, error))
        return {};
    // walk every json record in the directory
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(root, error)) {
        // a failed directory iteration ends the scan
        if (error)
            break;
        // only json files name records
        if (entry.path().extension() != ".json")
            continue;
        // read the record file
        const std::optional<std::string> content = read_file(entry.path());
        // a missing or unreadable record is stale
        if (!content.has_value())
            continue;
        // parse the record document
        std::string parse_error;
        const std::optional<JsonValue> document = parse_json(*content, &parse_error);
        // a malformed record is ignored
        if (!document.has_value() || !document->is_object())
            continue;
        // read the required fields
        const JsonValue* protocol = document->find("protocol");
        const JsonValue* endpoint = document->find("endpoint");
        const JsonValue* token = document->find("token");
        const JsonValue* pid = document->find("pid");
        // reject a record missing a field or naming another protocol
        if (protocol == nullptr || endpoint == nullptr || token == nullptr || pid == nullptr)
            continue;
        // validate the field types
        if (!protocol->is_number() || !endpoint->is_string() || !token->is_string() || !pid->is_number())
            continue;
        // reject another protocol or an incomplete record
        if (static_cast<int>(protocol->number()) != PROTOCOL_VERSION || endpoint->string().empty() || token->string().empty())
            continue;
        // record the modification time for ordering
        std::error_code time_error;
        const std::filesystem::file_time_type modified = std::filesystem::last_write_time(entry.path(), time_error);
        // keep the record even when its timestamp cannot be read
        if (time_error)
            continue;
        // add the record to the scan
        scanned.push_back(ScannedRecord{.record = DiscoveryRecord{.protocol = PROTOCOL_VERSION, .endpoint = endpoint->string(), .token = token->string(), .pid = static_cast<long long>(pid->number())}, .modified = modified});
    }
    // sort the records oldest to newest, then by pid
    std::sort(scanned.begin(), scanned.end(), [](const ScannedRecord& lhs, const ScannedRecord& rhs) {
        // compare modification times first
        if (lhs.modified != rhs.modified)
            return lhs.modified < rhs.modified;
        // keep the order stable when timestamps tie
        return lhs.record.pid < rhs.record.pid;
    });
    // collect the records without scan state
    std::vector<DiscoveryRecord> records;
    records.reserve(scanned.size());
    // keep every scanned record
    for (ScannedRecord& entry : scanned)
        records.push_back(std::move(entry.record));
    // hand out the sorted records
    return records;
}
