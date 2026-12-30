#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sketch {

struct IncludeUse {
    std::string header;
    std::filesystem::path file;
    int line = 0;
    std::string requested_library;
    std::string requested_version;
};

struct Scan {
    std::vector<IncludeUse> includes;
    // Explicit versions from // lib: Name@version comments, keyed by a
    // case-insensitive normalized library name.
    std::map<std::string, std::string> library_versions;
};

std::string normalize(std::string_view value);
std::string header_key(std::string_view header);
Scan scan(const std::filesystem::path& sketch_directory, std::string* error = nullptr);

} // namespace sketch
