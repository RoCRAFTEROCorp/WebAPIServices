#include "network/protocol.hpp"
#include "network/network.hpp"
#include "engine/character.hpp"

#include <cmath>
#include <iostream>
#include <string>

namespace {
void check(bool condition, const char* message, bool& ok) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ok = false; }
}
}

int main() {
    bool ok = true;
    check(altoria::kMaxTcpPeers == 256,
          "TCP peer capacity matches the platform matchmaking maximum", ok);
    auto tcpClient = altoria::create_network_client("tcp");
    check(tcpClient && std::string(tcpClient->backend_name()) == "TCP",
          "matchmaking can select TCP explicitly", ok);
#ifdef ALTORIA_HAS_ENET
    auto enetClient = altoria::create_network_client("enet");
    check(enetClient && std::string(enetClient->backend_name()) == "ENet",
          "matchmaking can select ENet explicitly", ok);
#else
    check(!altoria::create_network_client("enet"),
          "ENet selection fails clearly when ENet is not compiled", ok);
#endif
    std::string encoded;
    const std::string payload = "{\"type\":\"input\",\"seq\":7}";
    check(altoria::netproto::encode(payload, altoria::NetworkChannel::Input, false, 42, encoded),
          "encode transport packet", ok);
    check(encoded.size() == altoria::netproto::kHeaderSize + payload.size(), "header size is stable", ok);

    std::string decoded;
    altoria::NetworkChannel channel = altoria::NetworkChannel::Control;
    bool reliable = true;
    uint32_t sequence = 0;
    check(altoria::netproto::decode(encoded, decoded, channel, reliable, sequence, false),
          "decode transport packet", ok);
    check(decoded == payload && channel == altoria::NetworkChannel::Input && !reliable && sequence == 42,
          "decoded fields match", ok);

    std::string bad = encoded;
    bad[4] = 9;
    check(!altoria::netproto::decode(bad, decoded, channel, reliable, sequence, false),
          "reject unsupported protocol major", ok);
    bad = encoded;
    bad[5] = 99;
    check(!altoria::netproto::decode(bad, decoded, channel, reliable, sequence, false),
          "reject out-of-range channel", ok);
    bad = encoded.substr(0, encoded.size() - 1);
    check(!altoria::netproto::decode(bad, decoded, channel, reliable, sequence, false),
          "reject truncated payload", ok);
    check(!altoria::netproto::encode(std::string(altoria::netproto::kMaxPayloadBytes + 1, 'x'),
                                     altoria::NetworkChannel::Control, true, 1, encoded),
          "reject oversized payload", ok);
    check(!altoria::netproto::encode("x", altoria::NetworkChannel::Control, true, 0, encoded),
          "reject reserved zero sequence", ok);
    std::string zeroSequence;
    check(altoria::netproto::encode("x", altoria::NetworkChannel::Control, true, 1, zeroSequence),
          "prepare packet for zero-sequence validation", ok);
    zeroSequence[8] = zeroSequence[9] = zeroSequence[10] = zeroSequence[11] = 0;
    check(!altoria::netproto::decode(zeroSequence, decoded, channel, reliable, sequence, false),
          "reject protocol v2 packet with zero sequence", ok);

    altoria::engine::CharacterController character;
    character.respawn(0, 0, 0);
    altoria::engine::CharacterInput move;
    move.move_z = 1.0f;
    for (int i = 0; i < 60; ++i) character.step(1.0f / 60.0f, move, 0.0f);
    check(character.motion().z > 5.0f, "character accelerates and moves", ok);
    move = {};
    move.jump = true;
    character.step(1.0f / 60.0f, move, 0.0f);
    check(character.motion().y > 0.0f && !character.motion().grounded,
          "jump starts from grounded state", ok);
    move = {};
    move.move_x = 1.0f;
    move.camera_yaw = 1.57079632679f;
    character.step(1.0f / 60.0f, move, 0.0f);
    check(std::isfinite(character.motion().x) && std::isfinite(character.motion().z),
          "camera-relative movement remains finite", ok);

    if (!ok) return 1;
    std::cout << "Protocol v2 and character controller checks passed.\n";
    return 0;
}
