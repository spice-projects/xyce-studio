#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "netlist/netlist_source.h"

class KiCadSession;
struct SchematicContext;

// schematic netlist source that exports the live schematic through the KiCad IPC API
class KiCadApiNetlistSource final : public NetlistSource
{
public:
    explicit KiCadApiNetlistSource(KiCadSession& session);

    [[nodiscard]] std::string title() const override;

    [[nodiscard]] bool is_read_only() const override;

    [[nodiscard]] bool has_backing_file() const override;

    [[nodiscard]] std::filesystem::path working_directory() const override;

    [[nodiscard]] std::tuple<bool, std::string> load_netlist() override;

    void save_netlist(const std::string& content = "") override;

    // whether an unsupported API capability switched this source to the CLI exporter
    [[nodiscard]] bool using_cli_fallback() const;

private:
    // watched state of one schematic file for saved edits
    struct CachedFileState
    {
        std::filesystem::path path;
        std::filesystem::file_time_type modified_time{};
    };

    // cache of the last exported netlist keyed by the live schematic state
    struct CachedExport
    {
        std::string project_name;
        std::string project_path;
        std::string variant;
        bool modified = false;
        std::optional<CachedFileState> project_file;
        std::vector<CachedFileState> files;
        std::vector<std::pair<std::string, std::uint64_t>> dirty_fingerprints;
    };

    // whether the cached netlist still matches the refreshed context
    [[nodiscard]] bool can_reuse_cached_netlist(const SchematicContext& context);

    // record the exported netlist and the state it was captured from
    void store_cache(const SchematicContext& context);

    // the live session that owns the API connection and context
    KiCadSession& m_session;

    // the KiCad 10 CLI source created after an unsupported API capability
    std::unique_ptr<NetlistSource> m_cli_fallback;

    // the last exported netlist and the live state that produced it
    std::string m_cached_netlist;
    std::optional<CachedExport> m_cache;
};
