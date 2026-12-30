#include "arduino.h"

#include "json.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>

namespace arduino {
namespace {

std::string lower(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

std::filesystem::path path_from_utf8(const std::string& value) {
    return std::filesystem::u8path(value);
}

std::string yaml_quote(const std::wstring& value) {
    std::string text = Arduino::narrow(value);
    std::string result = "'";
    for (char c : text) {
        if (c == '\'') result += "''";
        else result.push_back(c);
    }
    result += "'";
    return result;
}

std::vector<std::string> split_urls(const std::wstring& value) {
    std::string text = Arduino::narrow(value);
    std::vector<std::string> result;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find_first_of(",;", start);
        if (end == std::string::npos) end = text.size();
        std::string item = text.substr(start, end - start);
        auto first = item.find_first_not_of(" \t\r\n");
        auto last = item.find_last_not_of(" \t\r\n");
        if (first != std::string::npos) result.push_back(item.substr(first, last - first + 1));
        if (end == text.size()) break;
        start = end + 1;
    }
    return result;
}

std::string json_string(const json::Value* value) {
    return value ? value->as_string() : std::string();
}

std::vector<std::string> json_strings(const json::Value* value) {
    std::vector<std::string> result;
    if (value && value->type == json::Type::Array) {
        for (const auto& item : value->array) {
            if (item.type == json::Type::String) result.push_back(item.string);
        }
    }
    return result;
}

std::string join_arguments(const std::vector<std::wstring>& arguments) {
    std::ostringstream out;
    for (const auto& argument : arguments) {
        if (out.tellp() > 0) out << ' ';
        out << '"' << Arduino::narrow(argument) << '"';
    }
    return out.str();
}

std::string trim_text(const std::string& value) {
    size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    size_t last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::map<std::string, std::string> read_library_properties(const std::filesystem::path& directory) {
    std::map<std::string, std::string> result;
    std::ifstream input(directory / "library.properties");
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        result[trim_text(line.substr(0, equals))] = trim_text(line.substr(equals + 1));
    }
    return result;
}

std::vector<std::string> property_list(const std::string& value) {
    std::vector<std::string> result;
    size_t start = 0;
    while (start <= value.size()) {
        size_t end = value.find(',', start);
        if (end == std::string::npos) end = value.size();
        const std::string item = trim_text(value.substr(start, end - start));
        if (!item.empty()) result.push_back(item);
        if (end == value.size()) break;
        start = end + 1;
    }
    return result;
}

std::vector<std::string> library_file_includes(const std::filesystem::path& directory) {
    const auto properties = read_library_properties(directory);
    const auto declared = properties.find("includes");
    if (declared != properties.end() && !declared->second.empty()) return property_list(declared->second);

    std::error_code ec;
    const std::filesystem::path source = std::filesystem::is_directory(directory / "src", ec)
        ? directory / "src" : directory;
    std::vector<std::string> result;
    std::filesystem::recursive_directory_iterator it(source, std::filesystem::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (it->is_directory(ec)) {
            const auto name = lower(it->path().filename().string());
            if (name == "examples" || name == "test" || name == "tests" || name == ".git")
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        const auto extension = lower(it->path().extension().string());
        if (extension != ".h" && extension != ".hpp" && extension != ".hh") continue;
        result.push_back(it->path().lexically_relative(source).generic_string());
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

} // namespace

Arduino::Arduino(std::filesystem::path application_directory, Settings settings,
                 LogCallback log, CancelCallback cancelled, ChoiceCallback choose)
    : application_directory_(std::move(application_directory)), settings_(std::move(settings)),
      log_(std::move(log)), cancelled_(std::move(cancelled)), choose_(std::move(choose)),
      executable_(application_directory_ / "arduino-cli.exe"),
      config_file_(application_directory_ / "arduino-cli.yaml"),
      bootstrap_(application_directory_, std::filesystem::path(settings_.data_dir), log_) {
    // Keep the CLI executable and its configuration together in the selected
    // application directory. The data/user directories are derived from
    // settings_.data_dir in write_config().
}

void Arduino::log(const std::string& text, bool error) const {
    if (log_) log_(text, error);
}

std::wstring Arduino::widen(const std::string& value) {
    if (value.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    UINT code_page = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (!length) {
        code_page = CP_ACP;
        flags = 0;
        length = MultiByteToWideChar(code_page, flags, value.data(), static_cast<int>(value.size()), nullptr, 0);
    }
    std::wstring result(length, L'\0');
    if (length) MultiByteToWideChar(code_page, flags, value.data(), static_cast<int>(value.size()), result.data(), length);
    return result;
}

std::string Arduino::narrow(const std::wstring& value) {
    if (value.empty()) return {};
    int length = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(length, '\0');
    if (length) WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), length, nullptr, nullptr);
    return result;
}

std::vector<std::wstring> Arduino::base_arguments() const {
    std::vector<std::wstring> result{L"--config-file", config_file_.wstring(), L"--no-color"};
    if (settings_.verbose) {
        result.push_back(L"--log-level");
        result.push_back(L"debug");
    }
    return result;
}

bool Arduino::write_config(std::string* error) {
    if (error) error->clear();
    // Additional board URLs are intentionally not a route to other cores.
    // Accept the official ESP32 URL for compatibility with old settings, but
    // use the bundled pinned index instead of downloading it again.
    for (const auto& url : split_urls(settings_.additional_urls)) {
        if (url != kEsp32Index && url != "https://dl.espressif.com/dl/package_esp32_index.json") {
            if (error) *error = "Дополнительные URL плат отключены: ESP32 Studio использует только встроенный официальный ESP32 index.";
            return false;
        }
    }
    const std::filesystem::path data_directory = path_from_utf8(Arduino::narrow(settings_.data_dir));
    const std::filesystem::path cli_user_directory = data_directory / L"user";
    const std::filesystem::path downloads_directory = data_directory.parent_path() / L"staging";
    std::error_code ec;
    const auto make_directory = [&](const std::filesystem::path& directory) {
        if (directory.empty()) return true;
        std::filesystem::create_directories(directory, ec);
        return !ec;
    };
    const std::filesystem::path sketchbook_directory =
        path_from_utf8(Arduino::narrow(settings_.sketchbook_dir));
    if (!make_directory(data_directory) || !make_directory(cli_user_directory) ||
        !make_directory(downloads_directory) || !make_directory(sketchbook_directory) ||
        !make_directory(config_file_.parent_path())) {
        if (error) *error = "Не удалось создать каталоги настроек: " + ec.message();
        return false;
    }
    // ESP32 Studio deliberately uses its bundled, validated local indexes.
    // Leaving additional_urls empty is important: arduino-cli's firstUpdate
    // would otherwise try to download the default Arduino index (and any
    // user-supplied URL) before executing even a local list command.
    std::ostringstream yaml;
    yaml << "board_manager:\n  additional_urls: []\n  enable_unsafe_install: false\n";
    yaml << "directories:\n"
         << "  data: " << yaml_quote(settings_.data_dir) << "\n"
         << "  downloads: " << yaml_quote(downloads_directory.wstring()) << "\n"
         // Libraries belong to the CLI, not to the user's sketch folder.
         // Keeping them below data_dir puts them in the program directory by
         // default while sketches remain in settings_.sketchbook_dir.
         << "  user: " << yaml_quote(cli_user_directory.wstring()) << "\n"
         << "library:\n  enable_unsafe_install: false\n"
         << "logging:\n  level: " << (settings_.verbose ? "debug" : "info") << "\n"
         << "locale: 'ru'\n";
    if (!settings_.proxy.empty()) yaml << "network:\n  proxy: " << yaml_quote(settings_.proxy) << "\n";
    std::ofstream output(config_file_, std::ios::binary | std::ios::trunc);
    if (!output) {
        if (error) *error = "Не удалось записать arduino-cli.yaml";
        return false;
    }
    output << yaml.str();
    if (!output) {
        if (error) *error = "Ошибка записи arduino-cli.yaml";
        return false;
    }
    return true;
}

process::Result Arduino::cli(const std::vector<std::wstring>& arguments,
                             DWORD timeout_ms, bool show_output) {
    return cli_impl(arguments, timeout_ms, show_output, false);
}

process::Result Arduino::cli_impl(const std::vector<std::wstring>& arguments,
                                  DWORD timeout_ms, bool show_output, bool include_builtin) {
    std::string config_error;
    if (!write_config(&config_error)) {
        process::Result failed;
        failed.error = config_error.empty() ? "Не удалось подготовить конфигурацию arduino-cli" : config_error;
        log(failed.error, true);
        return failed;
    }
    if (!std::filesystem::exists(executable_)) {
        process::Result failed;
        failed.error = "arduino-cli.exe не найден рядом с ESP32Studio.exe";
        return failed;
    }
    // Recreate the indexes on every invocation. This is cheap compared with a
    // process start and, importantly, also recovers after the user clears the
    // cache. package_index.json is the default index filename used by CLI;
    // its presence prevents firstUpdate from downloading package_index.tar.bz2.
    std::string index_error;
    if (!bootstrap_.prepare(active_fqbn_, &index_error, include_builtin)) {
        process::Result failed;
        failed.error = index_error;
        return failed;
    }
    std::vector<std::wstring> all = base_arguments();
    all.insert(all.end(), arguments.begin(), arguments.end());
    log(std::string("arduino-cli ") + join_arguments(arguments));
    auto output = [this, show_output](const std::string& data, bool is_stderr) {
        if (show_output && log_) log_(data, is_stderr);
    };
    return process::run(executable_.wstring(), all, application_directory_.wstring(), timeout_ms,
                        [this] { return cancelled_ && cancelled_(); }, output);
}

bool Arduino::core_installed(std::string* error) {
    if (error) error->clear();
    // Do not initialize arduino-cli just to answer this question. CLI
    // initialization may install builtin tools or download missing indexes.
    std::string version;
    return bootstrap_.core_installed(&version);
}

bool Arduino::ensure_builtin_tools() {
    std::string error;
    if (active_fqbn_.empty()) active_fqbn_ = "esp32:esp32:esp32";
    // This is the only path that temporarily adds builtin tools to the local
    // package index. All other CLI calls use the ordinary index without them.
    if (!bootstrap_.prepare(active_fqbn_, &error, true)) {
        log("Не удалось подготовить локальные индексы: " + error, true);
        return false;
    }
    std::vector<std::string> missing;
    if (bootstrap_.builtin_tools_installed(missing)) {
        if (!bootstrap_.prepare(active_fqbn_, &error, false)) {
            log("Не удалось восстановить обычный локальный index: " + error, true);
            return false;
        }
        return true;
    }
    std::ostringstream names;
    for (size_t i = 0; i < missing.size(); ++i) {
        if (i) names << ", ";
        names << missing[i];
    }
    log("Явная установка служебных discovery tools: " + names.str() +
        ". Будут скачаны только архивы из pinned metadata; другие ядра не запрашиваются.");
    const double builtin_mib = static_cast<double>(bootstrap_.selected().builtin_download_bytes) /
                               (1024.0 * 1024.0);
    std::ostringstream size_message;
    size_message << std::fixed << std::setprecision(1)
                 << "Примерный размер discovery archives: " << builtin_mib << " MiB.";
    log(size_message.str());
    auto result = cli_impl({L"core", L"list", L"--json"}, 20 * 60 * 1000, true, true);
    // Never leave the downloadable builtin package in the ordinary index:
    // otherwise the next unrelated CLI command could retry downloads silently.
    std::string restore_error;
    const bool restored = bootstrap_.prepare(active_fqbn_, &restore_error, false);
    if (!restored) log("Не удалось восстановить обычный локальный index: " + restore_error, true);
    if (!result.started || result.exit_code != 0 || result.cancelled || result.timed_out) {
        log("Не удалось подготовить discovery tools. Проверьте сеть, прокси и журнал.", true);
        if (!result.error.empty()) log(result.error, true);
        return false;
    }
    if (!restored || !bootstrap_.builtin_tools_installed(missing)) {
        std::ostringstream remaining;
        for (size_t i = 0; i < missing.size(); ++i) {
            if (i) remaining << ", ";
            remaining << missing[i];
        }
        log("CLI не установил служебные инструменты: " + remaining.str(), true);
        return false;
    }
    log("Discovery tools установлены успешно.");
    return true;
}

bool Arduino::install_plan(const std::wstring& fqbn, bool& core_needed, bool& builtin_needed,
                           unsigned long long& download_bytes, std::string* error) {
    if (error) error->clear();
    active_fqbn_ = narrow(fqbn.empty() ? L"esp32:esp32:esp32" : fqbn);
    core_needed = true;
    builtin_needed = true;
    download_bytes = 0;
    if (!bootstrap_.prepare(active_fqbn_, error, false)) return false;
    std::string installed_version;
    const bool core_present = bootstrap_.core_installed(&installed_version) &&
                              installed_version == bootstrap_.selected().core_version;
    std::vector<std::string> missing;
    const bool required_present = bootstrap_.required_tools_installed(missing);
    core_needed = !core_present || !required_present;
    builtin_needed = !bootstrap_.builtin_tools_installed(missing);
    if (core_needed) download_bytes += bootstrap_.selected().download_bytes;
    if (builtin_needed) download_bytes += bootstrap_.selected().builtin_download_bytes;
    return true;
}

bool Arduino::ensure_core(const std::wstring& fqbn) {
    active_fqbn_ = narrow(fqbn.empty() ? L"esp32:esp32:esp32" : fqbn);
    std::string error;
    if (!bootstrap_.prepare(active_fqbn_, &error, false)) {
        log("Не удалось подготовить ESP32 index: " + error, true);
        return false;
    }
    const std::string wanted_version = bootstrap_.selected().core_version;
    std::string installed_version;
    const bool installed = bootstrap_.core_installed(&installed_version);
    std::vector<std::string> missing_required, missing_builtin;
    const bool required_ok = bootstrap_.required_tools_installed(missing_required);
    bootstrap_.builtin_tools_installed(missing_builtin); // Keep metadata initialized for diagnostics.

    if (installed && installed_version == wanted_version && required_ok) {
        if (!bootstrap_.write_platform_overrides(&error)) {
            log("Не удалось применить локальные пути toolchain: " + error, true);
            return false;
        }
        log("Ядро esp32:esp32@" + wanted_version + " и выбранный toolchain уже установлены.");
        return true;
    }

    log("Будет установлено ТОЛЬКО esp32:esp32@" + wanted_version +
        " и toolchain для платы " + active_fqbn_ + ". Другие ядра не будут запрошены.");
    log_core_size_estimate(wanted_version);

    // core install returns immediately when a platform is already present,
    // even if a newly selected board needs another compiler. Move only the
    // platform directory aside (not the tool cache), then restore it if the
    // installation fails. This makes board switching possible without
    // deleting previously downloaded toolchain archives.
    std::filesystem::path platform_directory, backup_directory;
    if (installed) {
        platform_directory = bootstrap_.core_directory(installed_version);
        backup_directory = std::filesystem::path(settings_.data_dir) / "esp32studio-backup" /
                           (installed_version + "-" + std::to_string(GetTickCount64()));
        std::error_code ec;
        std::filesystem::create_directories(backup_directory.parent_path(), ec);
        std::filesystem::rename(platform_directory, backup_directory, ec);
        if (ec) {
            log("Не удалось подготовить переустановку ядра: " + ec.message(), true);
            return false;
        }
        log("Текущая платформа временно исключена из scans CLI для докачки выбранного toolchain.");
    }
    auto restore_platform = [&] {
        if (backup_directory.empty()) return;
        std::error_code ec;
        const auto new_directory = bootstrap_.core_directory(wanted_version);
        std::filesystem::remove_all(new_directory, ec);
        ec.clear();
        std::filesystem::rename(backup_directory, platform_directory, ec);
        if (ec) log("Не удалось восстановить предыдущую платформу: " + ec.message(), true);
    };

    const std::wstring reference = L"esp32:esp32@" + widen(wanted_version);
    auto install = cli({L"core", L"install", reference}, 60 * 60 * 1000, true);
    if (!install.started || install.exit_code != 0 || install.cancelled || install.timed_out) {
        restore_platform();
        log("Установка esp32:esp32@" + wanted_version + " не завершена. Другие ядра не устанавливались.", true);
        if (!install.error.empty()) log(install.error, true);
        return false;
    }

    if (!bootstrap_.required_tools_installed(missing_required)) {
        std::ostringstream remaining;
        for (size_t i = 0; i < missing_required.size(); ++i) {
            if (i) remaining << ", ";
            remaining << missing_required[i];
        }
        log("Core установлен, но выбранный toolchain неполон: " + remaining.str(), true);
        restore_platform();
        return false;
    }
    if (!bootstrap_.write_platform_overrides(&error)) {
        log("Не удалось применить локальные пути toolchain: " + error, true);
        restore_platform();
        return false;
    }
    std::string verified_version;
    if (!bootstrap_.core_installed(&verified_version) || verified_version != wanted_version) {
        log("CLI не подтвердил установку esp32:esp32@" + wanted_version + ".", true);
        restore_platform();
        return false;
    }
    if (!backup_directory.empty()) {
        std::error_code ec;
        std::filesystem::remove_all(backup_directory, ec);
    }
    log("Ядро esp32:esp32@" + wanted_version + " и выбранный toolchain установлены успешно.");
    return true;
}

void Arduino::log_core_size_estimate(const std::string& latest_version) {
    const double mib = static_cast<double>(bootstrap_.estimated_download_bytes()) /
                       (1024.0 * 1024.0);
    if (mib <= 0) {
        log("Оценочный размер набора недоступен; arduino-cli покажет фактический прогресс.");
        return;
    }
    std::ostringstream message;
    message << std::fixed << std::setprecision(1)
            << "Полный набор esp32:esp32@" << latest_version
            << " + выбранный Windows toolchain + builtin tools: примерно "
            << mib << " MiB. Уже кэшированные архивы будут использованы повторно.";
    log(message.str());
}

std::vector<Library> Arduino::installed_libraries(const std::wstring& fqbn) {
    (void)fqbn; // The filesystem inventory is board-independent; compatibility
                // is checked when a candidate is selected for installation.
    std::vector<Library> result;
    const std::filesystem::path data_directory(settings_.data_dir);
    std::vector<std::filesystem::path> roots = {
        data_directory / "user" / "libraries",
        data_directory / "packages" / "builtin" / "libraries",
        data_directory / "libraries"
    };
    // Libraries bundled with the installed ESP32 core live below the core
    // version directory, not below data/user. Include them so core-provided
    // headers such as WiFi, SD and ESP32Servo are not mistaken for missing
    // third-party libraries.
    const std::filesystem::path core_root = data_directory / "packages" / "esp32" / "hardware" / "esp32";
    std::error_code core_error;
    for (std::filesystem::directory_iterator it(core_root, core_error), end;
         it != end; it.increment(core_error)) {
        if (core_error) { core_error.clear(); continue; }
        if (it->is_directory(core_error) && !core_error &&
            std::filesystem::is_directory(it->path() / "libraries", core_error) && !core_error)
            roots.push_back(it->path() / "libraries");
        core_error.clear();
    }
    std::set<std::string> seen;
    for (const auto& root : roots) {
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) continue;
        for (std::filesystem::directory_iterator it(root, ec), end; it != end; it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            if (!it->is_directory(ec) || ec) { ec.clear(); continue; }
            const auto directory = it->path();
            const auto properties = read_library_properties(directory);
            const auto name = properties.find("name");
            const auto version = properties.find("version");
            Library entry;
            entry.name = name != properties.end() ? name->second : directory.filename().string();
            entry.version = version != properties.end() ? version->second : std::string();
            entry.install_dir = directory;
            const auto includes = properties.find("includes");
            if (includes != properties.end()) entry.includes = property_list(includes->second);
            if (entry.includes.empty()) entry.includes = library_file_includes(directory);
            if (!entry.name.empty() && seen.insert(directory.string()).second)
                result.push_back(std::move(entry));
        }
    }
    std::sort(result.begin(), result.end(), [](const Library& a, const Library& b) {
        return sketch::normalize(a.name) < sketch::normalize(b.name);
    });
    return result;
}

bool Arduino::header_installed(const std::string& header, const std::vector<Library>& libraries) const {
    std::string wanted = sketch::header_key(header);
    for (const auto& library : libraries) {
        for (const auto& include : library.includes) {
            if (sketch::header_key(include) == wanted) return true;
        }
        // Some older indexes omit provides_includes. This fallback is
        // deliberately conservative and uses the library name, not a guess
        // about an arbitrary header.
        std::string base = wanted;
        size_t dot = base.rfind('.');
        if (dot != std::string::npos) base.resize(dot);
        if (sketch::normalize(library.name) == sketch::normalize(base)) return true;
    }
    return false;
}

bool Arduino::is_core_header(const std::string& header) {
    std::string full = lower(header);
    std::replace(full.begin(), full.end(), '\\', '/');
    std::string base = sketch::header_key(full);
    static const std::set<std::string> exact = {
        "arduino.h", "wiring.h", "wiring_private.h", "wstring.h", "wcharacter.h",
        "print.h", "stream.h", "client.h", "server.h", "udp.h", "ipaddress.h",
        "hardwareserial.h", "spi.h", "wire.h", "preferences.h", "fs.h", "sd.h",
        "sd_mmc.h", "update.h", "wifi.h", "wificlient.h", "wifiserver.h", "wifiudp.h",
        "httpclient.h", "httprequest.h", "esp32-hal.h", "esp32-hal-gpio.h",
        "pins_arduino.h", "binary.h", "math.h", "stdlib.h", "stdint.h", "stdio.h",
        "string.h", "strings.h", "math.hpp", "stdlib.hpp"
    };
    if (exact.count(base)) return true;
    if (full.rfind("driver/", 0) == 0 || full.rfind("freertos/", 0) == 0 ||
        full.rfind("lwip/", 0) == 0 || full.rfind("esp_", 0) == 0 ||
        full.rfind("esp32-hal-", 0) == 0 || full.rfind("soc/", 0) == 0 ||
        full.rfind("hal/", 0) == 0 || full.rfind("rom/", 0) == 0) return true;
    return false;
}

bool Arduino::compatible(const Candidate& candidate) const {
    if (candidate.architectures.empty()) return true;
    for (const auto& architecture : candidate.architectures) {
        std::string value = lower(architecture);
        if (value == "*" || value == "esp32" || value.rfind("esp32", 0) == 0) return true;
    }
    return false;
}

std::vector<Candidate> Arduino::search_libraries(const std::string& query, std::string* error) {
    if (error) error->clear();
    auto result = cli({L"lib", L"search", Arduino::widen(query), L"--json"}, 15 * 60 * 1000, false);
    std::vector<Candidate> candidates;
    if (!result.started) {
        if (error) *error = result.error;
        return candidates;
    }
    if (result.cancelled || result.timed_out) {
        if (error) *error = result.error;
        return candidates;
    }
    json::Value root;
    std::string parse_error;
    if (!json::parse(result.stdout_text, root, &parse_error)) {
        if (error) *error = "Некорректный JSON lib search: " + parse_error;
        return candidates;
    }
    if (const auto* message = root.get("error")) {
        if (error) *error = message->as_string();
        return candidates;
    }
    const auto* libraries = root.get("libraries");
    if (!libraries || libraries->type != json::Type::Array) return candidates;
    std::set<std::string> seen;
    for (const auto& item : libraries->array) {
        Candidate candidate;
        candidate.name = json_string(item.get("name"));
        const json::Value* details = item.get("latest");
        if (!details || details->type != json::Type::Object) {
            if (const auto* releases = item.get("releases"); releases && releases->type == json::Type::Object && !releases->object.empty())
                details = &releases->object.begin()->second;
        }
        if (details) {
            candidate.version = json_string(details->get("version"));
            candidate.architectures = json_strings(details->get("architectures"));
            candidate.provides = json_strings(details->get("provides_includes"));
        }
        if (candidate.name.empty()) continue;
        std::string key = sketch::normalize(candidate.name) + "@" + candidate.version;
        if (seen.insert(key).second) candidates.push_back(std::move(candidate));
    }
    return candidates;
}

std::vector<Candidate> Arduino::search_header(const std::string& header, std::string* error) {
    // Arduino CLI 1.4.x accepts the QV provides:Header.h form for the
    // providesIncludes index field. The equals form is not reliable across
    // CLI versions, so use the form verified against 1.4.1.
    std::string query_header = header;
    std::replace(query_header.begin(), query_header.end(), '\\', '/');
    auto all = search_libraries("provides:" + query_header, error);
    const std::string wanted_full = lower(query_header);
    const std::string wanted_base = lower(sketch::header_key(query_header));
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Candidate& candidate) {
        if (!compatible(candidate)) return true;
        if (candidate.provides.empty()) return false;
        for (const auto& provided : candidate.provides) {
            std::string value = lower(provided);
            std::replace(value.begin(), value.end(), '\\', '/');
            const bool simple_header = query_header.find('/') == std::string::npos &&
                                       value.find('/') == std::string::npos;
            if (value == wanted_full || (simple_header && lower(sketch::header_key(value)) == wanted_base))
                return false;
        }
        return true;
    }), all.end());
    return all;
}

bool Arduino::install_library(const std::string& specification, const std::wstring& fqbn) {
    if (specification.empty()) return false;
    if (!fqbn.empty()) active_fqbn_ = narrow(fqbn);
    log("Устанавливаю библиотеку: " + specification);
    // The curated index is local. CLI resolves dependencies from that same
    // index and downloads only the selected archives, with SHA-256 checks.
    auto result = cli({L"lib", L"install", Arduino::widen(specification)}, 30 * 60 * 1000, true);
    if (!result.started || result.exit_code != 0 || result.cancelled || result.timed_out) {
        log("Не удалось установить " + specification + ". Проверьте интернет, прокси и журнал.", true);
        if (!result.error.empty()) log(result.error, true);
        return false;
    }
    log("Библиотека " + specification + " установлена (включая необходимые зависимости).");
    return true;
}

bool Arduino::uninstall_library(const std::string& name) {
    if (name.empty()) return false;
    log("Удаляю библиотеку: " + name);
    auto result = cli({L"lib", L"uninstall", Arduino::widen(name)}, 10 * 60 * 1000, true);
    if (!result.started || result.exit_code != 0 || result.cancelled || result.timed_out) {
        log("Не удалось удалить библиотеку " + name, true);
        return false;
    }
    log("Библиотека " + name + " удалена.");
    return true;
}

bool Arduino::update_library_index() {
    // The application intentionally ships a pinned, curated library catalog.
    // Refreshing it means restoring that catalog locally, never downloading
    // the default Arduino catalog (which could expose unrelated packages).
    std::string error;
    if (!bootstrap_.ensure_library_index(&error)) {
        log("Не удалось восстановить curated library index: " + error, true);
        return false;
    }
    if (!bootstrap_.prepare(active_fqbn_, &error, false)) {
        log("Не удалось обновить локальные индексы: " + error, true);
        return false;
    }
    log("Локальные curated indexes проверены; pinned версии не изменены.");
    return true;
}

bool Arduino::prepare_libraries(const std::filesystem::path& sketch_directory,
                                const std::wstring& fqbn, bool auto_install) {
    libraries_changed_ = false;
    if (!auto_install) {
        log("Автоустановка библиотек отключена в настройках.");
        return true;
    }
    std::string error;
    if (!core_installed(&error)) {
        if (!error.empty()) log("Не удалось проверить ядро: " + error, true);
        else log("Ядро esp32:esp32 не установлено. Сначала запустите мастер первого запуска.", true);
        return false;
    }
    auto scan = sketch::scan(sketch_directory, &error);
    if (!error.empty()) {
        log(error, true);
        return false;
    }
    std::set<std::string> attempted;
    for (int pass = 0; pass < 16; ++pass) {
        auto libraries = installed_libraries(fqbn);
        bool installed_something = false;
        for (const auto& use : scan.includes) {
            bool requested_missing = false;
            if (!use.requested_library.empty()) {
                requested_missing = true;
                for (const auto& library : libraries) {
                    if (sketch::normalize(library.name) == sketch::normalize(use.requested_library) &&
                        (use.requested_version.empty() || library.version == use.requested_version)) {
                        requested_missing = false;
                        break;
                    }
                }
            }
            if (!requested_missing && (is_core_header(use.header) || header_installed(use.header, libraries))) continue;
            std::string key = sketch::header_key(use.header) + "|" +
                              sketch::normalize(use.requested_library) + "@" + use.requested_version;
            if (attempted.count(key)) {
                log("Библиотека для " + use.header + " установлена, но CLI не сообщает этот заголовок. Проверьте библиотеку.", true);
                return false;
            }
            attempted.insert(key);
            auto candidates = search_header(use.header, &error);
            if (!error.empty()) {
                log("Ошибка поиска библиотеки для " + use.header + ": " + error, true);
                return false;
            }
            if (candidates.empty()) {
                log("Не найдена библиотека, предоставляющая " + use.header + ". Проверьте имя include и индекс библиотек.", true);
                return false;
            }
            Candidate selected = candidates.front();
            if (!use.requested_library.empty()) {
                bool requested_found = false;
                for (const auto& candidate : candidates) {
                    if (sketch::normalize(candidate.name) == sketch::normalize(use.requested_library)) {
                        selected = candidate;
                        requested_found = true;
                        break;
                    }
                }
                if (!requested_found) {
                    log("Явно запрошенная библиотека " + use.requested_library +
                        " не найдена среди библиотек, предоставляющих " + use.header + ".", true);
                    return false;
                }
            }
            if (candidates.size() > 1 && use.requested_library.empty()) {
                log("Найдено несколько библиотек для " + use.header + ". Требуется выбор в GUI.");
                if (!choose_ || !choose_(candidates, selected)) {
                    log("Установка библиотеки отменена или не выбран вариант.", true);
                    return false;
                }
            }
            std::string requested_version;
            if (!use.requested_version.empty()) requested_version = use.requested_version;
            else {
                auto it = scan.library_versions.find(sketch::normalize(selected.name));
                if (it != scan.library_versions.end()) requested_version = it->second;
            }
            const std::string indexed_version = selected.version;
            if (!requested_version.empty() && requested_version != indexed_version) {
                log("Запрашиваемая версия " + selected.name + "@" + requested_version +
                    " отсутствует в pinned curated index (доступна " + indexed_version +
                    "). Обновите pinned metadata явно.", true);
                return false;
            }
            if (!requested_version.empty()) selected.version = requested_version;
            bool already = false;
            for (const auto& library : libraries) {
                if (sketch::normalize(library.name) == sketch::normalize(selected.name) &&
                    (requested_version.empty() || library.version == requested_version)) {
                    already = true;
                    break;
                }
            }
            if (already) continue;
            std::ostringstream message;
            message << "Нужен заголовок " << use.header << " (" << use.file.filename().string()
                    << ":" << use.line << ").";
            log(message.str());
            if (!install_library(selected.specification(), fqbn)) return false;
            libraries_changed_ = true;
            installed_something = true;
            break; // Re-read installed_libraries after every installation.
        }
        if (!installed_something) return true;
    }
    log("Превышено число попыток автоустановки библиотек.", true);
    return false;
}

std::filesystem::path Arduino::build_directory(const std::filesystem::path& sketch_directory) const {
    return sketch_directory / ".esp32studio-build";
}

process::Result Arduino::compile(const std::filesystem::path& sketch_directory,
                                 const std::wstring& fqbn) {
    // Compile is an explicit user operation. Ensure the selected ESP32 core
    // and its compiler first; the old prepare_libraries-only path could call
    // CLI without ever installing the core.
    if (!ensure_core(fqbn) || !ensure_builtin_tools()) {
        process::Result failed;
        failed.error = "Подготовка ESP32 core/toolchain/discovery tools не завершена";
        return failed;
    }
    if (!prepare_libraries(sketch_directory, fqbn, settings_.auto_install_libraries)) {
        process::Result failed;
        failed.error = "Подготовка библиотек не завершена";
        return failed;
    }
    auto run_compile = [&] {
        log("Компиляция скетча для " + narrow(fqbn) + " ...");
        std::vector<std::wstring> args{L"compile", L"--fqbn", fqbn, L"--warnings", L"default",
                                       L"--build-path", build_directory(sketch_directory).wstring()};
        if (settings_.verbose) args.push_back(L"--verbose");
        return cli(args, 45 * 60 * 1000, true);
    };
    auto result = run_compile();
    if (settings_.auto_install_libraries && result.started && result.exit_code != 0 &&
        !result.cancelled && !result.timed_out) {
        // A second resolve can discover a dependency exposed by the compiler
        // or a library whose index metadata was incomplete. Retry only when
        // this resolve actually installs something.
        if (prepare_libraries(sketch_directory, fqbn, true) && libraries_changed_) {
            log("Установлена дополнительная библиотека. Повторная компиляция...");
            result = run_compile();
        }
    }
    if (result.started && result.exit_code == 0 && !result.cancelled && !result.timed_out)
        log("Компиляция завершена успешно.");
    else if (!result.error.empty()) log(result.error, true);
    else log("Компиляция завершилась с ошибкой. Смотрите сообщения выше.", true);
    return result;
}

process::Result Arduino::upload(const std::filesystem::path& sketch_directory,
                                const std::wstring& fqbn, const std::wstring& port) {
    if (port.empty()) {
        process::Result failed;
        failed.error = "Выберите COM-порт ESP32";
        log(failed.error, true);
        return failed;
    }
    if (!ensure_core(fqbn) || !ensure_builtin_tools()) {
        process::Result failed;
        failed.error = "Подготовка ESP32 core/toolchain/discovery tools для загрузки не завершена";
        log(failed.error, true);
        return failed;
    }
    log("Загрузка на порт " + narrow(port) + " ...");
    std::vector<std::wstring> args{L"upload", L"--fqbn", fqbn, L"--port", port,
                                   L"--input-dir", build_directory(sketch_directory).wstring()};
    if (settings_.verbose) args.push_back(L"--verbose");
    auto result = cli(args, 20 * 60 * 1000, true);
    if (result.exit_code == 0 && !result.cancelled && !result.timed_out) log("Загрузка завершена успешно.");
    else if (!result.error.empty()) log(result.error, true);
    else log("Загрузка не удалась. Проверьте, что плата подключена и порт не занят.", true);
    return result;
}

} // namespace arduino
