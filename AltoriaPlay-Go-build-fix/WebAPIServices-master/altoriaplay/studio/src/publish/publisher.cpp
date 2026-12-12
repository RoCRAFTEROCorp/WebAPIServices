#include "publish/publisher.hpp"
#include <curl/curl.h>
#include <fstream>
#include <sstream>

namespace altoria {

static size_t curl_write(char* ptr, size_t sz, size_t n, void* userdata) {
    auto* s = static_cast<std::string*>(userdata);
    s->append(ptr, sz * n);
    return sz * n;
}

static std::string read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream o; o << f.rdbuf(); return o.str();
}

PublishResult publish_game_from_file(const PublishConfig& cfg, const std::string& atpf_path) {
    PublishResult r;
    CURL* c = curl_easy_init();
    if (!c) return r;
    std::string url = cfg.api_base + "/altoriaplay-service/games/" + std::to_string(cfg.game_id) + "/publish";
    std::string body = read_file(atpf_path);
    struct curl_slist* hdr = nullptr;
    hdr = curl_slist_append(hdr, ("Authorization: Bearer " + cfg.token).c_str());
    hdr = curl_slist_append(hdr, "Content-Type: application/atpf");
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write);
    std::string resp;
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &resp);
    CURLcode rc = curl_easy_perform(c);
    if (rc == CURLE_OK) {
        long code = 0; curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        r.http_status = (int)code;
        r.ok = (code >= 200 && code < 300);
        r.body = resp;
    } else {
        r.body = curl_easy_strerror(rc);
    }
    curl_slist_free_all(hdr);
    curl_easy_cleanup(c);
    return r;
}

PublishResult publish_game(const PublishConfig& cfg, const ATDocument& doc) {
    std::string tmp = "/tmp/altoria-publish.atpf";
    std::string err;
    if (!write_atpf(tmp, doc, err)) return PublishResult{false, 0, err};
    return publish_game_from_file(cfg, tmp);
}

} // namespace altoria
