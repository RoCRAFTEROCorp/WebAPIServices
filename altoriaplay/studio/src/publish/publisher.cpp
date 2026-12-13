#include "publish/publisher.hpp"
#include "network/auth.hpp"

#include <curl/curl.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <chrono>
#include <thread>
#include <functional>
#include <utility>
#include <limits>

namespace altoria {
namespace {
constexpr size_t kMaxResponseBytes = 1024 * 1024;

struct ResponseBuffer {
    std::string body;
    bool overflow = false;
};

static size_t curl_write(char* ptr, size_t sz, size_t n, void* userdata) {
    auto* response = static_cast<ResponseBuffer*>(userdata);
    if (!response || (sz != 0 && n > (std::numeric_limits<size_t>::max)() / sz)) return 0;
    const size_t bytes = sz * n;
    if (bytes > kMaxResponseBytes - response->body.size()) {
        response->overflow = true;
        return 0;
    }
    response->body.append(ptr, bytes);
    return bytes;
}

static bool curl_ready() {
    static const bool initialized = [] { return curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK; }();
    return initialized;
}

static std::string read_file(const std::string& path, std::string& error, uint64_t max_bytes) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) { error = "cannot inspect ATPF file: " + ec.message(); return {}; }
    if (size == 0) { error = "ATPF file is empty"; return {}; }
    if (size > max_bytes) { error = "ATPF file exceeds configured upload limit"; return {}; }
    std::ifstream file(path, std::ios::binary);
    if (!file) { error = "cannot open ATPF file"; return {}; }
    std::string body(static_cast<size_t>(size), '\0');
    file.read(body.data(), static_cast<std::streamsize>(body.size()));
    if (!file || static_cast<size_t>(file.gcount()) != body.size()) {
        error = "could not read complete ATPF file";
        return {};
    }
    return body;
}
} // namespace

PublishResult publish_game_from_file(const PublishConfig& cfg, const std::string& atpf_path) {
    PublishResult result;
    if (cfg.token.empty()) { result.body = "missing authentication token"; return result; }
    if (cfg.game_id <= 0) { result.body = "invalid game id"; return result; }
    if (cfg.api_base.empty()) { result.body = "missing API base URL"; return result; }
    std::string security_error; if (!secure_api_base(cfg.api_base, security_error)) { result.body = security_error; return result; }
    std::string file_error;
    const uint64_t max_bytes = cfg.max_upload_bytes ? cfg.max_upload_bytes : 100ULL * 1024ULL * 1024ULL;
    std::string body = read_file(atpf_path, file_error, max_bytes);
    if (!file_error.empty()) { result.body = file_error; return result; }
    if (!curl_ready()) { result.body = "could not initialize libcurl"; return result; }

    std::string base = cfg.api_base;
    while (!base.empty() && base.back() == '/') base.pop_back();
    const std::string url = base + "/altoriaplay-service/games/" +
        std::to_string(cfg.game_id) + "/publish";

    CURL* curl = curl_easy_init();
    if (!curl) { result.body = "could not initialize publish request"; return result; }
    curl_slist* headers = nullptr;
    const std::string authorization = "Authorization: Bearer " + cfg.token;
    headers = curl_slist_append(headers, authorization.c_str());
    headers = curl_slist_append(headers, "Content-Type: application/atpf");
    headers = curl_slist_append(headers, "Accept: application/json");
    ResponseBuffer response;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, cfg.connect_timeout_seconds > 0 ? cfg.connect_timeout_seconds : 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, cfg.request_timeout_seconds > 0 ? cfg.request_timeout_seconds : 180L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AltoriaPlay-Studio/1.0");

    const CURLcode code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        result.http_status = static_cast<int>(status);
        result.ok = status >= 200 && status < 300;
        result.body = std::move(response.body);
    } else {
        result.body = response.overflow ? "publish response exceeded 1 MiB" : curl_easy_strerror(code);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return result;
}

PublishResult get_game_publish_status(const PublishConfig& cfg) {
    PublishResult result;
    if (cfg.token.empty() || cfg.game_id <= 0 || cfg.api_base.empty()) {
        result.body = "missing API base URL, authentication token, or valid game id";
        return result;
    }
    std::string security_error;
    if (!secure_api_base(cfg.api_base, security_error)) { result.body = security_error; return result; }
    if (!curl_ready()) { result.body = "could not initialize libcurl"; return result; }
    std::string base = cfg.api_base;
    while (!base.empty() && base.back() == '/') base.pop_back();
    const std::string url = base + "/altoriaplay-service/games/" +
        std::to_string(cfg.game_id) + "/publish/status";
    CURL* curl = curl_easy_init();
    if (!curl) { result.body = "could not initialize status request"; return result; }
    curl_slist* headers = nullptr;
    const std::string authorization = "Authorization: Bearer " + cfg.token;
    headers = curl_slist_append(headers, authorization.c_str());
    headers = curl_slist_append(headers, "Accept: application/json");
    ResponseBuffer response;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, cfg.connect_timeout_seconds > 0 ? cfg.connect_timeout_seconds : 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, cfg.request_timeout_seconds > 0 ? cfg.request_timeout_seconds : 180L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AltoriaPlay-Studio/1.0");
    const CURLcode code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        result.http_status = static_cast<int>(status);
        result.ok = status >= 200 && status < 300;
        result.body = std::move(response.body);
    } else {
        result.body = response.overflow ? "publish status response exceeded 1 MiB" : curl_easy_strerror(code);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return result;
}

PublishResult publish_game(const PublishConfig& cfg, const ATDocument& doc) {
    PublishResult result;
    std::error_code ec;
    auto directory = std::filesystem::temp_directory_path(ec);
    if (ec) { result.body = "cannot locate temporary directory: " + ec.message(); return result; }
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto thread_hash = std::hash<std::thread::id>{}(std::this_thread::get_id());
    const auto temp = directory / ("altoria-publish-" + std::to_string(nonce) + "-" +
                                   std::to_string(thread_hash) + ".atpf");
    const std::string path = temp.string();
    std::string error;
    if (!write_atpf(path, doc, error)) {
        std::filesystem::remove(temp, ec);
        result.body = error.empty() ? "could not serialize ATPF document" : error;
        return result;
    }
    result = publish_game_from_file(cfg, path);
    std::filesystem::remove(temp, ec);
    return result;
}

} // namespace altoria
