#pragma once

#include "process.h"
#include "sketch.h"
#include "bootstrap.h"

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace arduino {

inline constexpr const char* kEsp32Index =
    "https://espressif.github.io/arduino-esp32/package_esp32_index.json";
inline constexpr const char* kEsp32Core = "esp32:esp32";

struct Settings {
    std::wstring data_dir;
    std::wstring sketchbook_dir;
    std::wstring additional_urls;
    std::wstring proxy;
    bool auto_install_libraries = true;
    bool verbose = false;
    int update_check_hours = 24;
};

struct Library {
    std::string name;
    std::string version;
    std::filesystem::path install_dir;
    std::vector<std::string> includes;
};

struct Candidate {
    std::string name;
    std::string version;
    std::vector<std::string> architectures;
    std::vector<std::string> provides;
    std::string specification() const {
        return version.empty() ? name : name + "@" + version;
    }
};

using LogCallback = std::function<void(const std::string&, bool)>;
using CancelCallback = std::function<bool()>;
using ChoiceCallback = std::function<bool(const std::vector<Candidate>&, Candidate&)>;

class Arduino {
public:
    Arduino(std::filesystem::path application_directory, Settings settings,
            LogCallback log, CancelCallback cancelled, ChoiceCallback choose);

    // Writes the per-user arduino-cli.yaml. All paths are absolute and YAML
    // quoted; no shell command is constructed from a path.
    bool write_config(std::string* error = nullptr);
    const std::filesystem::path& config_file() const { return config_file_; }
    const std::filesystem::path& executable() const { return executable_; }

    process::Result cli(const std::vector<std::wstring>& arguments,
                        DWORD timeout_ms = 30 * 60 * 1000,
                        bool show_output = true);

    bool core_installed(std::string* error = nullptr);
    bool ensure_core(const std::wstring& fqbn = L"esp32:esp32:esp32");
    bool ensure_builtin_tools();
    bool install_plan(const std::wstring& fqbn, bool& core_needed, bool& builtin_needed,
                      unsigned long long& download_bytes, std::string* error = nullptr);
    std::vector<Library> installed_libraries(const std::wstring& fqbn = L"");
    std::vector<Candidate> search_header(const std::string& header, std::string* error = nullptr);
    std::vector<Candidate> search_libraries(const std::string& query, std::string* error = nullptr);
    bool install_library(const std::string& specification, const std::wstring& fqbn = L"");
    bool uninstall_library(const std::string& name);
    bool update_library_index();

    // Resolves missing includes and installs them only when auto_install is
    // enabled. Returns false on a resolution/install/cancellation error.
    bool prepare_libraries(const std::filesystem::path& sketch_directory,
                           const std::wstring& fqbn, bool auto_install);
    process::Result compile(const std::filesystem::path& sketch_directory,
                            const std::wstring& fqbn);
    process::Result upload(const std::filesystem::path& sketch_directory,
                           const std::wstring& fqbn, const std::wstring& port);
    std::filesystem::path build_directory(const std::filesystem::path& sketch_directory) const;

    static bool is_core_header(const std::string& header);
    static std::wstring widen(const std::string& value);
    static std::string narrow(const std::wstring& value);

private:
    std::filesystem::path application_directory_;
    Settings settings_;
    LogCallback log_;
    CancelCallback cancelled_;
    ChoiceCallback choose_;
    std::filesystem::path executable_;
    std::filesystem::path config_file_;
    Bootstrap bootstrap_;
    std::string active_fqbn_ = "esp32:esp32:esp32";
    bool libraries_changed_ = false;

    void log(const std::string& text, bool error = false) const;
    std::vector<std::wstring> base_arguments() const;
    process::Result cli_impl(const std::vector<std::wstring>& arguments, DWORD timeout_ms,
                             bool show_output, bool include_builtin);
    bool header_installed(const std::string& header, const std::vector<Library>& libraries) const;
    bool compatible(const Candidate& candidate) const;
    void log_core_size_estimate(const std::string& latest_version);
};

} // namespace arduino
