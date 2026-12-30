#pragma once

#include "json.h"

#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace arduino {

struct ToolRef {
    std::string packager;
    std::string name;
    std::string version;
};

struct SelectedToolset {
    std::string core_version;
    ToolRef compiler;
    std::vector<ToolRef> common_tools;
    std::vector<ToolRef> builtin_tools;
    // (property in the released platform.txt, tool name in the package index)
    std::vector<std::pair<std::string, std::string>> compiler_properties;
    unsigned long long download_bytes = 0;
    unsigned long long builtin_download_bytes = 0;
};

using BootstrapLog = std::function<void(const std::string&, bool)>;

// Builds the small, local indexes consumed by arduino-cli. The source metadata
// is shipped with the application; this class never downloads an index itself.
class Bootstrap {
public:
    Bootstrap(std::filesystem::path application_directory,
              std::filesystem::path data_directory, BootstrapLog log);

    // include_builtin is used only by the explicit builtin-tool installation
    // operation. Ordinary CLI commands never put downloadable builtin tools in
    // the index, because arduino-cli would install them during initialization.
    bool prepare(const std::string& fqbn, std::string* error = nullptr,
                 bool include_builtin = false);
    bool ensure_library_index(std::string* error = nullptr);
    bool prepared() const { return prepared_; }
    bool builtin_index_active() const { return include_builtin_; }

    bool core_installed(std::string* version = nullptr) const;
    std::filesystem::path core_directory(const std::string& version) const;
    bool required_tools_installed(std::vector<std::string>& missing) const;
    bool builtin_tools_installed(std::vector<std::string>& missing) const;
    bool write_platform_overrides(std::string* error = nullptr) const;

    unsigned long long estimated_download_bytes() const {
        return selected_.download_bytes + selected_.builtin_download_bytes;
    }
    const SelectedToolset& selected() const { return selected_; }

private:
    std::filesystem::path application_directory_;
    std::filesystem::path data_directory_;
    BootstrapLog log_;
    SelectedToolset selected_;
    bool prepared_ = false;
    bool include_builtin_ = false;

    void log(const std::string& text, bool error = false) const;
    bool tool_installed(const ToolRef& tool) const;
    bool builtin_tool_installed(const ToolRef& tool) const;
};

} // namespace arduino
