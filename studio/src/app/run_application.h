#pragma once

#include <string_view>
#include <vector>

namespace studio
{
    // run the shell with the overrides the launch named, which exclude the program name
    int run_application(const std::vector<std::string_view>& arguments);
} // namespace studio
