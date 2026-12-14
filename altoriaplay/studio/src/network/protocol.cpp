#include "network/protocol.hpp"

#include <cstring>

namespace altoria::netproto {
namespace {
constexpr char kMagic[] = {'A', 'T', 'N', '2'};
void write_u32(char* out, uint32_t value) {
    out[0] = static_cast<char>((value >> 24) & 0xff);
    out[1] = static_cast<char>((value >> 16) & 0xff);
    out[2] = static_cast<char>((value >> 8) & 0xff);
    out[3] = static_cast<char>(value & 0xff);
}
uint32_t read_u32(const char* in) {
    return (uint32_t(static_cast<uint8_t>(in[0])) << 24) |
           (uint32_t(static_cast<uint8_t>(in[1])) << 16) |
           (uint32_t(static_cast<uint8_t>(in[2])) << 8) |
            uint32_t(static_cast<uint8_t>(in[3]));
}
}

bool encode(const std::string& payload, NetworkChannel channel, bool reliable,
            uint32_t sequence, std::string& packet) {
    const auto channelValue = static_cast<uint8_t>(channel);
    // Sequence zero is reserved for legacy (unframed) packets. Reject it in
    // protocol v2 so receivers can apply replay/ordering checks consistently.
    if (sequence == 0 || payload.size() > kMaxPayloadBytes ||
        channelValue >= static_cast<uint8_t>(NetworkChannel::Count))
        return false;
    packet.resize(kHeaderSize + payload.size());
    std::memcpy(packet.data(), kMagic, sizeof(kMagic));
    packet[4] = static_cast<char>(kProtocolMajor);
    packet[5] = static_cast<char>(channelValue);
    packet[6] = static_cast<char>(reliable ? 0x01 : 0x00);
    packet[7] = 0;
    write_u32(packet.data() + 8, sequence);
    write_u32(packet.data() + 12, static_cast<uint32_t>(payload.size()));
    if (!payload.empty()) std::memcpy(packet.data() + kHeaderSize, payload.data(), payload.size());
    return true;
}

bool decode(const std::string& packet, std::string& payload, NetworkChannel& channel,
            bool& reliable, uint32_t& sequence, bool acceptLegacy) {
    if (packet.size() < sizeof(kMagic) || std::memcmp(packet.data(), kMagic, sizeof(kMagic)) != 0) {
        if (!acceptLegacy || packet.size() > kMaxPayloadBytes) return false;
        payload = packet;
        channel = NetworkChannel::Control;
        reliable = true;
        sequence = 0;
        return true;
    }
    if (packet.size() < kHeaderSize || static_cast<uint8_t>(packet[4]) != kProtocolMajor)
        return false;
    const uint8_t channelValue = static_cast<uint8_t>(packet[5]);
    const uint8_t flags = static_cast<uint8_t>(packet[6]);
    if (channelValue >= static_cast<uint8_t>(NetworkChannel::Count) || (flags & ~0x01u) != 0 || packet[7] != 0)
        return false;
    const uint32_t sequenceValue = read_u32(packet.data() + 8);
    const uint32_t payloadSize = read_u32(packet.data() + 12);
    if (sequenceValue == 0 || payloadSize > kMaxPayloadBytes ||
        packet.size() != kHeaderSize + payloadSize)
        return false;
    channel = static_cast<NetworkChannel>(channelValue);
    reliable = (flags & 0x01u) != 0;
    sequence = sequenceValue;
    payload.assign(packet.data() + kHeaderSize, payloadSize);
    return true;
}

} // namespace altoria::netproto
