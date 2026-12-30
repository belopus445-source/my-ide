#include "bootstrap.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace arduino {
namespace {

namespace fs = std::filesystem;

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool read_text(const fs::path& path, std::string& text) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xef &&
        static_cast<unsigned char>(text[1]) == 0xbb && static_cast<unsigned char>(text[2]) == 0xbf)
        text.erase(0, 3);
    return true;
}

bool write_text(const fs::path& path, const std::string& text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) return false;
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    output.close();
    return static_cast<bool>(output);
}

bool read_json(const fs::path& path, json::Value& value, std::string& error) {
    std::string text;
    if (!read_text(path, text)) {
        error = "Не удалось прочитать " + path.string();
        return false;
    }
    if (!json::parse(text, value, &error)) {
        error = "Некорректный JSON " + path.string() + ": " + error;
        return false;
    }
    return true;
}

json::Value string_value(const std::string& value) {
    json::Value result;
    result.type = json::Type::String;
    result.string = value;
    return result;
}

json::Value object_value() {
    json::Value result;
    result.type = json::Type::Object;
    return result;
}

json::Value array_value() {
    json::Value result;
    result.type = json::Type::Array;
    return result;
}

std::string string_at(const json::Value* value, const char* key) {
    if (!value) return {};
    const json::Value* child = value->get(key);
    return child ? child->as_string() : std::string();
}

unsigned long long size_at(const json::Value* value) {
    if (!value) return 0;
    if (value->type == json::Type::Number && value->number > 0)
        return static_cast<unsigned long long>(value->number);
    const std::string text = value->as_string();
    if (text.empty()) return 0;
    try {
        return std::stoull(text);
    } catch (...) {
        return 0;
    }
}

std::vector<std::string> split(const std::string& text, char delimiter) {
    std::vector<std::string> result;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(delimiter, start);
        if (end == std::string::npos) end = text.size();
        result.push_back(text.substr(start, end - start));
        if (end == text.size()) break;
        start = end + 1;
    }
    return result;
}

ToolRef tool_ref(const json::Value& value, const std::string& packager = "esp32") {
    ToolRef result;
    result.packager = packager;
    result.name = string_at(&value, "name");
    result.version = string_at(&value, "version");
    return result;
}

json::Value dependency_json(const ToolRef& tool) {
    json::Value result = object_value();
    result.object["packager"] = string_value(tool.packager);
    result.object["name"] = string_value(tool.name);
    result.object["version"] = string_value(tool.version);
    return result;
}

const json::Value* find_tool(const json::Value& package, const ToolRef& wanted) {
    const json::Value* tools = package.get("tools");
    if (!tools || tools->type != json::Type::Array) return nullptr;
    for (const auto& tool : tools->array) {
        if (string_at(&tool, "name") == wanted.name && string_at(&tool, "version") == wanted.version)
            return &tool;
    }
    return nullptr;
}

const json::Value* windows_system(const json::Value& tool) {
    const json::Value* systems = tool.get("systems");
    if (!systems || systems->type != json::Type::Array) return nullptr;
    const json::Value* fallback = nullptr;
    for (const auto& system : systems->array) {
        const std::string host = lower(string_at(&system, "host"));
        if (host.find("mingw") == std::string::npos) continue;
        if (!fallback) fallback = &system;
        if (host.find("x86_64") != std::string::npos || host.find("amd64") != std::string::npos)
            return &system;
    }
    return fallback;
}

bool valid_checksum(const std::string& checksum) {
    const std::string prefix = "SHA-256:";
    if (checksum.size() != prefix.size() + 64 || checksum.rfind(prefix, 0) != 0) return false;
    return std::all_of(checksum.begin() + prefix.size(), checksum.end(), [](unsigned char c) {
        return std::isxdigit(c) != 0;
    });
}

bool valid_resource(const json::Value& resource) {
    return !string_at(&resource, "url").empty() &&
           !string_at(&resource, "archiveFileName").empty() &&
           size_at(resource.get("size")) > 0 && valid_checksum(string_at(&resource, "checksum"));
}

bool valid_tool_metadata(const json::Value& tool, std::string& error) {
    if (string_at(&tool, "name").empty() || string_at(&tool, "version").empty()) {
        error = "В metadata tool отсутствует name или version";
        return false;
    }
    const json::Value* systems = tool.get("systems");
    if (!systems || systems->type != json::Type::Array || systems->array.empty()) {
        error = "В tool " + string_at(&tool, "name") + " отсутствуют systems";
        return false;
    }
    for (const auto& system : systems->array) {
        if (!valid_resource(system)) {
            error = "Неполные URL, размер или SHA-256 для tool " + string_at(&tool, "name") +
                    " (" + string_at(&system, "host") + ")";
            return false;
        }
    }
    return true;
}

bool directory_has_files(const fs::path& directory) {
    std::error_code ec;
    if (!fs::is_directory(directory, ec) || ec) return false;
    fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_regular_file(ec) && !ec) return true;
        ec.clear();
    }
    return false;
}

bool valid_library_index(const json::Value& root) {
    const json::Value* libraries = root.get("libraries");
    if (!libraries || libraries->type != json::Type::Array || libraries->array.empty()) return false;
    for (const auto& library : libraries->array) {
        if (string_at(&library, "name").empty() || string_at(&library, "version").empty() ||
            string_at(&library, "url").empty() || !valid_checksum(string_at(&library, "checksum")) ||
            size_at(library.get("size")) == 0) return false;
    }
    return true;
}

// Versions in Arduino package indexes are relaxed semver versions. This
// comparison is sufficient for choosing the newest installed core without
// relying on lexicographic ordering (3.0.10 must be newer than 3.0.9).
int compare_versions(const std::string& left, const std::string& right) {
    const auto a = split(left, '.'), b = split(right, '.');
    const size_t count = std::max(a.size(), b.size());
    for (size_t i = 0; i < count; ++i) {
        const std::string as = i < a.size() ? a[i] : "0";
        const std::string bs = i < b.size() ? b[i] : "0";
        char* a_end = nullptr;
        char* b_end = nullptr;
        const unsigned long long an = std::strtoull(as.c_str(), &a_end, 10);
        const unsigned long long bn = std::strtoull(bs.c_str(), &b_end, 10);
        if (a_end && *a_end == '\0' && b_end && *b_end == '\0') {
            if (an != bn) return an < bn ? -1 : 1;
        } else if (as != bs) {
            return as < bs ? -1 : 1;
        }
    }
    return 0;
}

} // namespace

Bootstrap::Bootstrap(fs::path application_directory, fs::path data_directory, BootstrapLog log)
    : application_directory_(std::move(application_directory)), data_directory_(std::move(data_directory)),
      log_(std::move(log)) {}

void Bootstrap::log(const std::string& text, bool error) const {
    if (log_) log_(text, error);
}

bool Bootstrap::ensure_library_index(std::string* error) {
    if (error) error->clear();
    const fs::path source = application_directory_ / "data" / "library_index.json";
    const fs::path destination = data_directory_ / "library_index.json";
    json::Value source_json;
    std::string parse_error;
    if (!read_json(source, source_json, parse_error) || !valid_library_index(source_json)) {
        if (error) *error = "В комплекте отсутствует корректный curated library index: " + parse_error;
        return false;
    }
    std::string source_text;
    if (!read_text(source, source_text)) {
        if (error) *error = "Не удалось прочитать встроенный library index";
        return false;
    }
    std::string destination_text;
    bool valid_destination = false;
    if (read_text(destination, destination_text)) {
        json::Value destination_json;
        std::string destination_error;
        valid_destination = json::parse(destination_text, destination_json, &destination_error) &&
                            valid_library_index(destination_json);
    }
    if (!valid_destination || destination_text != source_text) {
        if (!write_text(destination, source_text)) {
            if (error) *error = "Не удалось записать локальный library index";
            return false;
        }
        log("Локальный каталог библиотек восстановлен из встроенного curated index.");
    }
    return true;
}

bool Bootstrap::prepare(const std::string& fqbn, std::string* error, bool include_builtin) {
    if (error) error->clear();
    prepared_ = false;
    include_builtin_ = false;
    if (!ensure_library_index(error)) return false;

    const std::vector<std::string> parts = split(fqbn, ':');
    if (parts.size() != 3 || parts[0] != "esp32" || parts[1] != "esp32") {
        if (error) *error = "ESP32 Studio поддерживает только FQBN esp32:esp32:*";
        return false;
    }
    const std::string board = parts[2];
    json::Value catalog;
    std::string parse_error;
    if (!read_json(application_directory_ / "data" / "bootstrap.json", catalog, parse_error)) {
        if (error) *error = parse_error;
        return false;
    }
    const json::Value* board_tools = catalog.get("boardTools");
    const json::Value* board_tool = board_tools ? board_tools->get(board) : nullptr;
    if (!board_tool) {
        if (error) *error = "Плата " + board + " не входит в curated catalog bootstrap.json";
        return false;
    }

    SelectedToolset next;
    next.core_version = string_at(&catalog, "coreVersion");
    next.compiler.packager = "esp32";
    next.compiler.name = string_at(board_tool, "compiler");
    next.compiler.version = string_at(board_tool, "compilerVersion");
    if (next.core_version.empty() || next.compiler.name.empty() || next.compiler.version.empty()) {
        if (error) *error = "Неполные данные core/toolchain в bootstrap.json";
        return false;
    }

    const json::Value* common = catalog.get("commonTools");
    if (common && common->type == json::Type::Array) {
        for (const auto& item : common->array) next.common_tools.push_back(tool_ref(item));
    }
    const json::Value* builtin = catalog.get("builtinTools");
    if (builtin && builtin->type == json::Type::Array) {
        for (const auto& item : builtin->array) next.builtin_tools.push_back(tool_ref(item, "builtin"));
    }
    const json::Value* properties = catalog.get("compilerProperties");
    if (properties && properties->type == json::Type::Object) {
        for (const auto& item : properties->object)
            next.compiler_properties.emplace_back(item.first, item.second.as_string());
    }
    bool compiler_property_found = false;
    for (const auto& property : next.compiler_properties)
        if (property.second == next.compiler.name) compiler_property_found = true;
    if (!compiler_property_found || next.builtin_tools.empty()) {
        if (error) *error = "В bootstrap.json отсутствуют compiler property или discovery tools";
        return false;
    }

    json::Value official;
    if (!read_json(application_directory_ / "data" / "package_esp32_index.json", official, parse_error)) {
        if (error) *error = parse_error;
        return false;
    }
    const json::Value* packages = official.get("packages");
    if (!packages || packages->type != json::Type::Array) {
        if (error) *error = "Официальный ESP32 index не содержит packages";
        return false;
    }
    const json::Value* esp32_package = nullptr;
    for (const auto& package : packages->array)
        if (string_at(&package, "name") == "esp32") { esp32_package = &package; break; }
    if (!esp32_package) {
        if (error) *error = "В официальном ESP32 index нет package esp32";
        return false;
    }
    const json::Value* platforms = esp32_package->get("platforms");
    const json::Value* platform = nullptr;
    if (platforms && platforms->type == json::Type::Array) {
        for (const auto& item : platforms->array) {
            if (string_at(&item, "version") == next.core_version &&
                string_at(&item, "architecture") == "esp32") { platform = &item; break; }
        }
    }
    if (!platform) {
        if (error) *error = "В официальном index нет esp32:esp32@" + next.core_version;
        return false;
    }
    if (!valid_resource(*platform)) {
        if (error) *error = "В официальном index неполные URL, размер или SHA-256 core " + next.core_version;
        return false;
    }

    std::vector<ToolRef> dependencies;
    dependencies.push_back(next.compiler);
    dependencies.insert(dependencies.end(), next.common_tools.begin(), next.common_tools.end());
    json::Value selected_platform = *platform;
    json::Value dependency_array = array_value();
    json::Value tool_array = array_value();
    for (const auto& dependency : dependencies) {
        const json::Value* tool = find_tool(*esp32_package, dependency);
        if (!tool) {
            if (error) *error = "В официальном index отсутствует tool " + dependency.name + "@" + dependency.version;
            return false;
        }
        std::string metadata_error;
        if (!valid_tool_metadata(*tool, metadata_error)) {
            if (error) *error = metadata_error;
            return false;
        }
        dependency_array.array.push_back(dependency_json(dependency));
        tool_array.array.push_back(*tool);
        if (const json::Value* system = windows_system(*tool))
            next.download_bytes += size_at(system->get("size"));
        else {
            if (error) *error = "Для tool " + dependency.name + " нет Windows archive";
            return false;
        }
    }
    selected_platform.object["toolsDependencies"] = std::move(dependency_array);
    // Discovery and monitor tools are deliberately handled by the explicit
    // builtin operation, not silently as platform dependencies.
    selected_platform.object.erase("discoveryDependencies");
    selected_platform.object.erase("monitorDependencies");
    next.download_bytes += size_at(platform->get("size"));

    json::Value esp32_output = *esp32_package;
    json::Value platform_array = array_value();
    platform_array.array.push_back(std::move(selected_platform));
    esp32_output.object["platforms"] = std::move(platform_array);
    esp32_output.object["tools"] = std::move(tool_array);

    json::Value output = object_value();
    json::Value output_packages = array_value();
    output_packages.array.push_back(std::move(esp32_output));

    if (include_builtin) {
        json::Value builtin_package = object_value();
        builtin_package.object["name"] = string_value("builtin");
        builtin_package.object["maintainer"] = string_value("Arduino");
        builtin_package.object["websiteURL"] = string_value("https://github.com/arduino");
        builtin_package.object["email"] = string_value("info@arduino.cc");
        builtin_package.object["platforms"] = array_value();
        json::Value builtin_array = array_value();
        for (const auto& tool : next.builtin_tools) {
            const json::Value* source = nullptr;
            if (builtin && builtin->type == json::Type::Array) {
                for (const auto& item : builtin->array) {
                    if (string_at(&item, "name") == tool.name && string_at(&item, "version") == tool.version) {
                        source = &item;
                        break;
                    }
                }
            }
            if (!source) {
                if (error) *error = "Не удалось скопировать builtin tool " + tool.name;
                return false;
            }
            std::string metadata_error;
            if (!valid_tool_metadata(*source, metadata_error)) {
                if (error) *error = metadata_error;
                return false;
            }
            builtin_array.array.push_back(*source);
            if (const json::Value* system = windows_system(*source))
                next.builtin_download_bytes += size_at(system->get("size"));
            else {
                if (error) *error = "Для builtin tool " + tool.name + " нет Windows archive";
                return false;
            }
        }
        builtin_package.object["tools"] = std::move(builtin_array);
        output_packages.array.push_back(std::move(builtin_package));
    } else {
        // Keep the estimate useful for the first-run confirmation even though
        // builtin tools are not in the ordinary CLI index.
        if (builtin && builtin->type == json::Type::Array) {
            for (const auto& item : builtin->array) {
                if (const json::Value* system = windows_system(item))
                    next.builtin_download_bytes += size_at(system->get("size"));
            }
        }
    }

    output.object["packages"] = std::move(output_packages);
    const std::string serialized = json::stringify(output);
    const fs::path destination = data_directory_ / "package_index.json";
    std::string old;
    if (!read_text(destination, old) || old != serialized) {
        if (!write_text(destination, serialized)) {
            if (error) *error = "Не удалось записать локальный package_index.json";
            return false;
        }
        log("Локальный ESP32 index подготовлен для платы " + board + " и core " + next.core_version +
            (include_builtin ? " (с явной установкой builtin tools)." : "."));
    }

    selected_ = std::move(next);
    include_builtin_ = include_builtin;
    prepared_ = true;
    return true;
}

bool Bootstrap::core_installed(std::string* version) const {
    if (version) version->clear();
    const fs::path root = data_directory_ / "packages" / "esp32" / "hardware" / "esp32";
    std::error_code ec;
    if (!fs::is_directory(root, ec) || ec) return false;
    std::vector<std::string> versions;
    for (fs::directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_directory(ec) || ec) { ec.clear(); continue; }
        std::error_code platform_error, boards_error;
        if (fs::is_regular_file(it->path() / "platform.txt", platform_error) && !platform_error &&
            fs::is_regular_file(it->path() / "boards.txt", boards_error) && !boards_error)
            versions.push_back(it->path().filename().string());
        ec.clear();
    }
    if (versions.empty()) return false;
    std::sort(versions.begin(), versions.end(), [](const std::string& a, const std::string& b) {
        return compare_versions(a, b) < 0;
    });
    if (version) {
        *version = versions.back();
        if (!selected_.core_version.empty() &&
            std::find(versions.begin(), versions.end(), selected_.core_version) != versions.end())
            *version = selected_.core_version;
    }
    return true;
}

fs::path Bootstrap::core_directory(const std::string& version) const {
    return data_directory_ / "packages" / "esp32" / "hardware" / "esp32" / version;
}

bool Bootstrap::tool_installed(const ToolRef& tool) const {
    const fs::path directory = data_directory_ / "packages" / tool.packager / "tools" / tool.name / tool.version;
    return directory_has_files(directory);
}

bool Bootstrap::builtin_tool_installed(const ToolRef& tool) const {
    const fs::path directory = data_directory_ / "packages" / tool.packager / "tools" / tool.name / tool.version;
    std::error_code ec;
    // Arduino CLI's builtin ToolRelease.IsInstalled checks for the executable,
    // not merely for a partially extracted directory. Accept both Windows and
    // POSIX names so the same metadata remains useful for CLI fixtures.
    if (fs::is_regular_file(directory / (tool.name + ".exe"), ec) && !ec) return true;
    ec.clear();
    return fs::is_regular_file(directory / tool.name, ec) && !ec;
}

bool Bootstrap::required_tools_installed(std::vector<std::string>& missing) const {
    missing.clear();
    if (!prepared_) return false;
    std::vector<ToolRef> tools;
    tools.push_back(selected_.compiler);
    tools.insert(tools.end(), selected_.common_tools.begin(), selected_.common_tools.end());
    for (const auto& tool : tools)
        if (!tool_installed(tool)) missing.push_back(tool.name + "@" + tool.version);
    return missing.empty();
}

bool Bootstrap::builtin_tools_installed(std::vector<std::string>& missing) const {
    missing.clear();
    if (!prepared_) return false;
    for (const auto& tool : selected_.builtin_tools)
        if (!builtin_tool_installed(tool)) missing.push_back(tool.name + "@" + tool.version);
    return missing.empty();
}

bool Bootstrap::write_platform_overrides(std::string* error) const {
    if (error) error->clear();
    if (!prepared_) {
        if (error) *error = "ESP32 index ещё не подготовлен";
        return false;
    }
    const fs::path directory = core_directory(selected_.core_version);
    std::error_code ec;
    if (!fs::is_directory(directory, ec) || ec) {
        if (error) *error = "Каталог ядра ESP32 не найден: " + directory.string();
        return false;
    }
    const fs::path local_file = directory / "platform.local.txt";
    std::string existing;
    if (fs::exists(local_file, ec) && !ec) read_text(local_file, existing);

    const std::string begin = "# BEGIN ESP32 STUDIO MANAGED TOOL PATHS";
    const std::string end = "# END ESP32 STUDIO MANAGED TOOL PATHS";
    std::ostringstream managed;
    managed << begin << "\n";
    // The ESP32 release script rewrites these properties to runtime.tools
    // names such as esp-x32. Keep the same mapping here; using the old
    // xtensa-*-gcc name as a runtime property would leave compiler.path empty.
    for (const auto& property : selected_.compiler_properties) {
        if (property.second != selected_.compiler.name) continue;
        const std::string key = "tools." + property.first + ".path";
        const std::string runtime = "{runtime.tools." + property.second + ".path}";
        managed << key << "=" << runtime << "\n";
        managed << key << ".windows=" << runtime << "\n";
    }
    for (const auto& tool : selected_.common_tools) {
        const std::string key = "tools." + tool.name + ".path";
        const std::string runtime = "{runtime.tools." + tool.name + ".path}";
        managed << key << "=" << runtime << "\n";
        managed << key << ".windows=" << runtime << "\n";
    }
    managed << end;
    const std::string block = managed.str();

    std::string output;
    const size_t begin_pos = existing.find(begin);
    if (begin_pos != std::string::npos) {
        const size_t end_pos = existing.find(end, begin_pos);
        if (end_pos != std::string::npos) {
            const size_t after = end_pos + end.size();
            output = existing.substr(0, begin_pos) + block + existing.substr(after);
        } else {
            // An interrupted previous write must not leave two nested managed
            // blocks. Preserve user content before BEGIN and replace the rest.
            output = existing.substr(0, begin_pos) + block + "\n";
        }
    } else {
        output = existing + (existing.empty() || existing.back() == '\n' ? "" : "\n") + block + "\n";
    }
    if (!write_text(local_file, output)) {
        if (error) *error = "Не удалось записать platform.local.txt";
        return false;
    }
    return true;
}

} // namespace arduino
