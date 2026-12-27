#include <cstdio>
#include <string>

#include "probe_command.h"

int main(const int argc, char** argv) {
    // require one action argument
    if (argc != 2) {
        // report the accepted invocations
        std::fprintf(stderr, "usage: xyce-studio-probe <measure-rms|plot>\n");
        // return the usage status
        return 2;
    }
    // read the requested action
    const std::string action(argv[1]);
    // reject an unknown action
    if (action != "measure-rms" && action != "plot") {
        // report the accepted invocations
        std::fprintf(stderr, "usage: xyce-studio-probe <measure-rms|plot>\n");
        // return the usage status
        return 2;
    }
    // run the action from the KiCad plugin environment
    const probe::ProbeOutcome outcome = probe::execute_probe_action(action);
    // report a failed action
    if (!outcome.ok) {
        // print the diagnostic for logs
        std::fprintf(stderr, "xyce-studio-probe: %s\n", outcome.message.c_str());
        // return the failure status
        return 1;
    }
    // return the success status
    return 0;
}
