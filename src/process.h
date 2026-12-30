#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace process {

struct Result {
    int exit_code = -1;
    bool started = false;
    bool cancelled = false;
    bool timed_out = false;
    std::string error;
    std::string stdout_text;
    std::string stderr_text;
};

using OutputCallback = std::function<void(const std::string& data, bool is_stderr)>;
using CancelCallback = std::function<bool()>;

// Runs a program without a shell. Each argument is quoted according to the
// Windows CommandLineToArgvW rules, so spaces and Cyrillic paths are safe.
Result run(
    const std::wstring& executable,
    const std::vector<std::wstring>& arguments,
    const std::wstring& working_directory,
    DWORD timeout_ms,
    const CancelCallback& should_cancel,
    const OutputCallback& output = {});

std::wstring quote_argument(std::wstring_view argument);
std::string windows_error(DWORD error);

} // namespace process
