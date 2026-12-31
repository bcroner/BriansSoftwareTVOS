// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/ui/HomeShelf.hpp"
#include "TvosNetBridge.hpp"
#include "btvos/ui/FontRenderer.hpp"
#include "btvos/ui/Labels.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <array>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <ifaddrs.h>
#include <iostream>
#include <net/if.h>
#include <sys/wait.h>
#include <unistd.h>

namespace btvos::ui {
namespace {

using core::InputAction;
using media::PlaybackState;

constexpr float kSeekStep = 10.0f;
constexpr const char* kFilmShelf = "BRIANSFLIX";
constexpr const char* kMusicShelf = "NEW MUSIC";

std::string DetectNetworkLink() {
    if (net_bridge_is_raw()) return net_bridge_describe();
    ifaddrs* all = nullptr;
    if (::getifaddrs(&all) != 0) return "UNKNOWN";
    std::string result = "NOT CONNECTED";
    for (const ifaddrs* i = all; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
        if (!(i->ifa_flags & IFF_UP) || !(i->ifa_flags & IFF_RUNNING) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        char ip[INET_ADDRSTRLEN]{};
        ::inet_ntop(AF_INET, &reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr, ip, sizeof(ip));
        result = std::string(i->ifa_name) + " " + ip;
        break;
    }
    ::freeifaddrs(all);
    return result;
}

size_t Step(size_t at, size_t count, int by) {
    return count == 0 ? 0 : (at + count + static_cast<size_t>(by < 0 ? -1 : 1)) % count;
}

// A steady, pleasant color for something that has no picture.
void ColorFor(const std::string& key, float& r, float& g, float& b) {
    static constexpr float kColors[][3] = {{0.12f, 0.44f, 0.52f}, {0.20f, 0.46f, 0.28f}, {0.44f, 0.20f, 0.52f},
                                           {0.56f, 0.30f, 0.16f}, {0.20f, 0.30f, 0.58f}, {0.52f, 0.18f, 0.28f}};
    unsigned h = 0;
    for (unsigned char c : key) h = h * 31u + c;
    const float* k = kColors[h % 6];
    r = k[0];
    g = k[1];
    b = k[2];
}

const net::MediaItem* Find(const std::vector<net::MediaItem>& items, const std::string& id) {
    const auto it = std::find_if(items.begin(), items.end(), [&](const net::MediaItem& i) { return i.id == id; });
    return it == items.end() ? nullptr : &*it;
}

} // namespace

HomeShelf::HomeShelf(core::FocusGrid& grid, media::MediaEngine& media, media::SpatialAudio& audio)
    : grid_(grid), media_(media), audio_(audio) {
    grid_.SetShelf("APPS", {
        {"flix", "BRIANSFLIX", "FILMS MADE AT HOME", "bflix://home", 0.72f, 0.12f, 0.18f},
        {"music", "BRIANSMUSIC", "YOUR MUSIC SERVER, IN SURROUND", "bmusic://home", 0.14f, 0.58f, 0.34f},
        {"games", "BRIANSGAMEENGINE", "LIVING ROOM ARCADE", "bgame://launcher", 0.18f, 0.38f, 0.78f},
        {"guide", "FREESPEECHPLACE", "CHANNEL GUIDE AND SIGNED FEED", "bfsp://feed", 0.30f, 0.34f, 0.44f},
        {"aerial", "AERIAL", "ORBITAL SCREENSAVER", "btvos://aerial", 0.10f, 0.28f, 0.46f},
        {"settings", "SETTINGS", "SCREEN, SOUND AND SERVERS", "btvos://settings", 0.32f, 0.35f, 0.40f}
    });
    network_status_ = DetectNetworkLink();
}

HomeShelf::~HomeShelf() {
    catalog_.Stop();
}

void HomeShelf::ApplyConfig(const core::TvSettings& cfg) {
    settings_ = cfg;
    audio_.SetVolume(cfg.volume);
    audio_.SetOutputIndex(cfg.audio_output_idx);
    audio_.BindWirelessSurroundTarget(cfg.surround_hosts[cfg.surround_host_idx], cfg.udp_port);
    own_channels_ = core::LoadChannels();
    games_ = core::LoadGames();
    catalog_.Start(cfg.services);
    TakeCatalog();
}

void HomeShelf::PersistConfig() const {
    core::TvSettings cfg = settings_;
    cfg.audio_output_idx = audio_.ActiveOutputIndex();
    cfg.volume = audio_.Volume();
    if (!core::ConfigStore::Save(cfg)) std::cerr << "[HomeShelf] Cannot write " << core::ConfigStore::ConfigPath() << "\n";
}

void HomeShelf::ShowMessage(const std::string& text, float seconds) {
    message_ = text;
    message_timer_ = seconds;
}

// ---- What the servers have ----

void HomeShelf::TakeCatalog() {
    shown_ = catalog_.Snapshot();
    selected_track_ = std::min(selected_track_, shown_.tracks.empty() ? 0 : shown_.tracks.size() - 1);
    first_post_ = std::min(first_post_, shown_.posts.empty() ? 0 : shown_.posts.size() - 1);
    RebuildGuide();
    RebuildShelves();
}

void HomeShelf::RebuildGuide() {
    const std::string keep = selected_channel_ < guide_.size() ? guide_[selected_channel_].stream_url : "";
    guide_ = own_channels_;
    size_t n = 0;
    for (const auto& f : shown_.films) {
        if (!f.stream_url.empty()) guide_.push_back({std::to_string(201 + n++), f.title, "FILM", f.stream_url});
    }
    n = 0;
    for (const auto& t : shown_.tracks) guide_.push_back({std::to_string(301 + n++), t.title + " - " + t.detail, "MUSIC", t.stream_url});
    const auto same = std::find_if(guide_.begin(), guide_.end(), [&](const core::Channel& c) { return c.stream_url == keep; });
    selected_channel_ = same != guide_.end() ? static_cast<size_t>(same - guide_.begin()) : 0;
}

void HomeShelf::RebuildShelves() {
    std::vector<core::FocusItem> films;
    for (const auto& f : shown_.films) {
        core::FocusItem item{f.id, f.title, f.stream_url.empty() ? f.note : f.detail, "bflix://film/" + f.id};
        ColorFor(f.id, item.r, item.g, item.b);
        item.image_url = f.image_url;
        films.push_back(std::move(item));
    }
    if (films.empty()) films.push_back({"none", "NO FILMS YET", "BRIANSFLIX: " + shown_.flix_status, "bflix://home", 0.20f, 0.13f, 0.17f});
    grid_.SetShelf(kFilmShelf, std::move(films));

    std::vector<core::FocusItem> tracks;
    for (const auto& t : shown_.tracks) {
        if (tracks.size() == 20) break;
        core::FocusItem item{t.id, t.title, t.detail, "bmusic://track/" + t.id};
        ColorFor(t.id, item.r, item.g, item.b);
        item.image_url = t.image_url;
        tracks.push_back(std::move(item));
    }
    grid_.SetShelf(kMusicShelf, std::move(tracks));
}

// ---- Playing ----

void HomeShelf::PlayItem(const net::MediaItem& item, bool fullscreen) {
    if (item.stream_url.empty()) {
        ShowMessage(item.note.empty() ? "THIS CANNOT BE PLAYED YET" : item.note);
        return;
    }
    playing_track_.clear();
    failure_reported_ = false;
    hud_timer_ = 4.0f;
    media_.Open(item.stream_url, item.title, fullscreen);
}

void HomeShelf::PlayTrackAt(size_t index) {
    if (index >= shown_.tracks.size()) return;
    const auto& t = shown_.tracks[index];
    selected_track_ = index;
    PlayItem(t, false);
    playing_track_ = t.id;
}

void HomeShelf::OpenUri(const std::string& uri) {
    if (uri == "bfsp://feed") {
        screen_ = ActiveScreen::Guide;
        catalog_.RefreshNow();
    } else if (uri == "btvos://aerial") {
        screen_ = ActiveScreen::Aerial;
    } else if (uri == "btvos://settings") {
        screen_ = ActiveScreen::Settings;
        settings_row_ = 0;
        network_status_ = DetectNetworkLink();
        catalog_.RefreshNow();
    } else if (uri == "bmusic://home") {
        screen_ = ActiveScreen::Music;
        catalog_.RefreshNow();
    } else if (uri.rfind("bmusic://track/", 0) == 0) {
        if (const auto* t = Find(shown_.tracks, uri.substr(15))) {
            screen_ = ActiveScreen::Music;
            PlayTrackAt(static_cast<size_t>(t - shown_.tracks.data()));
        }
    } else if (uri == "bflix://home") {
        catalog_.RefreshNow();
        if (shown_.films.empty()) ShowMessage("BRIANSFLIX AT " + settings_.services.flix + ": " + shown_.flix_status);
        else grid_.FocusShelfNamed(kFilmShelf);
    } else if (uri.rfind("bflix://film/", 0) == 0) {
        if (const auto* f = Find(shown_.films, uri.substr(13))) PlayItem(*f, true);
    } else if (uri == "bgame://launcher") {
        screen_ = ActiveScreen::Games;
        games_ = core::LoadGames();
        selected_game_ = std::min(selected_game_, games_.empty() ? 0 : games_.size() - 1);
    } else {
        net::MediaItem item;
        item.title = item.stream_url = uri;
        PlayItem(item, true);
    }
}

// Notices the end of a stream, or that it failed.
void HomeShelf::WatchPlayback() {
    const PlaybackState state = media_.State();
    if (state == PlaybackState::Failed && !failure_reported_) {
        failure_reported_ = true;
        media_.SetFullscreen(false);
        ShowMessage(media_.StatusLine(), 8.0f);
    }
    if (state != PlaybackState::Ended) return;
    const auto* now = playing_track_.empty() ? nullptr : Find(shown_.tracks, playing_track_);
    const size_t next = now ? static_cast<size_t>(now - shown_.tracks.data()) + 1 : 0;
    if (now && next < shown_.tracks.size()) {
        const size_t selected = selected_track_;
        const bool follow = selected + 1 == next; // leave the cursor alone if it is elsewhere
        PlayTrackAt(next);
        if (!follow) selected_track_ = selected;
        return;
    }
    playing_track_.clear();
    media_.Stop();
}

// ---- Games ----

void HomeShelf::LaunchGame(const core::GameEntry& game) {
    if (GameRunning()) return;
    if (!game.missing.empty()) {
        ShowMessage(game.missing, 8.0f);
        return;
    }
    // Everything the child needs is prepared first: between fork and exec it may only make system calls.
    std::vector<char*> argv;
    for (const auto& a : game.command) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    int report[2];
    if (::pipe(report) != 0) {
        ShowMessage(std::string("CANNOT START: ") + std::strerror(errno));
        return;
    }
    ::fcntl(report[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(report[1], F_SETFD, FD_CLOEXEC); // closes by itself when exec succeeds

    const pid_t pid = ::fork();
    if (pid == 0) {
        ::setpgid(0, 0);
        int error = 0;
        if (!game.working_dir.empty() && ::chdir(game.working_dir.c_str()) != 0) error = errno;
        if (error == 0) {
            ::execvp(argv[0], argv.data());
            error = errno;
        }
        [[maybe_unused]] const ssize_t told = ::write(report[1], &error, sizeof(error));
        ::_exit(127);
    }
    ::close(report[1]);
    int error = pid < 0 ? errno : 0;
    if (pid > 0) {
        while (::read(report[0], &error, sizeof(error)) < 0 && errno == EINTR) {}
    }
    ::close(report[0]);
    if (error != 0) {
        if (pid > 0) ::waitpid(pid, nullptr, 0);
        ShowMessage("CANNOT START " + game.title + ": " + std::strerror(error), 8.0f);
        return;
    }
    game_pid_ = pid;
    game_title_ = game.title;
    resume_after_game_ = media_.IsPlaying();
    if (resume_after_game_) media_.TogglePlayPause();
}

void HomeShelf::WatchGame() {
    if (!GameRunning()) return;
    int status = 0;
    const pid_t done = ::waitpid(game_pid_, &status, WNOHANG);
    if (done == 0) return;
    game_pid_ = -1;
    idle_timer_ = 0.0f;
    if (done > 0 && WIFSIGNALED(status)) ShowMessage(game_title_ + " CRASHED (SIGNAL " + std::to_string(WTERMSIG(status)) + ")", 8.0f);
    else if (done > 0 && WEXITSTATUS(status) != 0) ShowMessage(game_title_ + " STOPPED WITH ERROR " + std::to_string(WEXITSTATUS(status)), 8.0f);
    if (resume_after_game_ && media_.State() == PlaybackState::Paused) media_.TogglePlayPause();
    resume_after_game_ = false;
}

// ---- Input ----

bool HomeShelf::Handle(InputAction action) {
    if (action == InputAction::None) return true;
    if (action == InputAction::Quit) return false;
    idle_timer_ = 0.0f;
    hud_timer_ = 4.0f;
    if (screen_ == ActiveScreen::Aerial) { // the press that wakes the screen does nothing else
        screen_ = ActiveScreen::Home;
        return true;
    }

    switch (action) {
        case InputAction::NavUp: HandleNav(Nav::Up); break;
        case InputAction::NavDown: HandleNav(Nav::Down); break;
        case InputAction::NavLeft: HandleNav(Nav::Left); break;
        case InputAction::NavRight: HandleNav(Nav::Right); break;
        case InputAction::Select: HandleNav(Nav::Select); break;
        case InputAction::Refresh: HandleNav(Nav::Refresh); break;
        case InputAction::Back: HandleBack(); break;
        case InputAction::Escape: return HandleBack();
        case InputAction::PlayPause:
            failure_reported_ = false;
            media_.TogglePlayPause();
            break;
        case InputAction::SeekForward: media_.SeekBy(kSeekStep); break;
        case InputAction::SeekBack: media_.SeekBy(-kSeekStep); break;
        case InputAction::Stop:
            playing_track_.clear();
            media_.Stop();
            break;
        case InputAction::ToggleFullscreen:
            if (media_.HasMedia() && media_.HasVideo()) media_.SetFullscreen(!media_.IsFullscreen());
            break;
        case InputAction::VolumeUp:
        case InputAction::VolumeDown:
            audio_.AdjustVolume(action == InputAction::VolumeUp ? 0.05f : -0.05f);
            volume_timer_ = 2.6f;
            PersistConfig();
            break;
        case InputAction::CycleAudioOutput:
            audio_.CycleOutputDevice();
            volume_timer_ = 2.6f;
            PersistConfig();
            break;
        case InputAction::ToggleControlCenter:
            control_center_open_ = !control_center_open_;
            control_row_ = 0;
            network_status_ = DetectNetworkLink();
            break;
        case InputAction::Quit:
        case InputAction::None:
            break;
    }
    return !shutdown_requested_;
}

// Closes the topmost thing. False when there was nothing to close.
bool HomeShelf::HandleBack() {
    if (control_center_open_) control_center_open_ = false;
    else if (media_.IsFullscreen()) media_.SetFullscreen(false);
    else if (screen_ != ActiveScreen::Home) screen_ = ActiveScreen::Home;
    else if (media_.HasMedia()) {
        playing_track_.clear();
        media_.Stop();
    } else return false;
    return true;
}

void HomeShelf::HandleNav(Nav dir) {
    if (control_center_open_) return HandleControlCenter(dir);
    if (media_.IsFullscreen()) return HandlePlayer(dir);
    if (dir == Nav::Refresh) {
        own_channels_ = core::LoadChannels();
        RebuildGuide();
        catalog_.RefreshNow();
        return;
    }
    switch (screen_) {
        case ActiveScreen::Home:
            if (dir != Nav::Select) grid_.HandleInput(dir);
            else if (const auto* item = grid_.CurrentItem()) OpenUri(std::string(item->action_uri));
            break;
        case ActiveScreen::Guide: HandleGuide(dir); break;
        case ActiveScreen::Music: HandleMusic(dir); break;
        case ActiveScreen::Games: HandleGames(dir); break;
        case ActiveScreen::Settings: HandleSettings(dir); break;
        case ActiveScreen::Aerial: break;
    }
}

void HomeShelf::HandlePlayer(Nav dir) {
    if (dir == Nav::Left) media_.SeekBy(-kSeekStep);
    else if (dir == Nav::Right) media_.SeekBy(kSeekStep);
    else if (dir == Nav::Select) media_.TogglePlayPause();
}

void HomeShelf::HandleGuide(Nav dir) {
    if (dir == Nav::Up) selected_channel_ = Step(selected_channel_, guide_.size(), -1);
    else if (dir == Nav::Down) selected_channel_ = Step(selected_channel_, guide_.size(), 1);
    else if (dir == Nav::Left && first_post_ > 0) --first_post_;
    else if (dir == Nav::Right && first_post_ + 1 < shown_.posts.size()) ++first_post_;
    else if (dir == Nav::Select && selected_channel_ < guide_.size()) {
        const auto& c = guide_[selected_channel_];
        // A second press on what is already playing makes it large.
        if (media_.Uri() == c.stream_url && media_.HasVideo()) {
            media_.SetFullscreen(true);
            return;
        }
        net::MediaItem item;
        item.title = c.name;
        item.stream_url = c.stream_url;
        PlayItem(item, false);
    }
}

void HomeShelf::HandleMusic(Nav dir) {
    if (dir == Nav::Up) selected_track_ = Step(selected_track_, shown_.tracks.size(), -1);
    else if (dir == Nav::Down) selected_track_ = Step(selected_track_, shown_.tracks.size(), 1);
    else if (dir == Nav::Left) media_.SeekBy(-kSeekStep);
    else if (dir == Nav::Right) media_.SeekBy(kSeekStep);
    else if (dir == Nav::Select && selected_track_ < shown_.tracks.size()) {
        if (shown_.tracks[selected_track_].id == playing_track_) media_.TogglePlayPause();
        else PlayTrackAt(selected_track_);
    }
}

void HomeShelf::HandleGames(Nav dir) {
    if (dir == Nav::Left && selected_game_ > 0) --selected_game_;
    else if (dir == Nav::Right && selected_game_ + 1 < games_.size()) ++selected_game_;
    else if (dir == Nav::Select && selected_game_ < games_.size()) LaunchGame(games_[selected_game_]);
}

void HomeShelf::HandleSettings(Nav dir) {
    constexpr size_t kRows = 6;
    if (dir == Nav::Up) settings_row_ = Step(settings_row_, kRows, -1);
    else if (dir == Nav::Down) settings_row_ = Step(settings_row_, kRows, 1);
    else {
        const int by = dir == Nav::Left ? -1 : 1;
        if (settings_row_ == 0) {
            settings_.display_mode = Step(settings_.display_mode, core::kDisplayModeCount, by);
#ifdef BTVOS_DRM_BACKEND
            ShowMessage("THE NEW SCREEN MODE IS USED FROM THE NEXT START");
#endif
        } else if (settings_row_ == 1) {
            audio_.CycleOutputDevice(by);
        } else if (settings_row_ == 4) {
            settings_.aerial_timeout_idx = Step(settings_.aerial_timeout_idx, kAerialLabels.size(), by);
        } else if (settings_row_ == 5) {
            settings_.watch_remote = !settings_.watch_remote;
        } else {
            if (settings_row_ == 2) settings_.surround_host_idx = Step(settings_.surround_host_idx, settings_.surround_hosts.size(), by);
            else settings_.udp_port = static_cast<uint16_t>(std::clamp(settings_.udp_port + by, 1024, 65534));
            audio_.BindWirelessSurroundTarget(settings_.surround_hosts[settings_.surround_host_idx], settings_.udp_port);
        }
        PersistConfig();
    }
}

std::vector<std::string> HomeShelf::ZoneNames() const {
    std::vector<std::string> names{"ALL"};
    for (const auto& z : audio_.GetDiscoveredZones()) {
        if (std::find(names.begin(), names.end(), z.name) == names.end()) names.push_back(z.name);
    }
    return names;
}

void HomeShelf::HandleControlCenter(Nav dir) {
    if (dir == Nav::Up) control_row_ = Step(control_row_, kControlRows, -1);
    else if (dir == Nav::Down) control_row_ = Step(control_row_, kControlRows, 1);
    else if (dir != Nav::Refresh) {
        const int by = dir == Nav::Left ? -1 : 1;
        const auto zones = ZoneNames();
        auto zone = std::find(zones.begin(), zones.end(), control_zone_);
        const size_t at = zone == zones.end() ? 0 : static_cast<size_t>(zone - zones.begin());
        control_zone_ = zones[at];
        const bool select = dir == Nav::Select;
        switch (control_row_) {
            case 0:
                audio_.CycleOutputDevice(by);
                PersistConfig();
                break;
            case 1: control_zone_ = zones[Step(at, zones.size(), by)]; break;
            case 2: if (select) audio_.SendZoneControl(control_zone_, media::kCmdToggleMute); break;
            case 3: audio_.SendZoneControl(control_zone_, media::kCmdDeltaGain, by < 0 ? -0.10f : 0.10f); break;
            case 4: if (select) audio_.StartSpeakerSweep(); break;
            case 5:
                if (!select) break;
                control_center_open_ = false;
                media_.SetFullscreen(false);
                screen_ = ActiveScreen::Aerial;
                break;
            case 6:
                if (!select) break;
                control_center_open_ = false;
                media_.SetFullscreen(false);
                OpenUri("btvos://settings");
                break;
            case 7: if (select) shutdown_requested_ = true; break;
            default: break;
        }
    }
}

void HomeShelf::ServeRemote() {
    if (settings_.watch_remote != remote_.Running()) {
        if (!settings_.watch_remote) remote_.Stop();
        else if (!remote_.Start()) {
            settings_.watch_remote = false;
            ShowMessage("WATCH REMOTE CANNOT START: " + remote_.Problem(), 8.0f);
        }
    }
    while (const auto press = remote_.Next()) {
        if (press->new_watch) ShowMessage("A WATCH IS CONNECTED AS A REMOTE");
        if (!GameRunning()) Handle(press->action);
        const char* state = "IDLE";
        switch (media_.State()) {
            case PlaybackState::Opening: state = "OPENING"; break;
            case PlaybackState::Playing: state = "PLAYING"; break;
            case PlaybackState::Paused: state = "PAUSED"; break;
            case PlaybackState::Failed: state = "FAILED"; break;
            case PlaybackState::Idle:
            case PlaybackState::Ended: break;
        }
        if (GameRunning()) remote_.Reply(*press, "GAME", static_cast<int>(audio_.Volume() * 100.0f + 0.5f), game_title_);
        else remote_.Reply(*press, state, static_cast<int>(audio_.Volume() * 100.0f + 0.5f), media_.HasMedia() ? media_.Title() : "");
    }
}

void HomeShelf::Update(float dt, float canvas_width) {
    anim_time_ += dt;
    for (float* t : {&volume_timer_, &hud_timer_, &message_timer_}) *t = std::max(0.0f, *t - dt);
    if (catalog_.Version() != shown_.version) TakeCatalog();
    WatchGame();
    WatchPlayback();
    grid_.Update(dt, canvas_width - 128.0f);

    const float limit = kAerialSeconds[settings_.aerial_timeout_idx];
    const bool watching = media_.IsPlaying() && media_.HasVideo();
    if (watching || control_center_open_ || GameRunning() || limit <= 0.0f || screen_ == ActiveScreen::Aerial) {
        idle_timer_ = 0.0f;
        return;
    }
    idle_timer_ += dt;
    if (idle_timer_ >= limit) {
        idle_timer_ = 0.0f;
        media_.SetFullscreen(false);
        screen_ = ActiveScreen::Aerial;
    }
}

} // namespace btvos::ui
