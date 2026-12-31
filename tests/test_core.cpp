// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/core/ConfigStore.hpp"
#include "btvos/core/EvdevTranslator.hpp"
#include "btvos/core/FocusGrid.hpp"
#include "btvos/core/Json.hpp"
#include "btvos/core/Library.hpp"
#include "btvos/net/Catalog.hpp"
#include "btvos/net/HttpClient.hpp"
#include "btvos/ui/FontRenderer.hpp"
#include "check.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef __linux__
#include <linux/input.h>
#endif

using namespace btvos;

static void TestJson() {
    const auto j = core::Json::Parse(R"({"a":[1,-2.5e1,true,null],"s":"x\"}{\n\u00e9\ud83d\ude00","o":{"k":"v"}})");
    CHECK(j.has_value());
    CHECK((*j)["a"].Items().size() == 4 && (*j)["a"].Items()[1].Num() == -25.0 && (*j)["a"].Items()[2].Bool());
    CHECK((*j)["s"].Str() == "x\"}{\n\xC3\xA9\xF0\x9F\x98\x80");
    CHECK((*j)["o"]["k"].Str() == "v" && (*j)["missing"]["deeper"].Str().empty() && (*j)["a"].Str().empty());
    for (const char* bad : {"", "{", "[1,]", "{\"a\":}", "\"\\ud800\"", "nul", "[1] x", "\"open", "--1", "{\"a\" 1}"}) CHECK(!core::Json::Parse(bad));
    CHECK(!core::Json::Parse(std::string(100000, '['))); // must not run out of stack
}

static void TestHttp() {
    net::Url u;
    CHECK(net::ParseHttpUrl("http://tv.local:8400/a?b=1", u) && u.host == "tv.local" && u.port == 8400 && u.path == "/a?b=1");
    CHECK(net::ParseHttpUrl("http://10.0.0.2", u) && u.port == 80 && u.path == "/");
    for (const char* bad : {"https://x", "http://", "http://h:0", "http://h:99999", "http://h:8x", "http://a@b/", "http://h/\r\nX: y", "ftp://x"}) CHECK(!net::ParseHttpUrl(bad, u));
    auto r = net::ParseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\nWiki\r\n5;x=1\r\npedia\r\n0\r\n\r\n");
    CHECK(r.Ok() && r.body == "Wikipedia");
    r = net::ParseHttpResponse("HTTP/1.1 200 OK\r\ncontent-length: 3\r\n\r\nabcdef");
    CHECK(r.Ok() && r.body == "abc");
    CHECK(net::ParseHttpResponse("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nabc").status == 0);
    CHECK(net::ParseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffffffffff\r\nx").status == 0);
    CHECK(net::ParseHttpResponse("HTTP/1.0 404 Not Found\r\n\r\n").status == 404);
    CHECK(net::ParseHttpResponse("SSH-2.0-OpenSSH").status == 0);
}

static void TestCatalogs() {
    std::vector<net::MediaItem> films, tracks;
    CHECK(net::ParseFlixShelf(R"({"titles":[
        {"id":"ab12","kind":"film","name":"Salt","logline":"L","status":"ready","note":"","seconds":120,"poster":"/media/ab12/poster.jpg"},
        {"id":"cd34","kind":"film","name":"Fog","logline":"","status":"making","note":"Shooting scene 2 of 7","seconds":null,"poster":null},
        {"id":"ef56","kind":"game","name":"Dock","status":"ready"},
        {"id":"../../x","kind":"film","name":"Bad","status":"ready"}]})", "http://h:8400", films));
    CHECK(films.size() == 2);
    CHECK(films[0].stream_url == "http://h:8400/media/ab12/hls/master.m3u8" && films[0].image_url == "http://h:8400/media/ab12/poster.jpg");
    CHECK(films[1].stream_url.empty() && films[1].note == "BEING MADE: Shooting scene 2 of 7");
    CHECK(net::ParseMusicTracks(R"({"tracks":[
        {"id":7,"title":"One","user":{"handle":"ann","name":"Ann"},"duration":61500,"stream":"/media/stream/7.m4a","art":null},
        {"id":8,"title":"Busy","user":{"handle":"bo","name":""},"duration":0,"stream":null},
        {"id":9,"title":"Away","user":{"handle":"bo"},"stream":"//evil.example/x"}],"next":null})", "http://m", tracks));
    CHECK(tracks.size() == 1 && tracks[0].id == "7" && tracks[0].detail == "Ann" && tracks[0].stream_url == "http://m/media/stream/7.m4a");
    CHECK_NEAR(tracks[0].seconds, 61.5, 1e-9);
    CHECK(!net::ParseMusicTracks(R"({"error":"Sign in first."})", "http://m", tracks));
    std::vector<net::BfspFeedPost> posts;
    CHECK(net::ParseBfspFeed(R"({"posts":[{"post_id":"p1","author_pubkey":"zz","content":"braces } and { inside","reply_to_id":"","signature":"00"}]})", posts));
    CHECK(posts.size() == 1 && posts[0].content == "braces } and { inside");
#ifdef BTVOS_HAS_OPENSSL
    using Signature = net::BfspFeedPost::Signature;
    CHECK(posts[0].signature == Signature::Invalid);
    // Signed with OpenSSL by BriansFreeSpeechPlace's own rule; see tests/make_signature.sh.
    const std::string key = "7325b78c674fd21a827785c37c0a9710264e7f239261537cc0d1040d7ffb93a6", sig = "ae3196ec69b519b2d851fa4b82383ef6f8e6601aca526d4d4105f1695f9d54e9038c3a43f8c66971d4c3e39e7062c1429bf544a80c70b58758ea1e54bcb91d08";
    CHECK(net::VerifyBfspSignature(key, "post_0001", "Hello\nworld", sig) == Signature::Valid);
    CHECK(net::VerifyBfspSignature(key, "post_0001", "Hello world", sig) == Signature::Invalid);
    CHECK(net::VerifyBfspSignature(key, "post_0002", "Hello\nworld", sig) == Signature::Invalid);
#endif
}

static void TestSettings() {
    core::TvSettings s;
    s.volume = 0.4f;
    s.udp_port = 9200;
    s.surround_hosts = {"10.0.0.1", "10.0.0.2"};
    s.surround_host_idx = 1;
    s.services.flix = "http://box:8400";
    s.watch_remote = true;
    const auto back = core::ConfigStore::Parse(core::ConfigStore::Format(s));
    CHECK_NEAR(back.volume, 0.4, 1e-6);
    CHECK(back.udp_port == 9200 && back.surround_hosts == s.surround_hosts && back.surround_host_idx == 1 && back.services.flix == "http://box:8400");
    CHECK(back.watch_remote);
    const auto odd = core::ConfigStore::Parse("volume=nan\nudp_port=80\naudio_output_idx=9\nsurround_host_idx=7\nflix_url=https://x\nsurround_hosts=nope\nresolution_idx=0\njunk\n=\n");
    const core::TvSettings fresh;
    CHECK(odd.volume == fresh.volume && odd.udp_port == fresh.udp_port && odd.audio_output_idx == 0 && odd.surround_host_idx == 0);
    CHECK(odd.services.flix == fresh.services.flix && odd.surround_hosts == fresh.surround_hosts);

    CHECK(core::ConfigStore::Save(s) && core::ConfigStore::Load().udp_port == 9200);
    CHECK(!std::filesystem::exists(core::ConfigStore::ConfigPath() + ".new"));
}

static void TestLibrary() {
    const auto ch = core::ParseM3u("#EXTM3U\r\n#EXTINF:-1 tvg-chno=\"7\" group-title=\"News, World\",Harbour, Live\r\nhttp://x/a.m3u8\r\n\r\nhttp://x/b.m3u8\n#EXTINF:-1,Orphan\n");
    CHECK(ch.size() == 2);
    CHECK(ch[0].number == "7" && ch[0].name == "Harbour, Live" && ch[0].group == "News, World" && ch[0].stream_url == "http://x/a.m3u8");
    CHECK(ch[1].number == "102" && ch[1].name == "http://x/b.m3u8");
    const auto g = core::ParseGames("# comment\nt | True | Test | /bin/sh | -c | exit 3\nbad line\nm | Missing | X | /no/such/program\n");
    CHECK(g.size() == 2 && g[0].command == std::vector<std::string>({"/bin/sh", "-c", "exit 3"}) && g[0].missing.empty() && !g[1].missing.empty());

    namespace fs = std::filesystem;
    const fs::path engine = fs::temp_directory_path() / "btvos-test-engine";
    fs::remove_all(engine);
    fs::create_directories(engine / "Sandbox" / "ArenaWaveShooter");
    fs::create_directories(engine / "Sandbox" / "Empty");
    std::ofstream(engine / "Sandbox/ArenaWaveShooter/arena_wave_shooter.bge.json") << "{}";
    std::ofstream(engine / "Sandbox/ArenaWaveShooter/ArenaWaveShooter.bge.json") << "{}";
    const auto found = core::DiscoverEngineGames(engine.string());
    CHECK(found.size() == 2 && found[0].title == "Arena Wave Shooter" && !found[0].missing.empty());
    CHECK(found.size() == 2 && found[0].command[1] == (engine / "Sandbox/ArenaWaveShooter/ArenaWaveShooter.bge.json").string());
    fs::remove_all(engine);
}

static void TestFocus() {
    using Nav = core::NavDirection;
    core::FocusGrid g;
    g.SetShelf("A", {{"1", "", "", ""}, {"2", "", "", ""}, {"3", "", "", ""}});
    g.SetShelf("B", {{"x", "", "", ""}});
    g.HandleInput(Nav::Right);
    g.HandleInput(Nav::Right);
    g.HandleInput(Nav::Right);
    CHECK(g.CurrentItem()->id == "3");
    g.SetShelf("A", {{"0", "", "", ""}, {"3", "", "", ""}}); // the list changed under the viewer
    CHECK(g.CurrentItem()->id == "3");
    g.SetShelf("A", {{"9", "", "", ""}});
    CHECK(g.CurrentItem()->id == "9");
    g.HandleInput(Nav::Down);
    CHECK(g.CurrentItem()->id == "x");
    g.SetShelf("B", {});
    CHECK(g.CurrentItem()->id == "9");
    g.SetShelf("A", {});
    CHECK(g.CurrentItem() == nullptr);
    g.HandleInput(Nav::Down);
    g.Update(0.016f, 800.0f);
}

static void TestFont() {
    using F = ui::FontRenderer;
    CHECK(F::Fold("Caf\xC3\xA9 \xE2\x80\x9CNo\xE2\x80\x9D \xE2\x80\x94 it\xE2\x80\x99s\n\xE4\xBD\xA0") == "CAFE \"NO\" - IT'S ?");
    CHECK(F::Fold("\xFF\xC3") == "??");
    CHECK(F::Fit("ABCDEFGHIJ", 1.0f, 41.0f) == "ABCD...");
    CHECK(F::MeasureWidth(F::Fit(std::string(500, 'W'), 2.0f, 300.0f), 2.0f) <= 300.0f);
}

static void TestEvdev() {
#ifdef __linux__
    using A = core::InputAction;
    core::EvdevTranslator t;
    CHECK(t.Translate(EV_KEY, KEY_OK, 1) == A::Select && t.Translate(EV_KEY, KEY_OK, 0) == A::None && t.Translate(EV_KEY, KEY_OK, 2) == A::None);
    CHECK(t.Translate(EV_KEY, KEY_DOWN, 2) == A::NavDown);
    CHECK(t.Translate(EV_ABS, ABS_HAT0X, -1) == A::NavLeft && t.Translate(EV_ABS, ABS_HAT0X, 0) == A::None);
    CHECK(t.Translate(EV_ABS, ABS_X, 32000) == A::None); // no stick was declared
    t.SetStickRange(ABS_X, -32768, 32767);
    t.SetStickRange(ABS_Y, 0, 255);
    CHECK(t.Translate(EV_ABS, ABS_X, 30000) == A::NavRight && t.Translate(EV_ABS, ABS_X, 32000) == A::None);
    CHECK(t.Translate(EV_ABS, ABS_X, 0) == A::None && t.Translate(EV_ABS, ABS_X, -30000) == A::NavLeft);
    CHECK(t.Translate(EV_ABS, ABS_Y, 130) == A::None && t.Translate(EV_ABS, ABS_Y, 0) == A::NavUp);
#endif
}

int main() {
    const auto home = std::filesystem::temp_directory_path() / "btvos-test-home";
    std::filesystem::remove_all(home);
    ::setenv("HOME", home.c_str(), 1);
    TestJson();
    TestHttp();
    TestCatalogs();
    TestSettings();
    TestLibrary();
    TestFocus();
    TestFont();
    TestEvdev();
    std::filesystem::remove_all(home);
    return Finish();
}
