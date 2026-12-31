// SPDX-License-Identifier: AGPL-3.0-or-later
// The watch remote over real sockets, and what its presses do to the shell.
#include "btvos/core/FocusGrid.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "btvos/media/SpatialAudio.hpp"
#include "btvos/net/WatchRemote.hpp"
#include "btvos/ui/HomeShelf.hpp"
#include "check.hpp"
#include <arpa/inet.h>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

using namespace btvos;
using A = core::InputAction;

namespace {
struct FakeWatch {
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in tv{};
    explicit FakeWatch(uint16_t port) {
        tv.sin_family = AF_INET;
        tv.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        tv.sin_port = htons(port);
    }
    ~FakeWatch() { ::close(fd); }
    void Send(const std::string& d) { CHECK(::sendto(fd, d.data(), d.size(), 0, reinterpret_cast<sockaddr*>(&tv), sizeof(tv)) > 0); }
    std::string Get() {
        pollfd p{fd, POLLIN, 0};
        char buf[256];
        const ssize_t n = ::poll(&p, 1, 500) > 0 ? ::recv(fd, buf, sizeof(buf), 0) : 0;
        return std::string(buf, n > 0 ? static_cast<size_t>(n) : 0);
    }
};

std::optional<net::WatchRemote::Press> Wait(net::WatchRemote& r) {
    for (int i = 0; i < 200; ++i) {
        if (auto p = r.Next()) return p;
        ::usleep(1000);
    }
    return std::nullopt;
}
} // namespace

static void TestFormat() {
    uint32_t n = 0;
    A a = A::Quit;
    CHECK(net::WatchRemote::Parse("REMOTE|7|UP", n, a) && n == 7 && a == A::NavUp);
    CHECK(net::WatchRemote::Parse("REMOTE|4294967295|HELLO", n, a) && a == A::None);
    for (const char* bad : {"", "REMOTE", "REMOTE|", "REMOTE||UP", "REMOTE|0|UP", "REMOTE|7", "REMOTE|7|", "REMOTE|7|up", "REMOTE|7|UPX", "REMOTE|7|QUIT",
                            "REMOTE|4294967296|UP", "REMOTE|-1|UP", "REMOTE|99999999999999999999|UP", "remote|7|UP"}) CHECK(!net::WatchRemote::Parse(bad, n, a));
    CHECK(net::WatchRemote::Format(3, "PLAYING", 75, "A|B\n") == "TV|3|PLAYING|75|A B ");
    std::string accents;
    for (int i = 0; i < 50; ++i) accents += "x\xC3\xA9";
    const std::string f = net::WatchRemote::Format(3, "PLAYING", 400, accents);
    CHECK(f.size() <= 80 && f.find("|100|") != std::string::npos && (static_cast<unsigned char>(f.back()) == 'x' || static_cast<unsigned char>(f.back()) == 0xA9));
    CHECK(net::WatchRemote::IsLocal(0xC0A80101) && net::WatchRemote::IsLocal(0x7F000001) && net::WatchRemote::IsLocal(0xAC1F0001));
    CHECK(!net::WatchRemote::IsLocal(0x08080808) && !net::WatchRemote::IsLocal(0xAC200001));
}

static void TestSockets() {
    net::WatchRemote tv;
    CHECK(!tv.Next() && tv.Start(0) && tv.Port() != 0 && !tv.Next());
    FakeWatch w(tv.Port());
    w.Send("junk");
    w.Send("REMOTE|10|HELLO");
    auto p = Wait(tv);
    CHECK(p && p->new_watch && p->action == A::None);
    if (p) tv.Reply(*p, "IDLE", 50, "");
    CHECK(w.Get() == "TV|10|IDLE|50|");
    w.Send("REMOTE|11|VOLUP");
    p = Wait(tv);
    CHECK(p && !p->new_watch && p->action == A::VolumeUp);
    w.Send("REMOTE|11|VOLUP"); // the answer was lost, so the watch asks again
    p = Wait(tv);
    CHECK(p && p->action == A::None && p->number == 11);
    net::WatchRemote second;
    CHECK(!second.Start(tv.Port()) && !second.Problem().empty());
}

static void TestShell() {
    core::FocusGrid grid;
    media::SpatialAudio audio;
    media::MediaEngine media{audio.Bus()};
    ui::HomeShelf home{grid, media, audio};
    core::TvSettings cfg;
    CHECK(!cfg.watch_remote); // off unless asked for
    home.ApplyConfig(cfg);
    CHECK(!home.RemoteRunning());
    home.ServeRemote();
    CHECK(!home.RemoteRunning());

    cfg.watch_remote = true;
    home.ApplyConfig(cfg);
    home.ServeRemote();
    CHECK(home.RemoteRunning());
    FakeWatch w(net::kWatchRemotePort);
    const auto press = [&](const std::string& d) {
        w.Send(d);
        for (int i = 0; i < 20; ++i) {
            ::usleep(1000);
            home.ServeRemote();
        }
        return w.Get();
    };
    CHECK(press("REMOTE|1|HELLO") == "TV|1|IDLE|75|");
    CHECK(press("REMOTE|2|VOLDOWN") == "TV|2|IDLE|70|");
    CHECK(press("REMOTE|2|VOLDOWN") == "TV|2|IDLE|70|"); // a repeat changes nothing
    press("REMOTE|3|MENU");
    CHECK(home.ControlCenterOpen());
    press("REMOTE|4|BACK");
    CHECK(!home.ControlCenterOpen());
    press("REMOTE|5|BACK"); // nothing to go back from: the shell stays
    CHECK(!home.ShutdownRequested());
    cfg.watch_remote = false;
    home.ApplyConfig(cfg);
    home.ServeRemote();
    CHECK(!home.RemoteRunning());
}

int main() {
    TestFormat();
    TestSockets();
    TestShell();
    return Finish();
}
