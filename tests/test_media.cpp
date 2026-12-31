// SPDX-License-Identifier: AGPL-3.0-or-later
// Usage: test_media <folder with the clips that make_clips.sh makes>
#include "btvos/media/AudioBus.hpp"
#include "btvos/media/ChannelMix.hpp"
#include "btvos/media/ImageLoader.hpp"
#include "btvos/media/JitterBuffer.hpp"
#include "btvos/media/MediaEngine.hpp"
#include "check.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace btvos::media;
using SteadyClock = std::chrono::steady_clock;

static bool Eventually(double seconds, const std::function<bool()>& done) {
    const auto end = SteadyClock::now() + std::chrono::duration<double>(seconds);
    while (SteadyClock::now() < end) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return done();
}

static void TestMix() {
    float in[14]{}, two[2], six[6];
    in[0] = 0.5f;
    DownmixStereo(in, two);
    CHECK_NEAR(two[0], 0.5, 1e-6);
    CHECK_NEAR(two[1], 0.0, 1e-6);
    in[0] = 0.0f;
    in[2] = 0.5f; // the center is heard equally on both sides
    DownmixStereo(in, two);
    CHECK_NEAR(two[0], two[1], 1e-6);
    for (float& v : in) v = 1.0f;
    DownmixStereo(in, two);
    Downmix51(in, six);
    CHECK(two[0] <= 1.0f && two[1] <= 1.0f);
    for (float v : six) CHECK(v <= 1.0f);
    CHECK(SoftLimit(NAN) == 0.0f && SoftLimit(INFINITY) == 0.0f && SoftLimit(-5.0f) >= -1.0f);
}

static void TestBus() {
    AudioBus bus(12000);
    const std::atomic<bool> go{false};
    bus.Reset(1);
    std::vector<float> in(9600 * 14), out(4800 * 14);
    for (size_t f = 0; f < 9600; ++f) in[f * 14] = static_cast<float>(f);
    CHECK(!bus.Write(in.data(), 9600, 0.0, 7, go)); // another stream's sound
    CHECK(bus.Read(out.data(), 4800) == 0);
    CHECK(bus.Write(in.data(), 9600, 10.0, 1, go));
    double t = 0.0;
    CHECK(!bus.Clock(t));
    CHECK(bus.Read(out.data(), 4800) == 4800 && out[0] == 0.0f && out[4799 * 14] == 4799.0f);
    CHECK(bus.Clock(t));
    CHECK_NEAR(t, 10.0, 0.05);
    CHECK(bus.Read(out.data(), 4800) == 4800 && out[0] == 4800.0f);
    CHECK(bus.Clock(t));
    CHECK_NEAR(t, 10.1, 0.05);
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    CHECK(bus.Clock(t) && t < 10.40); // with no sound, the clock waits
    bus.SetPaused(true);
    bus.Clock(t);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    double later = 0.0;
    bus.Clock(later);
    CHECK_NEAR(later, t, 1e-9);
    // A writer that is stuck on a full bus lets go when the stream changes.
    std::atomic<bool> refused{false};
    bus.SetPaused(false);
    std::thread writer([&] {
        std::vector<float> lots(48000 * 14);
        refused = !bus.Write(lots.data(), 48000, 0.0, 1, go);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    bus.Reset(2);
    writer.join();
    CHECK(refused);
}

static void TestJitter() {
    JitterBuffer b;
    std::vector<float> block(256 * 2, 0.25f), out(256 * 2);
    CHECK(b.Accept(100, 256));
    b.Push(block.data(), 256);
    CHECK(b.Pop(out.data(), 256) == 0); // not enough yet
    for (uint64_t s = 101; s < 108; ++s) {
        CHECK(b.Accept(s, 256));
        b.Push(block.data(), 256);
    }
    CHECK(b.Pop(out.data(), 256) == 256 && out[0] == 0.25f);
    CHECK(!b.Accept(103, 256));            // late
    CHECK(b.Accept(110, 256) && b.Lost() == 2);
    b.NewSource();
    CHECK(b.Accept(0, 256));
    for (int i = 0; i < 200; ++i) b.Push(block.data(), 256);
    size_t held = 0;
    while (size_t n = b.Pop(out.data(), 256)) held += n;
    CHECK(held <= JitterBuffer::kMaxFrames);
}

#ifdef BTVOS_HAS_FFMPEG
// Listens to the bus the way the shell's audio thread does, at normal speed.
class Listener {
public:
    explicit Listener(AudioBus& bus) : thread_([this, &bus] {
        std::vector<float> block(256 * 14);
        auto next = SteadyClock::now();
        while (!stop_) {
            if (bus.Read(block.data(), 256) > 0) {
                for (size_t i = 0; i < block.size(); ++i) {
                    if (std::fabs(block[i]) > 0.02f) heard_[i % 14] = true;
                }
            }
            std::this_thread::sleep_until(next += std::chrono::microseconds(5333));
        }
    }) {}
    ~Listener() { stop_ = true; thread_.join(); }
    bool Heard(size_t ch) const { return heard_[ch]; }
    void Forget() { for (auto& h : heard_) h = false; }

private:
    std::atomic<bool> stop_{false};
    std::array<std::atomic<bool>, 14> heard_{};
    std::thread thread_;
};

static void TestPlayback(const std::string& dir) {
    AudioBus bus;
    Listener listener(bus);
    MediaEngine media(bus);
    VideoFrame frame;

    // The clip's picture is white for the first 100 ms of each second, when its tone sounds; black otherwise.
    media.Open(dir + "/sync.mp4", "Sync");
    CHECK(Eventually(10, [&] { return media.IsPlaying(); }));
    std::vector<double> off;
    CHECK(Eventually(10, [&] {
        if (media.AcquireLatestFrame(frame)) {
            double now = 0.0;
            if (bus.Clock(now)) off.push_back(now - frame.pts);
        }
        return media.State() == PlaybackState::Ended;
    }));
    CHECK(off.size() > 60);
    // A fault in the timing moves most pictures. A busy machine may still be late with a few, above all the first.
    std::sort(off.begin(), off.end());
    if (!off.empty()) {
        const double middle = off[off.size() / 2], late = off[off.size() * 9 / 10];
        std::printf("picture behind sound: median %.0f ms, 90%% within %.0f ms, worst %.0f ms\n", middle * 1e3, late * 1e3, off.back() * 1e3);
        CHECK_NEAR(middle, 0.0, 0.05);
        CHECK(off.front() > -0.02 && late < 0.10);
    }
    CHECK_NEAR(media.Duration(), 3.0, 0.15);
    CHECK(frame.width == 320 && frame.height == 180);
    CHECK(listener.Heard(0) && listener.Heard(1) && !listener.Heard(2));

    // Each speaker of a 7.1 file ends up on its own channel, and nothing leaks into the heights.
    listener.Forget();
    media.Open(dir + "/surround71.mka");
    CHECK(Eventually(10, [&] { media.AcquireLatestFrame(frame); return media.State() == PlaybackState::Ended; }));
    CHECK(!media.HasVideo());
    for (size_t ch = 0; ch < 14; ++ch) CHECK(listener.Heard(ch) == (ch < 8));

    // Pause holds the position; seeking moves it; a small screen gets small pictures.
    media.SetMaxFrameSize(320, 180);
    media.Open(dir + "/long.mp4", "Long");
    CHECK(Eventually(10, [&] { return media.AcquireLatestFrame(frame) && media.Position() > 0.3; }));
    CHECK(frame.width <= 320 && frame.height <= 180);
    CHECK_NEAR(frame.aspect, 16.0 / 9.0, 0.01);
    media.TogglePlayPause();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const double held = media.Position();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_NEAR(media.Position(), held, 0.02);
    media.TogglePlayPause();
    media.SeekBy(10.0);
    media.SeekBy(5.0); // presses add up
    CHECK(Eventually(10, [&] { return media.AcquireLatestFrame(frame) && frame.pts > held + 12.0 && media.Position() > held + 12.0; }));
    media.SeekBy(-100.0);
    CHECK(Eventually(10, [&] { return media.AcquireLatestFrame(frame) && frame.pts < 2.0 && media.Position() < 2.0; }));

    // A film without sound still runs at normal speed.
    media.Open(dir + "/silent.mp4");
    CHECK(Eventually(10, [&] { return media.AcquireLatestFrame(frame); }));
    const auto from = SteadyClock::now();
    CHECK(Eventually(10, [&] { media.AcquireLatestFrame(frame); return media.State() == PlaybackState::Ended; }));
    CHECK_NEAR(std::chrono::duration<double>(SteadyClock::now() - from).count(), 2.0, 0.4);

    // HLS, as BriansFlix serves it.
    media.Open(dir + "/hls/master.m3u8");
    CHECK(Eventually(10, [&] { return media.AcquireLatestFrame(frame) && media.Position() > 0.5; }));

    // Cover art does not turn a song into a film.
    media.Open(dir + "/cover.mp3");
    CHECK(Eventually(10, [&] { return media.IsPlaying(); }) && !media.HasVideo());

    for (const std::string bad : {dir + "/none.mp4", dir + "/garbage.mp4", std::string("http://127.0.0.1:9/x.m3u8")}) {
        media.Open(bad);
        CHECK(Eventually(25, [&] { return media.State() == PlaybackState::Failed; }));
        CHECK(!media.Error().empty());
    }
    // Leaving at any moment, however awkward.
    for (int i = 0; i < 25; ++i) {
        media.Open(dir + "/long.mp4");
        std::this_thread::sleep_for(std::chrono::milliseconds(i * 7 % 60));
        if (i % 3 == 0) media.SeekBy(20.0);
        if (i % 4 == 0) media.TogglePlayPause();
    }
    const auto stopping = SteadyClock::now();
    media.Stop();
    CHECK(SteadyClock::now() - stopping < std::chrono::seconds(1));
    CHECK(media.State() == PlaybackState::Idle && !media.HasMedia());

    std::ifstream in(dir + "/poster.png", std::ios::binary);
    std::ostringstream bytes;
    bytes << in.rdbuf();
    const auto image = DecodeImage(bytes.str(), 100);
    CHECK(image && image->width == 100 && image->height == 56 && image->rgba.size() == 100u * 56u * 4u);
    CHECK(!DecodeImage(bytes.str().substr(0, 60), 100) && !DecodeImage("\x89PNGjunk", 100) && !DecodeImage("", 100));
}
#endif

int main(int argc, char** argv) {
    TestMix();
    TestBus();
    TestJitter();
#ifdef BTVOS_HAS_FFMPEG
    if (argc > 1) TestPlayback(argv[1]);
#else
    (void)argc; (void)argv;
#endif
    return Finish();
}
