#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// clang-format off
#include <windows.h>
#include <shellapi.h>
// clang-format on

#include "app/run_application.h"

namespace
{
    // decode one wide command line argument into the utf-8 the process uses
    std::string to_utf8(const wchar_t* text) {
        // a missing entry decodes to an empty argument
        if (text == nullptr)
            return {};
        // the size includes the terminator the api appends
        const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        // an unreadable entry decodes to nothing rather than failing the launch
        if (size <= 1)
            return {};
        // decode into a buffer sized for the terminator
        std::string result(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
        // drop the terminator, which is not part of the argument
        result.resize(static_cast<std::size_t>(size - 1));
        return result;
    }
} // namespace

// the windows entry point keeps the application out of the console subsystem
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    // the wide command line is the only source that keeps non-ascii paths intact
    int argument_count = 0;
    wchar_t** wide_arguments = CommandLineToArgvW(GetCommandLineW(), &argument_count);
    // an unreadable command line runs the application with its defaults
    if (wide_arguments == nullptr)
        return studio::run_application({});
    // decode the overrides, which follow the program name the parser does not read
    std::vector<std::string> owned_arguments;
    owned_arguments.reserve(argument_count > 1 ? static_cast<std::size_t>(argument_count - 1) : 0);
    for (int index = 1; index < argument_count; ++index)
        owned_arguments.push_back(to_utf8(wide_arguments[index]));
    // the shell api owns the returned array
    LocalFree(wide_arguments);
    // view the owned strings, which stay valid for the whole call
    std::vector<std::string_view> arguments;
    arguments.reserve(owned_arguments.size());
    for (const std::string& argument : owned_arguments)
        arguments.push_back(argument);
    return studio::run_application(arguments);
}
