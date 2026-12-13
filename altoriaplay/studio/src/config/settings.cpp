#include "config/settings.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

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
    return value.rfind("https://", 0) == 0 ||
           value.rfind("http://localhost", 0) == 0 ||
           value.rfind("http://127.0.0.1", 0) == 0 ||
           value.rfind("http://[::1]", 0) == 0;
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
    std::error_code ec;
    if (executable_path && *executable_path) {
        auto executable = std::filesystem::absolute(executable_path, ec);
        if (!ec) {
            auto value = read_setting(executable.parent_path() / "BaseSettings.xml");
            if (!value.empty()) return value;
        }
    }
    ec.clear();
    auto value = read_setting(std::filesystem::current_path(ec) / "BaseSettings.xml");
    if (!value.empty()) return value;
    return "https://api.rocrafterod.eu.org";
}
}
