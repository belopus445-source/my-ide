#pragma once

#include <string>
#include <vector>

namespace boards {

struct Board {
    const char* fqbn;
    const char* name_ru;
};

inline const std::vector<Board>& curated() {
    static const std::vector<Board> value = {
        {"esp32:esp32:esp32", "ESP32 Dev Module (основная)"},
        {"esp32:esp32:esp32s3", "ESP32-S3 DevKit / Dev Module"},
        {"esp32:esp32:esp32c3", "ESP32-C3 Dev Module"},
        {"esp32:esp32:esp32c6", "ESP32-C6 Dev Module"},
        {"esp32:esp32:esp32h2", "ESP32-H2 Dev Module"},
        {"esp32:esp32:nodemcu-32s", "NodeMCU-32S"},
        {"esp32:esp32:esp32wrover", "ESP32 WROVER"},
        {"esp32:esp32:esp32doit-devkit-v1", "DOIT ESP32 DevKit v1"},
        {"esp32:esp32:esp32s2", "ESP32-S2"},
    };
    return value;
}

inline std::vector<std::wstring> fqbn_list() {
    std::vector<std::wstring> result;
    for (const auto& board : curated()) {
        std::wstring wide;
        for (const char* p = board.fqbn; *p; ++p) wide.push_back(static_cast<unsigned char>(*p));
        result.push_back(std::move(wide));
    }
    return result;
}

} // namespace boards
