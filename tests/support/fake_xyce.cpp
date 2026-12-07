#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <thread>

namespace
{
    // read an environment variable, reporting absence for an unset name
    std::optional<std::string> environment(const char* name) {
#if defined(_WIN32)
        // the secure api allocates the value, which the caller releases
        char* buffer = nullptr;
        std::size_t size = 0;
        if (_dupenv_s(&buffer, &size, name) != 0 || buffer == nullptr)
            return std::nullopt;
        // the value is copied before the allocation is released
        std::string value(buffer);
        std::free(buffer);
        return value;
#else
        // the process environment owns the value the lookup returns
        const char* value = std::getenv(name);
        if (value == nullptr)
            return std::nullopt;
        return std::string(value);
#endif
    }

    // read an integer variable, falling back when it is unset or malformed
    int environment_int(const char* name, int fallback) {
        // an unset or empty variable keeps the fallback
        const std::optional<std::string> value = environment(name);
        if (!value.has_value() || value->empty())
            return fallback;
        // a malformed value keeps the fallback rather than failing the run
        try {
            return std::stoi(*value);
        }
        catch (const std::exception&) {
            return fallback;
        }
    }

    // expand the pipe separated text a scenario passes into newline separated output
    std::string expand_lines(std::string text) {
        // the pipe keeps an environment value on one line on every platform
        for (char& character : text)
            if (character == '|')
                character = '\n';
        // the text block ends with a newline, which the shell scripts it replaces did
        if (!text.empty() && text.back() != '\n')
            text.push_back('\n');
        return text;
    }

    // read the netlist the application handed the simulator
    std::string read_netlist(const std::filesystem::path& path) {
        // a missing netlist reads as empty rather than failing the emulation
        std::ifstream stream(path);
        if (!stream.is_open())
            return {};
        // the whole file is the text the echo mode reports
        return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
    }

    // write the table the application reads beside the copied netlist
    void write_table(const std::filesystem::path& netlist, const std::string& text) {
        // the analysis output sits beside the netlist the runner copied into its private directory
        const std::filesystem::path output = netlist.parent_path() / "netlist.cir.csv";
        std::ofstream stream(output);
        stream << text;
    }

    // write the text a scenario places at a named path, which covers a touchstone output
    void write_output(const std::filesystem::path& path, const std::string& text) {
        // the named path is the file the application reads back after the run
        std::ofstream stream(path);
        stream << text;
    }
} // namespace

int main(int argc, char** argv) {
    // a launch without a netlist cannot emulate a run
    if (argc < 2)
        return 1;
    // the netlist path names the directory the table is written to
    const std::filesystem::path netlist(argv[1]);
    // the echo mode reports the netlist the application compressed into the run
    if (const std::optional<std::string> echo = environment("XYCE_FAKE_ECHO_NETLIST"); echo.has_value() && !echo->empty())
        std::cout << read_netlist(netlist) << std::flush;
    // the opening lines are reported before the table, as the shell scripts did
    if (const std::optional<std::string> text = environment("XYCE_FAKE_STDOUT"); text.has_value())
        std::cout << expand_lines(*text) << std::flush;
    // a conditional table covers a run whose print set changes between launches
    std::string table;
    if (const std::optional<std::string> when = environment("XYCE_FAKE_CSV_WHEN_CONTAINS"); when.has_value()) {
        const bool matched = read_netlist(netlist).find(*when) != std::string::npos;
        if (const std::optional<std::string> selected = environment(matched ? "XYCE_FAKE_CSV_WHEN_MATCH" : "XYCE_FAKE_CSV"); selected.has_value())
            table = expand_lines(*selected);
    }
    else if (const std::optional<std::string> selected = environment("XYCE_FAKE_CSV"); selected.has_value()) {
        table = expand_lines(*selected);
    }
    // a run that produces results writes the table beside the copied netlist
    if (!table.empty())
        write_table(netlist, table);
    // a scenario may name an output file of its own, such as a touchstone table
    if (const std::optional<std::string> output = environment("XYCE_FAKE_OUTPUT_PATH"); output.has_value()) {
        if (const std::optional<std::string> text = environment("XYCE_FAKE_OUTPUT_TEXT"); text.has_value())
            write_output(*output, expand_lines(*text));
    }
    // the delay keeps a run live long enough for a scenario to observe it
    const int delay = environment_int("XYCE_FAKE_SLEEP_MS", 0);
    if (delay > 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    // the closing lines follow the delay, as the shell scripts reported completion after it
    if (const std::optional<std::string> text = environment("XYCE_FAKE_STDOUT_AFTER"); text.has_value())
        std::cout << expand_lines(*text) << std::flush;
    // the exit code reports the outcome the scenario asked for
    return environment_int("XYCE_FAKE_EXIT_CODE", 0);
}
