#pragma once

#include <cstdint>
#include <string>

namespace altoria::server {

// Server-to-platform control-plane client. Its shared secret is only used by
// the dedicated server process and is never sent to Player clients.
class PlatformControlClient {
public:
    PlatformControlClient(std::string apiBase, std::string serviceKey, int64_t gameId,
                          int64_t gameVersion, std::string advertiseHost, uint16_t port, int maxPlayers,
                          std::string transport);

    bool enabled() const;
    bool registerServer(std::string& error);
    bool heartbeat(int playerCount, std::string& error);
    bool unregisterServer(std::string& error);
    bool redeemJoinTicket(const std::string& ticket, int64_t expectedGameId,
                          int64_t& userId, std::string& error);
    const std::string& serverId() const { return serverId_; }

private:
    bool request(const std::string& method, const std::string& path,
                 const std::string& body, std::string& response,
                 long& httpStatus, std::string& error) const;

    std::string apiBase_;
    std::string serviceKey_;
    int64_t gameId_ = 0;
    int64_t gameVersion_ = 0;
    std::string advertiseHost_;
    uint16_t port_ = 0;
    int maxPlayers_ = 0;
    std::string transport_;
    std::string serverId_;
};

} // namespace altoria::server
