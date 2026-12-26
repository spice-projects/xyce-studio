#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <tuple>

#include "netlist/netlist_source.h"

class KiCadSession;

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
    // the live session that owns the API connection and context
    KiCadSession& m_session;

    // the KiCad 10 CLI source created after an unsupported API capability
    std::unique_ptr<NetlistSource> m_cli_fallback;
};
