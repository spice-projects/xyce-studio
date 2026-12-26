#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <spdlog/spdlog.h>

#include "kicad/kicad_api_netlist_source.h"
#include "kicad/kicad_cli_netlist_source.h"
#include "kicad/kicad_connection.h"
#include "kicad/kicad_session.h"
#include "netlist/netlist_source.h"

int main(const int argc, char** argv) {
    // the probe prints only the netlist, so API diagnostics stay off
    spdlog::set_level(spdlog::level::off);
    try {
        // export through the live serialization API source
        if (argc == 3 && std::string(argv[1]) == "api") {
            // connect without a token, which the headless server answers and then assigns
            auto connection = std::make_unique<KiCadConnection>(argv[2], "", "xyce-studio-api-probe");
            // select the source for the connected version
            std::optional<KiCadSession> session = KiCadSession::from_connection(std::move(connection));
            // fail when no session could be opened
            if (!session.has_value()) {
                std::cerr << "KiCad API session could not be opened\n";
                return 1;
            }
            // take the source the session selected
            const std::unique_ptr<NetlistSource> source = session->take_netlist_source();
            // fail when the session supplied no source
            if (source == nullptr)
                return 2;
            // require the production API source, not the CLI fallback
            const auto* api_source = dynamic_cast<const KiCadApiNetlistSource*>(source.get());
            // fail when the selected source is not the API source
            if (api_source == nullptr) {
                std::cerr << "KiCad API source was not selected\n";
                return 3;
            }
            // export the fixture netlist
            const auto [reloaded, content] = source->load_netlist();
            // fail when an unsupported capability silently fell back to kicad-cli
            if (api_source->using_cli_fallback()) {
                std::cerr << "KiCad API source fell back to kicad-cli\n";
                return 4;
            }
            // the probe emits every export, whether or not it reported a reload
            (void)reloaded;
            // write the normalized candidate to stdout
            std::cout << content;
            // success
            return 0;
        }
        // export through the KiCad 10 CLI source
        if (argc == 4 && std::string(argv[1]) == "cli") {
            // build the CLI source over the fixture project
            KicadCliNetlistSource source(std::filesystem::path(argv[2]), argv[3]);
            // export the fixture netlist
            const auto [reloaded, content] = source.load_netlist();
            // the probe emits every export, whether or not it reported a reload
            (void)reloaded;
            // write the candidate to stdout
            std::cout << content;
            // success
            return 0;
        }
        // report the accepted command shapes
        std::cerr << "usage: kicad-api-probe api <socket-url> | cli <project-dir> <kicad-cli>\n";
        // fail with a usage error
        return 64;
    }
    catch (const std::exception& error) {
        // report the export failure on stderr
        std::cerr << error.what() << "\n";
        // fail the probe
        return 1;
    }
}
