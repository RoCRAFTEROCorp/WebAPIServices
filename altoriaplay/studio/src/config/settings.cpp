#include "config/settings.hpp"
#include "network/auth.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace altoria {
namespace {
std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}
std::string decode_xml(std::string value) {
    const std::pair<const char*, const char*> entities[] = {
        {"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}
    };
    for (const auto& entity : entities) {
        size_t pos = 0;
        while ((pos = value.find(entity.first, pos)) != std::string::npos) {
            value.replace(pos, std::char_traits<char>::length(entity.first), entity.second);
            pos += std::char_traits<char>::length(entity.second);
        }
    }
    return value;
}
bool valid_url(const std::string& value) {
    std::string error;
    return secure_api_base(value, error);
}
std::filesystem::path executable_directory(const char* executable_path) {
#ifdef _WIN32
    // argv[0] may be relative (or contain no directory) when launched via PATH.
    // Ask Windows for the actual module path so the XML is found beside the EXE.
    std::wstring module_path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, module_path.data(),
                                             static_cast<DWORD>(module_path.size()));
    if (length > 0 && length < module_path.size()) {
        module_path.resize(length);
        return std::filesystem::path(module_path).parent_path();
    }
#endif
    std::error_code ec;
    if (executable_path && *executable_path) {
        const auto executable = std::filesystem::absolute(executable_path, ec);
        if (!ec) return executable.parent_path();
    }
    return {};
}
std::string read_setting(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    const std::string xml((std::istreambuf_iterator<char>(file)), {});
    const std::string open = "<ApiBaseUrl>";
    const std::string close = "</ApiBaseUrl>";
    const auto begin = xml.find(open);
    if (begin == std::string::npos) return {};
    const auto end = xml.find(close, begin + open.size());
    if (end == std::string::npos) return {};
    auto value = trim(decode_xml(xml.substr(begin + open.size(), end - begin - open.size())));
    while (!value.empty() && value.back() == '/') value.pop_back();
    return valid_url(value) ? value : std::string{};
}
}
std::string load_api_base_url(const char* executable_path) {
    const auto executable_dir = executable_directory(executable_path);
    if (!executable_dir.empty()) {
        auto value = read_setting(executable_dir / "BaseSettings.xml");
        if (!value.empty()) return value;
    }

    std::error_code ec;
    const auto working_dir = std::filesystem::current_path(ec);
    if (!ec) {
        auto value = read_setting(working_dir / "BaseSettings.xml");
        if (!value.empty()) return value;
    }
    return "https://api.rocrafterod.eu.org";
}
}
