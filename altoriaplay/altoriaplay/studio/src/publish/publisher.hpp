#pragma once
#include <string>
#include "formats/atpf.hpp"

namespace altoria {

struct PublishConfig {
    std::string api_base = "https://api.rocrafterod.eu.org";
    std::string token;
    int64_t game_id = 0;
    long connect_timeout_seconds = 10;
    long request_timeout_seconds = 180;
    uint64_t max_upload_bytes = 100ULL * 1024ULL * 1024ULL;
};

struct PublishResult {
    bool ok = false;
    int http_status = 0;
    std::string body;
};

PublishResult publish_game(const PublishConfig& cfg, const ATDocument& doc);
PublishResult publish_game_from_file(const PublishConfig& cfg, const std::string& atpf_path);
// Reconcile a timed-out upload using the owner-only publish status endpoint.
PublishResult get_game_publish_status(const PublishConfig& cfg);

} // namespace altoria
