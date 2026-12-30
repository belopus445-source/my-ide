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

std::vector<std::string> library_file_includes(const std::filesystem::path& directory) {
    std::vector<std::string> result;
    std::ifstream properties(directory / "library.properties");
    std::string line;
    while (std::getline(properties, line)) {
        if (line.rfind("includes=", 0) != 0) continue;
        std::string list = line.substr(9);
        size_t start = 0;
        while (start <= list.size()) {
            size_t end = list.find(',', start);
            if (end == std::string::npos) end = list.size();
            std::string item = trim_text(list.substr(start, end - start));
            if (!item.empty()) result.push_back(item);
            if (end == list.size()) break;
            start = end + 1;
        }
    }
    if (!result.empty()) return result;
    std::error_code ec;
    auto source = directory / "src";
    if (!std::filesystem::is_directory(source, ec)) return result;
    std::filesystem::recursive_directory_iterator it(source, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (!it->is_regular_file(ec)) continue;
        auto extension = lower(it->path().extension().string());
        if (extension != ".h" && extension != ".hpp" && extension != ".hh") continue;
        result.push_back(it->path().lexically_relative(source).generic_string());
    }
    return result;
}

} // namespace

Arduino::Arduino(std::filesystem::path application_directory, Settings settings,
                 LogCallback log, CancelCallback cancelled, ChoiceCallback choose)
    : application_directory_(std::move(application_directory)), settings_(std::move(settings)),
      log_(std::move(log)), cancelled_(std::move(cancelled)), choose_(std::move(choose)),
      executable_(application_directory_ / "arduino-cli.exe"),
      config_file_(application_directory_ / "arduino-cli.yaml") {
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
    const std::filesystem::path data_directory = path_from_utf8(Arduino::narrow(settings_.data_dir));
    const std::filesystem::path cli_user_directory = data_directory / L"user";
    const std::filesystem::path downloads_directory = data_directory.parent_path() / L"staging";
    std::error_code ec;
    std::filesystem::create_directories(data_directory, ec);
    std::filesystem::create_directories(cli_user_directory, ec);
    std::filesystem::create_directories(path_from_utf8(Arduino::narrow(settings_.sketchbook_dir)), ec);
    std::filesystem::create_directories(config_file_.parent_path(), ec);
    if (ec) {
        if (error) *error = "Не удалось создать каталоги настроек: " + ec.message();
        return false;
    }
    std::vector<std::string> urls = split_urls(settings_.additional_urls);
    if (urls.empty()) urls.push_back(kEsp32Index);
    bool has_esp32 = false;
    for (const auto& url : urls) if (url == kEsp32Index) has_esp32 = true;
    if (!has_esp32) urls.insert(urls.begin(), kEsp32Index);

    std::ostringstream yaml;
    yaml << "board_manager:\n  additional_urls:\n";
    for (const auto& url : urls) yaml << "    - " << yaml_quote(widen(url)) << "\n";
    yaml << "  enable_unsafe_install: false\n";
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
    if (!write_config()) {
        process::Result failed;
        failed.error = "Не удалось подготовить конфигурацию arduino-cli";
        return failed;
    }
    if (!std::filesystem::exists(executable_)) {
        process::Result failed;
        failed.error = "arduino-cli.exe не найден рядом с ESP32Studio.exe";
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
    auto result = cli({L"core", L"list", L"--json"}, 90 * 1000, false);
    if (!result.started) {
        if (error) *error = result.error;
        return false;
    }
    if (result.cancelled || result.timed_out) {
        if (error) *error = result.error;
        return false;
    }
    json::Value root;
    std::string parse_error;
    if (!json::parse(result.stdout_text, root, &parse_error)) {
        if (error) *error = "Некорректный JSON core list: " + parse_error;
        return false;
    }
    if (const auto* message = root.get("error")) {
        if (error) *error = message->as_string();
        return false;
    }
    if (const auto* platforms = root.get("platforms")) {
        if (platforms->type == json::Type::Array) {
            for (const auto& platform : platforms->array) {
                std::string id = json_string(platform.get("id"));
                if (id.empty()) id = json_string(platform.get("name"));
                if (id == kEsp32Core) return true;
            }
        }
    }
    return false;
}

bool Arduino::ensure_core() {
    std::string error;
    if (core_installed(&error)) {
        log("Ядро esp32:esp32 уже установлено; загрузка не требуется.");
        return true;
    }
    if (!error.empty()) {
        log("Не удалось проверить установленное ядро: " + error, true);
        return false;
    }
    log("Будет установлено ТОЛЬКО ядро esp32:esp32. AVR, SAM, STM32 и другие ядра не будут запрошены.");
    log("Фактический размер и прогресс загрузки показывает arduino-cli; отменить операцию можно кнопкой «Отмена».");
    auto update = cli({L"core", L"update-index"}, 15 * 60 * 1000, true);
    if (!update.started || update.exit_code != 0 || update.cancelled || update.timed_out) {
        log("Не удалось обновить индекс ESP32. Проверьте интернет, прокси и журнал.", true);
        if (!update.error.empty()) log(update.error, true);
        return false;
    }
    // Search is informational: it lets the CLI display the available package
    // metadata, but installation never depends on a parsed size estimate.
    auto search = cli({L"core", L"search", L"esp32", L"--json"}, 90 * 1000, false);
    std::string latest_version;
    if (search.started && search.exit_code == 0) {
        json::Value root;
        if (json::parse(search.stdout_text, root)) {
            if (const auto* platforms = root.get("platforms"); platforms && platforms->type == json::Type::Array) {
                for (const auto& platform : platforms->array) {
                    if (json_string(platform.get("id")) == kEsp32Core)
                        latest_version = json_string(platform.get("latest_version"));
                }
            }
            log("Индекс ESP32 получен. Загрузка будет выполнена только для esp32:esp32.");
        }
    }
    log_core_size_estimate(latest_version);
    auto install = cli({L"core", L"install", L"esp32:esp32"}, 45 * 60 * 1000, true);
    if (!install.started || install.exit_code != 0 || install.cancelled || install.timed_out) {
        log("Установка ядра esp32:esp32 не завершена. Другие ядра не устанавливались.", true);
        if (!install.error.empty()) log(install.error, true);
        return false;
    }
    log("Ядро esp32:esp32 установлено успешно.");
    return true;
}

void Arduino::log_core_size_estimate(const std::string& latest_version) {
    const auto index_path = path_from_utf8(narrow(settings_.data_dir)) / "package_index.json";
    std::ifstream input(index_path, std::ios::binary);
    if (!input) {
        log("Оценочный размер ядра недоступен локально; arduino-cli покажет размер и прогресс загрузки.");
        return;
    }
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    json::Value root;
    if (!json::parse(text, root)) {
        log("Не удалось разобрать package_index.json для оценки размера; размер покажет arduino-cli.");
        return;
    }
    const auto* packages = root.get("packages");
    if (!packages || packages->type != json::Type::Array) return;
    const json::Value* selected_platform = nullptr;
    const json::Value* esp32_package = nullptr;
    for (const auto& package : packages->array) {
        if (json_string(package.get("name")) != "esp32") continue;
        esp32_package = &package;
        const auto* platforms = package.get("platforms");
        if (!platforms || platforms->type != json::Type::Array) continue;
        for (const auto& platform : platforms->array) {
            if (json_string(platform.get("architecture")) != "esp32") continue;
            if (!latest_version.empty()) {
                if (json_string(platform.get("version")) == latest_version) {
                    selected_platform = &platform;
                    break;
                }
            } else if (!selected_platform) selected_platform = &platform;
        }
        if (selected_platform) break;
    }
    if (!selected_platform && esp32_package) {
        const auto* platforms = esp32_package->get("platforms");
        if (platforms && platforms->type == json::Type::Array) {
            for (const auto& platform : platforms->array)
                if (json_string(platform.get("architecture")) == "esp32") { selected_platform = &platform; break; }
        }
    }
    if (!selected_platform || !esp32_package) {
        log("В индексе не найден esp32:esp32; оценить размер нельзя.");
        return;
    }
    unsigned long long total = 0;
    if (const auto* resources = selected_platform->get("resources"); resources) {
        if (const auto* size = resources->get("size"); size) total += static_cast<unsigned long long>(size->as_number(0));
    }
    std::set<std::string> counted_tools;
    if (const auto* dependencies = selected_platform->get("toolsDependencies");
        dependencies && dependencies->type == json::Type::Array) {
        const auto* tools = esp32_package->get("tools");
        for (const auto& dependency : dependencies->array) {
            std::string name = json_string(dependency.get("name"));
            std::string version = json_string(dependency.get("version"));
            std::string packager = json_string(dependency.get("packager"));
            if (name.empty() || !tools || tools->type != json::Type::Array) continue;
            for (const auto& tool : tools->array) {
                if (json_string(tool.get("name")) != name || json_string(tool.get("version")) != version) continue;
                std::string key = packager + "/" + name + "@" + version;
                if (!counted_tools.insert(key).second) continue;
                const auto* systems = tool.get("systems");
                if (!systems || systems->type != json::Type::Array) continue;
                for (const auto& system : systems->array) {
                    std::string host = lower(json_string(system.get("host")) + " " + json_string(system.get("name")));
                    bool windows = host.find("windows") != std::string::npos || host.find("mingw") != std::string::npos;
                    bool x64 = host.find("x86_64") != std::string::npos || host.find("x86-64") != std::string::npos;
                    if (!windows || !x64) continue;
                    if (const auto* size = system.get("size"); size)
                        total += static_cast<unsigned long long>(size->as_number(0));
                }
            }
        }
    }
    if (!total) {
        log("В индексе не найдены размеры Windows toolchain; arduino-cli покажет фактический прогресс.");
        return;
    }
    std::ostringstream message;
    message << std::fixed << std::setprecision(1)
            << "Ориентировочный размер загрузки esp32:esp32 + Windows toolchain: "
            << (static_cast<double>(total) / (1024.0 * 1024.0)) << " MiB (по package_index.json).";
    log(message.str());
}

std::vector<Library> Arduino::installed_libraries(const std::wstring& fqbn) {
    std::vector<Library> result;
    std::vector<std::wstring> args{L"lib", L"list", L"--all", L"--json"};
    if (!fqbn.empty()) {
        args.push_back(L"--fqbn");
        args.push_back(fqbn);
    }
    auto cli_result = cli(args, 90 * 1000, false);
    json::Value root;
    if (!cli_result.started || !json::parse(cli_result.stdout_text, root)) return result;
    const auto* installed = root.get("installed_libraries");
    if (!installed || installed->type != json::Type::Array) return result;
    for (const auto& item : installed->array) {
        const auto* library = item.get("library");
        if (!library) library = &item;
        Library entry;
        entry.name = json_string(library->get("name"));
        entry.version = json_string(library->get("version"));
        std::string directory = json_string(library->get("install_dir"));
        if (!directory.empty()) entry.install_dir = path_from_utf8(directory);
        entry.includes = json_strings(library->get("provides_includes"));
        if (entry.includes.empty()) entry.includes = json_strings(library->get("includes"));
        if (entry.includes.empty() && !entry.install_dir.empty())
            entry.includes = library_file_includes(entry.install_dir);
        if (!entry.name.empty()) result.push_back(std::move(entry));
    }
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
    auto all = search_libraries("provides:" + header, error);
    all.erase(std::remove_if(all.begin(), all.end(), [this](const Candidate& c) { return !compatible(c); }), all.end());
    return all;
}

bool Arduino::install_library(const std::string& specification) {
    if (specification.empty()) return false;
    log("Устанавливаю библиотеку: " + specification);
    auto result = cli({L"lib", L"install", Arduino::widen(specification)}, 30 * 60 * 1000, true);
    if (!result.started || result.exit_code != 0 || result.cancelled || result.timed_out) {
        log("Не удалось установить " + specification + ". Проверьте интернет и журнал.", true);
        if (!result.error.empty()) log(result.error, true);
        return false;
    }
    log("Библиотека " + specification + " установлена.");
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
    log("Обновляю индекс библиотек Arduino (небольшой метаданные-файл).");
    auto result = cli({L"lib", L"update-index"}, 15 * 60 * 1000, true);
    if (!result.started || result.exit_code != 0 || result.cancelled || result.timed_out) {
        log("Не удалось обновить индекс библиотек. Проверьте интернет или прокси.", true);
        return false;
    }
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
            std::string key = sketch::header_key(use.header);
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
            if (!install_library(selected.specification())) return false;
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
    if (result.exit_code == 0 && !result.cancelled && !result.timed_out) log("Компиляция завершена успешно.");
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
