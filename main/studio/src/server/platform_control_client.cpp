#include "server/platform_control_client.hpp"
#include "network/auth.hpp"

#include <curl/curl.h>
#include <cstdlib>
#include <limits>
#include <sstream>
#include <utility>

namespace altoria::server {
namespace {
constexpr std::size_t kMaxResponseBytes = 256u * 1024u;
struct ResponseBuffer { std::string body; bool overflow = false; };
size_t appendResponse(char* ptr, size_t size, size_t count, void* userdata) {
    auto* response = static_cast<ResponseBuffer*>(userdata);
    if (!response || (size != 0 && count > (std::numeric_limits<size_t>::max)() / size)) return 0;
    const size_t bytes = size * count;
    if (bytes > kMaxResponseBytes - response->body.size()) { response->overflow = true; return 0; }
    response->body.append(ptr, bytes);
    return bytes;
}
bool curlReady() {
    static const bool initialized = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    return initialized;
}
std::string trimBase(std::string value) {
    while (!value.empty() && value.back() == '/') value.pop_back();
    return value;
}
std::string jsonEscape(const std::string& value) {
    std::string out;
    for (unsigned char ch : value) {
        switch (ch) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: if (ch >= 0x20) out.push_back(static_cast<char>(ch)); break;
        }
    }
    return out;
}
std::string jsonStringField(const std::string& json, const std::string& field) {
    const std::string needle = "\"" + field + "\"";
    const auto key = json.find(needle);
    if (key == std::string::npos) return {};
    auto cursor = json.find(':', key + needle.size());
    if (cursor == std::string::npos) return {};
    ++cursor;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == '\t' || json[cursor] == '\r' || json[cursor] == '\n')) ++cursor;
    if (cursor >= json.size() || json[cursor++] != '"') return {};
    std::string out;
    while (cursor < json.size()) {
        const char ch = json[cursor++];
        if (ch == '"') return out;
        if (ch == '\\') {
            if (cursor >= json.size()) return {};
            const char escaped = json[cursor++];
            switch (escaped) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            default: return {};
            }
        } else if (static_cast<unsigned char>(ch) < 0x20) return {};
        else out.push_back(ch);
    }
    return {};
}
int64_t jsonInt64Field(const std::string& json, const std::string& field) {
    const std::string needle = "\"" + field + "\"";
    const auto key = json.find(needle);
    if (key == std::string::npos) return 0;
    auto cursor = json.find(':', key + needle.size());
    if (cursor == std::string::npos) return 0;
    ++cursor;
    while (cursor < json.size() && (json[cursor] == ' ' || json[cursor] == '\t' || json[cursor] == '\r' || json[cursor] == '\n')) ++cursor;
    if (cursor >= json.size() || (json[cursor] < '0' || json[cursor] > '9')) return 0;
    char* end = nullptr;
    const long long value = std::strtoll(json.c_str() + cursor, &end, 10);
    return end == json.c_str() + cursor ? 0 : static_cast<int64_t>(value);
}
bool jsonOK(const std::string& json) { return json.find("\"ok\":true") != std::string::npos || json.find("\"ok\": true") != std::string::npos; }
} // namespace

PlatformControlClient::PlatformControlClient(std::string apiBase, std::string serviceKey, int64_t gameId,
                                             int64_t gameVersion, std::string advertiseHost, uint16_t port, int maxPlayers,
                                             std::string transport)
    : apiBase_(trimBase(std::move(apiBase))), serviceKey_(std::move(serviceKey)), gameId_(gameId),
      gameVersion_(gameVersion), advertiseHost_(std::move(advertiseHost)), port_(port),
      maxPlayers_(maxPlayers), transport_(std::move(transport)) {}

bool PlatformControlClient::enabled() const { return !serviceKey_.empty() || gameId_ > 0 || !advertiseHost_.empty(); }

bool PlatformControlClient::request(const std::string& method, const std::string& path,
                                    const std::string& body, std::string& response,
                                    long& httpStatus, std::string& error) const {
    std::string securityError;
    if (!altoria::secure_api_base(apiBase_, securityError)) { error = securityError; return false; }
    if (serviceKey_.size() < 32) { error = "ALTORIAPLAY_GAME_SERVER_KEY must contain at least 32 characters"; return false; }
    if (!curlReady()) { error = "could not initialize libcurl"; return false; }
    CURL* curl = curl_easy_init();
    if (!curl) { error = "could not initialize control-plane request"; return false; }
    curl_slist* headers = nullptr;
    const std::string keyHeader = "X-AltoriaPlay-Server-Key: " + serviceKey_;
    headers = curl_slist_append(headers, keyHeader.c_str());
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Accept: application/json");
    ResponseBuffer buffer;
    const std::string url = apiBase_ + path;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    if (method != "GET") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.data());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(body.size()));
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, appendResponse);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AltoriaPlay-GameServer/2.0");
    const CURLcode code = curl_easy_perform(curl);
    bool ok = false;
    if (code == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpStatus);
        response = std::move(buffer.body);
        ok = httpStatus >= 200 && httpStatus < 300 && !buffer.overflow;
        if (!ok) error = buffer.overflow ? "control-plane response exceeded 256 KiB" : "control-plane returned HTTP " + std::to_string(httpStatus) + ": " + response;
    } else {
        error = buffer.overflow ? "control-plane response exceeded 256 KiB" : curl_easy_strerror(code);
    }
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return ok;
}

bool PlatformControlClient::registerServer(std::string& error) {
    if (gameId_ <= 0 || gameVersion_ < 0 || port_ == 0 || advertiseHost_.empty() || maxPlayers_ < 1 || maxPlayers_ > 256 ||
        (transport_ != "tcp" && transport_ != "enet")) {
        error = "invalid dedicated-server matchmaking configuration";
        return false;
    }
    std::ostringstream body;
    body << "{\"game_id\":" << gameId_ << ",\"game_version\":" << gameVersion_
         << ",\"host\":\"" << jsonEscape(advertiseHost_)
         << "\",\"port\":" << port_ << ",\"transport\":\"" << transport_
         << "\",\"max_players\":" << maxPlayers_ << ",\"build_version\":\"2.0\"}";
    std::string response; long status = 0;
    if (!request("POST", "/altoriaplay-service/internal/game-servers/register", body.str(), response, status, error)) return false;
    if (!jsonOK(response)) { error = "platform rejected server registration"; return false; }
    serverId_ = jsonStringField(response, "server_id");
    if (serverId_.size() < 24 || serverId_.size() > 64) { error = "platform returned an invalid server identity"; serverId_.clear(); return false; }
    error.clear();
    return true;
}

bool PlatformControlClient::heartbeat(int playerCount, std::string& error) {
    if (serverId_.empty()) { error = "server is not registered with AltoriaPlay"; return false; }
    const std::string body = "{\"player_count\":" + std::to_string(playerCount) + "}";
    std::string response; long status = 0;
    if (!request("PUT", "/altoriaplay-service/internal/game-servers/" + serverId_ + "/heartbeat", body, response, status, error)) return false;
    if (!jsonOK(response)) { error = "platform rejected server heartbeat"; return false; }
    error.clear();
    return true;
}

bool PlatformControlClient::unregisterServer(std::string& error) {
    if (serverId_.empty()) return true;
    std::string response; long status = 0;
    const bool success = request("DELETE", "/altoriaplay-service/internal/game-servers/" + serverId_, "{}", response, status, error);
    if (success) serverId_.clear();
    return success;
}

bool PlatformControlClient::redeemJoinTicket(const std::string& ticket, int64_t expectedGameId,
                                             int64_t& userId, std::string& error) {
    if (serverId_.empty() || ticket.size() != 64) { error = "invalid join ticket or unregistered server"; return false; }
    const std::string body = "{\"ticket\":\"" + jsonEscape(ticket) + "\"}";
    std::string response; long status = 0;
    if (!request("POST", "/altoriaplay-service/internal/game-servers/" + serverId_ + "/tickets/redeem", body, response, status, error)) return false;
    if (!jsonOK(response)) { error = "platform rejected game access ticket"; return false; }
    const int64_t returnedGameId = jsonInt64Field(response, "game_id");
    userId = jsonInt64Field(response, "user_id");
    if (returnedGameId != expectedGameId || userId <= 0) { error = "game access ticket is not valid for this server"; userId = 0; return false; }
    error.clear();
    return true;
}

} // namespace altoria::server
