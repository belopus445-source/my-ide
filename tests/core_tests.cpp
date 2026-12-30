#include "json.h"
#include "sketch.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    json::Value root;
    std::string error;
    const std::string input = R"({"platforms":[{"id":"esp32:esp32"}],"text":"\u041f\u0440\u0438\u0432\u0435\u0442","array":[true,null,-1.25e2]})";
    assert(json::parse(input, root, &error));
    assert(root.get("platforms")->array.at(0).get("id")->string == "esp32:esp32");
    assert(root.get("text")->string == "Привет");
    assert(root.get("array")->array.at(2).number == -125.0);
    json::Value roundtrip;
    assert(json::parse(json::stringify(root), roundtrip, &error));
    assert(roundtrip.get("text")->string == "Привет");
    assert(!json::parse("{bad", root, &error));

    const auto directory = std::filesystem::temp_directory_path() / "esp32studio-core-tests";
    std::filesystem::remove_all(directory);
    std::filesystem::create_directories(directory / "src");
    {
        std::ofstream file(directory / "Blink.ino");
        file << "#include <Arduino.h>\n"
                "// lib: DHT sensor library@1.4.4\n"
                "#include <DHT.h>\n"
                "// #include <Ignored.h>\n"
                "/* #include <AlsoIgnored.h> */\n";
    }
    {
        std::ofstream file(directory / "src" / "json.cpp");
        file << "#include \"ArduinoJson.h\"\n";
    }
    auto scan = sketch::scan(directory);
    assert(scan.includes.size() == 3);
    assert(scan.includes[0].header == "Arduino.h");
    assert(scan.includes[1].header == "DHT.h");
    assert(scan.includes[1].requested_version == "1.4.4");
    assert(scan.includes[2].header == "ArduinoJson.h");
    assert(scan.library_versions.at(sketch::normalize("DHT sensor library")) == "1.4.4");
    assert(sketch::normalize("AsyncTCP") == sketch::normalize("Async TCP"));
    std::filesystem::remove_all(directory);
    std::cout << "core tests: OK\n";
    return 0;
}
