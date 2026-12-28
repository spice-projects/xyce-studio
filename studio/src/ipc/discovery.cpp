#include "ipc/discovery.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <system_error>

#include <spdlog/spdlog.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "config/plugin_config.h"
#include "core/json_writer.h"

std::filesystem::path studio::discovery_directory() { return PluginConfig::config_directory() / "ipc"; }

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
