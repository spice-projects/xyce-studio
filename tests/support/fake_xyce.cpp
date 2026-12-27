#include <cctype>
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
    // the first argument may select a probe mode before a simulation run
    const std::string first(argv[1]);
    // answer the Xyce capability query with the configured build classification
    if (first == "-capabilities") {
        // the classified build kind the scenario asked for
        std::optional<std::string> mode = environment("XYCE_FAKE_CAPABILITIES");
        // an executable name carrying a build kind selects it when the environment names none
        if (!mode.has_value() || mode->empty()) {
            // the filename the process was launched under
            const std::string executable_name = std::filesystem::path(argv[0]).filename().string();
            // a parallel copy reports MPI support
            if (executable_name.find("parallel") != std::string::npos)
                mode = "parallel";
            // every other unnamed copy reports a serial build
            else
                mode = "serial";
        }
        // the delay the scenario can add to prove the probe runs off the ui thread
        const int probe_delay = environment_int("XYCE_FAKE_PROBE_SLEEP_MS", 0);
        // sleep before answering when the scenario asked for a slow probe
        if (probe_delay > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(probe_delay));
        // a failing probe reports a non-zero exit without a banner
        if (*mode == "fail")
            return 1;
        // a parallel build reports the first-line marker the studio classifies
        if (*mode == "parallel")
            std::cout << "Parallel with MPI\nVerilog-A derived (ADMS) models\n";
        // every other configuration reports a serial build
        else
            std::cout << "Serial\nVerilog-A derived (ADMS) models\n";
        return 0;
    }
    // answer the launcher version probe with the configured banner
    if (first == "--version") {
        // the banner the scenario configured, or the Open MPI default
        const std::string version = environment("XYCE_FAKE_LAUNCHER_VERSION").value_or("mpirun (Open MPI) 5.0.11");
        std::cout << version << "\n";
        return 0;
    }
    // answer the launcher job-map probe with the configured slot count on stderr
    if (first == "--display") {
        // the delay the scenario can add to observe the pending launcher probe
        const int probe_delay = environment_int("XYCE_FAKE_SLOT_PROBE_SLEEP_MS", environment_int("XYCE_FAKE_PROBE_SLEEP_MS", 0));
        // sleep before answering when the scenario asked for a slow probe
        if (probe_delay > 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(probe_delay));
        // the slot count the scenario configured or the executable name selected
        int slots = environment_int("XYCE_FAKE_SLOTS", -1);
        // a name carrying slots<N> selects the slot count when the environment names none
        if (slots < 0) {
            // the Xyce binary the launcher was asked to run
            const std::string target = argc >= 2 ? std::filesystem::path(argv[argc - 2]).filename().string() : std::string();
            // locate the slots marker in the binary name
            const auto marker = target.find("slots");
            // parse the digits after the marker
            if (marker != std::string::npos) {
                // the offset of the first digit after the marker
                size_t position = marker + 5;
                // parse the slot number when one is present
                if (position < target.size() && std::isdigit(static_cast<unsigned char>(target[position]))) {
                    // the parsed slot count
                    slots = 0;
                    // consume every digit of the count
                    while (position < target.size() && std::isdigit(static_cast<unsigned char>(target[position]))) {
                        // append the next digit
                        slots = slots * 10 + (target[position] - '0');
                        // advance to the next character
                        position++;
                    }
                }
            }
        }
        // an unnamed copy defaults to six slots like the verified machine
        if (slots < 0)
            slots = 6;
        std::cerr << "Data for JOB fake@1 offset 0 Total slots allocated " << slots << "\n";
        return 0;
    }
    // a launcher invocation ends with the netlist, so the last argument names the run directory
    const std::filesystem::path netlist(argv[argc - 1]);
    // echo the received arguments when a test wants to inspect the command line
    if (const std::optional<std::string> echo_args = environment("XYCE_FAKE_ECHO_ARGS"); echo_args.has_value() && !echo_args->empty()) {
        for (int index = 1; index < argc; ++index)
            std::cout << "arg:" << argv[index] << "\n";
    }
    // echo the working directory when a test wants to inspect the child cwd
    if (const std::optional<std::string> echo_cwd = environment("XYCE_FAKE_CWD"); echo_cwd.has_value() && !echo_cwd->empty())
        std::cout << std::filesystem::current_path().string() << "\n";
    // report the diagnostic stream text before the normal output when configured
    if (const std::optional<std::string> stderr_text = environment("XYCE_FAKE_STDERR"); stderr_text.has_value())
        std::cerr << expand_lines(*stderr_text) << std::flush;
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
