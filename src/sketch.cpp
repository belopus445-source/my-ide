#include "sketch.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>
#include <system_error>

namespace sketch {
namespace {

std::string lower(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return result;
}

std::string trim(std::string_view value) {
    size_t first = 0, last = value.size();
    while (first < last && std::isspace(static_cast<unsigned char>(value[first]))) ++first;
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1]))) --last;
    return std::string(value.substr(first, last - first));
}

bool source_file(const std::filesystem::path& path) {
    auto ext = lower(path.extension().string());
    return ext == ".ino" || ext == ".h" || ext == ".hh" || ext == ".hpp" ||
           ext == ".c" || ext == ".cc" || ext == ".cpp" || ext == ".cxx";
}

bool skipped_directory(const std::filesystem::path& path) {
    auto name = lower(path.filename().string());
    return name == ".git" || name == "build" || name == ".pio" || name == ".cache" ||
           (!name.empty() && name[0] == '.');
}

std::string without_comments(const std::string& line, bool& in_block_comment) {
    std::string code;
    bool in_string = false;
    char quote_char = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        char next = i + 1 < line.size() ? line[i + 1] : 0;
        if (in_block_comment) {
            if (c == '*' && next == '/') {
                in_block_comment = false;
                ++i;
            }
            continue;
        }
        if (in_string) {
            code.push_back(c);
            if (c == '\\' && i + 1 < line.size()) code.push_back(line[++i]);
            else if (c == quote_char) in_string = false;
            continue;
        }
        if (c == '/' && next == '/') break;
        if (c == '/' && next == '*') {
            in_block_comment = true;
            ++i;
            continue;
        }
        if (c == '"' || c == '\'') {
            in_string = true;
            quote_char = c;
        }
        code.push_back(c);
    }
    return code;
}

void parse_library_directive(const std::string& line, std::string& pending_name,
                             std::string& pending_version, Scan& scan) {
    std::string lower_line = lower(line);
    size_t position = lower_line.find("lib:");
    if (position == std::string::npos) return;
    std::string spec = trim(line.substr(position + 4));
    // Remove a closing block comment, if present.
    size_t end_comment = spec.find("*/");
    if (end_comment != std::string::npos) spec = trim(spec.substr(0, end_comment));
    if (spec.empty()) return;
    std::string name = spec, version;
    size_t at = spec.rfind('@');
    if (at != std::string::npos && at > 0 && at + 1 < spec.size()) {
        name = trim(spec.substr(0, at));
        version = trim(spec.substr(at + 1));
    }
    if (name.empty()) return;
    scan.library_versions[normalize(name)] = version;
    pending_name = name;
    pending_version = version;
}

} // namespace

std::string normalize(std::string_view value) {
    std::string result;
    result.reserve(value.size());
    bool previous_separator = false;
    for (unsigned char c : value) {
        if (std::isalnum(c)) {
            result.push_back(static_cast<char>(std::tolower(c)));
            previous_separator = false;
        } else if (!result.empty() && !previous_separator) {
            result.push_back('-');
            previous_separator = true;
        }
    }
    while (!result.empty() && result.back() == '-') result.pop_back();
    return result;
}

std::string header_key(std::string_view header) {
    std::string value = lower(header);
    std::replace(value.begin(), value.end(), '\\', '/');
    size_t slash = value.rfind('/');
    if (slash != std::string::npos) value = value.substr(slash + 1);
    return value;
}

Scan scan(const std::filesystem::path& sketch_directory, std::string* error) {
    Scan result;
    if (error) error->clear();
    std::error_code ec;
    if (!std::filesystem::is_directory(sketch_directory, ec)) {
        if (error) *error = "Папка скетча не существует";
        return result;
    }
    std::vector<std::filesystem::path> files;
    std::filesystem::recursive_directory_iterator it(
        sketch_directory, std::filesystem::directory_options::skip_permission_denied, ec), end;
    if (ec) {
        if (error) *error = "Не удалось обойти папку скетча: " + ec.message();
        return result;
    }
    for (; it != end; it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        if (it->is_directory(ec)) {
            if (skipped_directory(it->path())) it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && source_file(it->path())) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    const std::regex include_pattern(R"(^\s*#\s*include\s*[<\"]([^>\"]+)[>\"])");
    for (const auto& file : files) {
        std::ifstream input(file, std::ios::binary);
        if (!input) continue;
        std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        if (contents.size() >= 3 && static_cast<unsigned char>(contents[0]) == 0xef &&
            static_cast<unsigned char>(contents[1]) == 0xbb && static_cast<unsigned char>(contents[2]) == 0xbf)
            contents.erase(0, 3);
        std::istringstream lines(contents);
        std::string line;
        bool in_block_comment = false;
        int line_number = 0;
        std::string pending_name, pending_version;
        while (std::getline(lines, line)) {
            ++line_number;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            parse_library_directive(line, pending_name, pending_version, result);
            std::string code = without_comments(line, in_block_comment);
            std::smatch match;
            if (std::regex_search(code, match, include_pattern)) {
                IncludeUse use;
                use.header = match[1].str();
                use.file = file;
                use.line = line_number;
                use.requested_library = pending_name;
                use.requested_version = pending_version;
                result.includes.push_back(std::move(use));
                pending_name.clear();
                pending_version.clear();
            }
        }
    }
    return result;
}

} // namespace sketch
