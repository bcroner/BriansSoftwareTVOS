// SPDX-License-Identifier: AGPL-3.0-or-later
// Plays the part of a surround receiver against the shell's own sender.
#include "btvos/media/SpatialAudio.hpp"
#include "check.hpp"
#include <arpa/inet.h>
#include <chrono>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace btvos::media;
constexpr uint16_t kPort = 29140;

static int Bound(const char* ip, uint16_t port) {
    const int s = ::socket(AF_INET, SOCK_DGRAM, 0);
    int on = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    ::inet_pton(AF_INET, ip, &a.sin_addr);
    CHECK(::bind(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0);
    timeval tv{0, 300000};
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return s;
}

static void Announce(const char* from, const char* name) {
    const int s = Bound(from, 0);
    ZoneHeartbeatPacket hb{};
    std::strcpy(hb.zone_name, name);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(kPort + 1);
    ::inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
    ::sendto(s, &hb, sizeof(hb), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    ::close(s);
}

static int CountControls(int sock) {
    int n = 0;
    unsigned char buf[65536];
    uint32_t magic;
    while (::recv(sock, buf, sizeof(buf), 0) > 0) {
        std::memcpy(&magic, buf, sizeof(magic));
        n += magic == kZoneControlMagic;
    }
    return n;
}

int main() {
    const int receiver = Bound("0.0.0.0", kPort);
    SpatialAudio audio;
    audio.BindWirelessSurroundTarget("127.0.0.1", kPort);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    CHECK(CountControls(receiver) == 0); // and nothing is streamed while nothing plays
    CHECK(audio.PacketsSent() == 0);

#ifdef __linux__ // elsewhere the machine answers only to 127.0.0.1
    Announce("127.0.0.1", "Living Room"); // one receiver, heard on two routes
    Announce("127.0.0.2", "Living Room");
    Announce("127.0.0.3", "Den");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto zones = audio.GetDiscoveredZones();
    CHECK(zones.size() == 2);
    CHECK(!zones.empty() && zones[0].name == "LIVING_ROOM" && zones[0].ip == "127.0.0.1");
    audio.SendZoneControl("LIVING_ROOM", kCmdToggleMute);
    CHECK(CountControls(receiver) == 1);
    audio.SendZoneControl("ALL", kCmdToggleMute);
    CHECK(CountControls(receiver) == 2);
#endif

    audio.StartSpeakerSweep();
    unsigned char buf[65536];
    const ssize_t n = ::recv(receiver, buf, sizeof(buf), 0);
    CHECK(n == static_cast<ssize_t>(sizeof(UdpPcmPacketHeader) + kFramesPerPacket * kNumChannels * sizeof(float)));
    // Exactly real time: 2000 packets a second.
    const auto before = audio.PacketsSent();
    std::this_thread::sleep_for(std::chrono::seconds(2));
    CHECK_NEAR(static_cast<double>(audio.PacketsSent() - before), 4000.0, 120.0);
    ::close(receiver);
    return Finish();
}
