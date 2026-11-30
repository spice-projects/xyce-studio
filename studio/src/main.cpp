#include <cstddef>
#include <string_view>
#include <vector>

#include "app/run_application.h"

int main(int argc, char** argv) {
    // the parser reads the overrides without the program name
    const std::vector<std::string_view> arguments(argv + 1, argv + static_cast<std::ptrdiff_t>(argc));
    return studio::run_application(arguments);
}
