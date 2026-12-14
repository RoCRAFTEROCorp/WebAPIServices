#pragma once

#include "network/network.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace altoria::netproto {

constexpr std::size_t kHeaderSize = 16;
constexpr std::size_t kMaxPayloadBytes = 16u * 1024u * 1024u;
constexpr uint8_t kProtocolMajor = 2;

// Wire envelope (network byte order): magic[4], major, channel, flags,
// reserved, sequence[4], payload_length[4], payload bytes.
bool encode(const std::string& payload, NetworkChannel channel, bool reliable,
            uint32_t sequence, std::string& packet);
bool decode(const std::string& packet, std::string& payload,
            NetworkChannel& channel, bool& reliable, uint32_t& sequence,
            bool accept_legacy = true);

} // namespace altoria::netproto
