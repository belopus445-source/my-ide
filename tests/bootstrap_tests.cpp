#include "bootstrap.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static void write_file(const fs::path& path, const std::string& text = "test") {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << text;
}

static json::Value read_json(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    json::Value value;
    std::string error;
    assert(json::parse(text, value, &error));
    return value;
}

int main(int argc, char** argv) {
    const fs::path application = argc > 1 ? fs::path(argv[1]) : fs::current_path();
    const fs::path temporary = fs::temp_directory_path() / "esp32studio-bootstrap-tests";
    fs::remove_all(temporary);
    fs::create_directories(temporary);

    arduino::Bootstrap bootstrap(application, temporary, {});
    std::string error;
    assert(bootstrap.prepare("esp32:esp32:esp32", &error));
    assert(error.empty());
    assert(!bootstrap.builtin_index_active());
    assert(bootstrap.selected().core_version == "3.0.7");
    assert(bootstrap.selected().compiler.name == "esp-x32");
    assert(bootstrap.estimated_download_bytes() > 0);

    json::Value index = read_json(temporary / "package_index.json");
    const json::Value* packages = index.get("packages");
    assert(packages && packages->type == json::Type::Array && packages->array.size() == 1);
    assert(packages->array[0].get("name")->string == "esp32");
    const json::Value* platforms = packages->array[0].get("platforms");
    assert(platforms && platforms->array.size() == 1);
    const json::Value* dependencies = platforms->array[0].get("toolsDependencies");
    assert(dependencies && dependencies->array.size() == 5);

    assert(bootstrap.prepare("esp32:esp32:esp32", &error, true));
    assert(bootstrap.builtin_index_active());
    index = read_json(temporary / "package_index.json");
    packages = index.get("packages");
    assert(packages->array.size() == 2);
    assert(packages->array[1].get("name")->string == "builtin");

    // A partial builtin directory is not a valid installation. Match the
    // executable check used by Arduino CLI's builtin ToolRelease.
    write_file(temporary / "packages/builtin/tools/serial-discovery/1.5.2/marker.txt");
    std::vector<std::string> missing_builtin;
    assert(!bootstrap.builtin_tools_installed(missing_builtin));
    assert(missing_builtin.size() == 3);
    write_file(temporary / "packages/builtin/tools/serial-discovery/1.5.2/serial-discovery.exe");
    assert(!bootstrap.builtin_tools_installed(missing_builtin));
    assert(missing_builtin.size() == 2);
    for (const auto& name : missing_builtin)
        assert(name.find("serial-discovery") == std::string::npos);

    assert(bootstrap.prepare("esp32:esp32:esp32", &error, false));
    assert(!bootstrap.builtin_index_active());

    const std::vector<std::string> boards = {
        "esp32", "nodemcu-32s", "esp32wrover", "esp32doit-devkit-v1", "esp32s2",
        "esp32s3", "esp32c3", "esp32c6", "esp32h2"
    };
    for (const auto& board : boards) {
        assert(bootstrap.prepare("esp32:esp32:" + board, &error));
        assert(!bootstrap.selected().compiler.name.empty());
    }
    assert(!bootstrap.prepare("arduino:avr:uno", &error));
    assert(!error.empty());
    assert(!bootstrap.prepare("esp32:esp32:esp32:extra", &error));
    assert(!error.empty());

    // A real core directory is not needed to test path generation. These are
    // temporary marker files, not dummy discovery tools or an installation.
    const fs::path core = temporary / "packages/esp32/hardware/esp32/3.0.7";
    write_file(core / "platform.txt", "name=test\n");
    write_file(core / "boards.txt", "esp32.name=test\n");
    assert(bootstrap.prepare("esp32:esp32:esp32", &error));
    assert(bootstrap.core_installed());
    assert(bootstrap.write_platform_overrides(&error));
    std::ifstream local(core / "platform.local.txt", std::ios::binary);
    const std::string overrides((std::istreambuf_iterator<char>(local)), std::istreambuf_iterator<char>());
    assert(overrides.find("tools.xtensa-esp32-elf-gcc.path={runtime.tools.esp-x32.path}") != std::string::npos);
    assert(overrides.find("runtime.tools.xtensa-esp32-elf-gcc.path") == std::string::npos);

    // Recover from an interrupted managed-block write without duplicating the
    // block or discarding user content before it.
    write_file(core / "platform.local.txt",
               "user.setting=keep\n# BEGIN ESP32 STUDIO MANAGED TOOL PATHS\nbroken");
    assert(bootstrap.write_platform_overrides(&error));
    std::ifstream repaired_input(core / "platform.local.txt", std::ios::binary);
    const std::string repaired((std::istreambuf_iterator<char>(repaired_input)),
                               std::istreambuf_iterator<char>());
    assert(repaired.find("user.setting=keep") != std::string::npos);
    assert(repaired.find("broken") == std::string::npos);
    size_t begin_count = 0;
    for (size_t at = 0; (at = repaired.find("# BEGIN ESP32 STUDIO MANAGED TOOL PATHS", at)) != std::string::npos;
         at += 1) ++begin_count;
    assert(begin_count == 1);

    // Version selection is numeric, not lexicographic.
    const fs::path other = temporary / "version-check/packages/esp32/hardware/esp32";
    write_file(other / "3.0.9/platform.txt");
    write_file(other / "3.0.9/boards.txt");
    write_file(other / "3.0.10/platform.txt");
    write_file(other / "3.0.10/boards.txt");
    arduino::Bootstrap versions(application, temporary / "version-check", {});
    std::string version;
    assert(versions.core_installed(&version));
    assert(version == "3.0.10");

    fs::remove_all(temporary);
    std::cout << "bootstrap tests: OK\n";
    return 0;
}
