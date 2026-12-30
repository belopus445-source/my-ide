#include "process.h"

#include <algorithm>
#include <chrono>
#include <sstream>

namespace process {
namespace {

std::string narrow(const std::wstring& value) {
    if (value.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    if (size) WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}

struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    explicit Handle(HANDLE h) : value(h) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    void reset() {
        if (value) {
            CloseHandle(value);
            value = nullptr;
        }
    }
};

bool make_pipe(Handle& read_handle, Handle& write_handle, std::string& error) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&read_handle.value, &write_handle.value, &sa, 0)) {
        error = windows_error(GetLastError());
        return false;
    }
    // Only the write ends may be inherited by the child.
    if (!SetHandleInformation(read_handle.value, HANDLE_FLAG_INHERIT, 0)) {
        error = windows_error(GetLastError());
        return false;
    }
    return true;
}

void drain_available(HANDLE pipe, bool& closed, std::string& destination,
                     const OutputCallback& output, bool is_stderr) {
    if (closed || !pipe) {
        closed = true;
        return;
    }
    for (;;) {
        DWORD available = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
            closed = true;
            return;
        }
        if (!available) return;
        char buffer[8192];
        DWORD to_read = static_cast<DWORD>(std::min<DWORD>(available, sizeof(buffer)));
        DWORD read = 0;
        if (!ReadFile(pipe, buffer, to_read, &read, nullptr)) {
            closed = true;
            return;
        }
        if (!read) return;
        destination.append(buffer, read);
        if (output) output(std::string(buffer, read), is_stderr);
        if (read < to_read) return;
    }
}

} // namespace

std::wstring quote_argument(std::wstring_view argument) {
    // Standard MSVC/CommandLineToArgvW quoting. Backslashes before a quote or
    // the closing quote are doubled; no shell is involved.
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
        return std::wstring(argument);
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'\"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'\"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'\"');
    return out;
}

std::string windows_error(DWORD error) {
    switch (error) {
        case ERROR_ACCESS_DENIED: return "Недостаточно прав для доступа к ресурсу";
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION: return "Ресурс занят другой программой (возможно, COM-порт занят)";
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND: return "Файл, порт или путь не найден";
        case ERROR_NETNAME_DELETED: return "Сетевой ресурс недоступен";
        default: break;
    }
    wchar_t* message = nullptr;
    DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<wchar_t*>(&message), 0, nullptr);
    std::string result;
    if (length && message) {
        result = narrow(std::wstring(message, length));
        while (!result.empty() && (result.back() == '\r' || result.back() == '\n' || result.back() == ' '))
            result.pop_back();
    } else {
        std::ostringstream ss;
        ss << "Ошибка Windows " << error;
        result = ss.str();
    }
    if (message) LocalFree(message);
    return result;
}

Result run(
    const std::wstring& executable,
    const std::vector<std::wstring>& arguments,
    const std::wstring& working_directory,
    DWORD timeout_ms,
    const CancelCallback& should_cancel,
    const OutputCallback& output) {
    Result result;
    Handle stdout_read, stdout_write, stderr_read, stderr_write;
    if (!make_pipe(stdout_read, stdout_write, result.error) ||
        !make_pipe(stderr_read, stderr_write, result.error)) return result;

    std::wstring command_line = quote_argument(executable);
    for (const auto& argument : arguments) {
        command_line.push_back(L' ');
        command_line += quote_argument(argument);
    }
    std::vector<wchar_t> mutable_command(command_line.begin(), command_line.end());
    mutable_command.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdInput = nullptr;
    startup.hStdOutput = stdout_write.value;
    startup.hStdError = stderr_write.value;

    PROCESS_INFORMATION information{};
    BOOL created = CreateProcessW(
        executable.c_str(), mutable_command.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, nullptr,
        working_directory.empty() ? nullptr : working_directory.c_str(),
        &startup, &information);
    if (!created) {
        result.error = windows_error(GetLastError());
        return result;
    }
    result.started = true;
    Handle process_handle(information.hProcess);
    Handle thread_handle(information.hThread);

    // The parent closes its copies immediately. Otherwise the child never
    // sees EOF on stdout/stderr after it exits.
    stdout_write.reset();
    stderr_write.reset();

    // A job makes cancellation reliable even when arduino-cli starts a
    // downloader or a toolchain subprocess.
    Handle job(CreateJobObjectW(nullptr, nullptr));
    bool job_assigned = false;
    if (job.value) {
        JOBOBJECT_BASIC_LIMIT_INFORMATION limits{};
        limits.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        job_assigned = SetInformationJobObject(job.value, JobObjectBasicLimitInformation, &limits, sizeof(limits)) &&
                       AssignProcessToJobObject(job.value, process_handle.value);
    }

    bool stdout_closed = false, stderr_closed = false;
    bool cancelled = false, timed_out = false;
    auto start = std::chrono::steady_clock::now();
    auto exited_at = start;
    DWORD exit_code = 0;
    bool exited = false;
    while (true) {
        if (should_cancel && should_cancel() && !cancelled) {
            cancelled = true;
            if (job_assigned) TerminateJobObject(job.value, 1);
            else TerminateProcess(process_handle.value, 1);
        }
        if (timeout_ms && !timed_out &&
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count() >= timeout_ms) {
            timed_out = true;
            if (job_assigned) TerminateJobObject(job.value, 1);
            else TerminateProcess(process_handle.value, 1);
        }
        if (!exited && WaitForSingleObject(process_handle.value, 0) == WAIT_OBJECT_0) {
            exited = true;
            exited_at = std::chrono::steady_clock::now();
            GetExitCodeProcess(process_handle.value, &exit_code);
        }
        drain_available(stdout_read.value, stdout_closed, result.stdout_text, output, false);
        drain_available(stderr_read.value, stderr_closed, result.stderr_text, output, true);
        if (exited && stdout_closed && stderr_closed) break;
        // Do not hang forever if a descendant inherited a pipe handle.
        if (exited && std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - exited_at).count() >= 3) break;
        Sleep(15);
    }

    result.exit_code = static_cast<int>(exit_code);
    result.cancelled = cancelled;
    result.timed_out = timed_out;
    if (cancelled) result.error = "Операция отменена пользователем";
    if (timed_out) result.error = "Превышено время ожидания arduino-cli";
    return result;
}

} // namespace process
