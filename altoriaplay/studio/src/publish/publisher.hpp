#pragma once
#include <string>
#include "formats/atpf.hpp"

namespace altoria {

struct PublishConfig {
    std::string api_base = "https://api.rocrafterod.eu.org";
    std::string token;
    int64_t game_id = 0;
};

struct PublishResult {
    bool ok = false;
    int http_status = 0;
    std::string body;
};

PublishResult publish_game(const PublishConfig& cfg, const ATDocument& doc);
PublishResult publish_game_from_file(const PublishConfig& cfg, const std::string& atpf_path);

} // namespace altoria
