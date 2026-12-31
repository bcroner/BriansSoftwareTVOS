// SPDX-License-Identifier: AGPL-3.0-or-later
#include "btvos/ui/FontRenderer.hpp"
#include "btvos/ui/HomeShelf.hpp"
#include "btvos/ui/Labels.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace btvos::ui {
namespace {

using media::kNumChannels;
using media::PlaybackState;

struct Color { float r, g, b; };
constexpr Color kWhite{1.0f, 1.0f, 1.0f};
constexpr Color kSoft{0.78f, 0.84f, 0.93f};
constexpr Color kDim{0.56f, 0.64f, 0.76f};
constexpr Color kGreen{0.32f, 0.96f, 0.60f};
constexpr Color kRed{1.0f, 0.46f, 0.42f};
constexpr Color kPanel{0.06f, 0.08f, 0.13f};
constexpr float kMargin = 64.0f;

void Text(const std::string& s, float x, float y, float scale, Color c, float max_width = 1e6f, float alpha = 1.0f) {
    FontRenderer::DrawText(FontRenderer::Fit(s, scale, max_width), x, y, scale, c.r, c.g, c.b, alpha);
}
void TextRight(const std::string& s, float right, float y, float scale, Color c, float max_width = 1e6f) {
    const std::string t = FontRenderer::Fit(s, scale, max_width);
    FontRenderer::DrawText(t, right - FontRenderer::MeasureWidth(t, scale), y, scale, c.r, c.g, c.b);
}

std::string Clock() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    char buf[16];
    std::strftime(buf, sizeof(buf), "%I:%M %p", &local);
    return buf[0] == '0' ? buf + 1 : buf;
}

std::string Duration(double seconds) {
    const int s = static_cast<int>(std::max(0.0, seconds));
    char buf[24];
    if (s >= 3600) std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
    return buf;
}

// The first row to show so that `selected` stays in the middle where it can.
size_t FirstRow(size_t selected, size_t count, size_t visible) {
    if (count <= visible) return 0;
    const size_t half = visible / 2;
    return std::min(selected > half ? selected - half : 0, count - visible);
}

Color StatusColor(const std::string& status) {
    return status.rfind("ONLINE", 0) == 0 ? kGreen : status == "CONNECTING" ? kDim : kRed;
}

} // namespace

bool HomeShelf::Picture(core::Compositor& comp, const std::string& url, float x, float y, float w, float h, float alpha) {
    if (url.empty()) return false;
    if (comp.DrawImage(url, x, y, w, h, alpha)) return true;
    if (const auto image = images_.Take(url)) {
        comp.UploadImage(url, image->rgba.data(), image->width, image->height);
        return comp.DrawImage(url, x, y, w, h, alpha);
    }
    return false;
}

void HomeShelf::RenderHeader(core::Compositor& comp) {
    Text("BRIANSSOFTWARETVOS " BTVOS_VERSION, kMargin, 24.0f, 2.4f, kDim);
    TextRight(Clock(), comp.Width() - kMargin, 22.0f, 3.0f, kWhite);
}

void HomeShelf::RenderProgress(core::Compositor& comp, float x, float y, float w) {
    const double length = media_.Duration(), at = media_.Position();
    if (length <= 0.0) {
        Text(media_.State() == PlaybackState::Opening ? "" : "LIVE  " + Duration(at), x, y, 2.0f, kSoft);
        return;
    }
    const std::string left = Duration(at), right = Duration(length);
    const float pad = 112.0f;
    Text(left, x, y, 2.0f, kSoft);
    TextRight(right, x + w, y, 2.0f, kSoft);
    comp.DrawRect(x + pad, y + 4.0f, w - pad * 2.0f, 6.0f, 0.30f, 0.34f, 0.42f, 0.9f);
    comp.DrawRect(x + pad, y + 4.0f, (w - pad * 2.0f) * static_cast<float>(std::clamp(at / length, 0.0, 1.0)), 6.0f, 0.22f, 0.88f, 0.48f);
}

void HomeShelf::RenderMeters(core::Compositor& comp, float x, float y, float w, float h, float label_scale) {
    const auto levels = audio_.GetChannelLevels();
    const float slot = w / static_cast<float>(kNumChannels);
    const float bar_w = slot * 0.74f;
    const float bar_h = h - label_scale * 7.0f - 8.0f;
    for (size_t i = 0; i < kNumChannels; ++i) {
        const float bx = x + static_cast<float>(i) * slot;
        // Decibels from -48 to 0, which is how loudness is heard.
        const float db = levels[i] > 0.0f ? 20.0f * std::log10(levels[i]) : -96.0f;
        const float lvl = std::clamp(1.0f + db / 48.0f, 0.0f, 1.0f);
        comp.DrawRect(bx, y, bar_w, bar_h, 0.13f, 0.17f, 0.24f, 0.85f);
        const bool hot = lvl > 0.94f, warm = lvl > 0.80f;
        comp.DrawRect(bx, y + bar_h * (1.0f - lvl), bar_w, bar_h * lvl, warm ? 0.95f : 0.18f, hot ? 0.30f : warm ? 0.80f : 0.88f, warm ? 0.22f : 0.48f);
        const std::string label(media::kChannelLabels[i]);
        Text(label, bx + (bar_w - FontRenderer::MeasureWidth(label, label_scale)) * 0.5f, y + bar_h + 8.0f, label_scale, kSoft);
    }
}

void HomeShelf::Render(core::Compositor& comp) {
    if (screen_ == ActiveScreen::Aerial) {
        RenderAerial(comp);
    } else if (media_.IsFullscreen() && media_.HasMedia()) {
        RenderPlayer(comp);
    } else {
        switch (screen_) {
            case ActiveScreen::Guide: RenderHeader(comp); RenderGuide(comp); break;
            case ActiveScreen::Settings: RenderHeader(comp); RenderSettings(comp); break;
            case ActiveScreen::Games: RenderHeader(comp); RenderGames(comp); break;
            case ActiveScreen::Music: RenderHeader(comp); RenderMusic(comp); break;
            default: RenderHome(comp); RenderHeader(comp); break;
        }
    }
    RenderVolume(comp);
    RenderControlCenter(comp);
    RenderMessage(comp);
}

void HomeShelf::RenderHome(core::Compositor& comp) {
    const float sw = comp.Width();
    const auto* now = grid_.CurrentItem();
    const float hero_y = 62.0f, hero_h = 268.0f, hero_w = sw - kMargin * 2.0f;
    if (now) {
        comp.DrawRect(kMargin, hero_y, hero_w, hero_h, now->r * 0.55f, now->g * 0.55f, now->b * 0.55f);
        if (Picture(comp, now->image_url, kMargin, hero_y, hero_w, hero_h, 0.55f)) comp.DrawScrim(kMargin, hero_y, hero_w, hero_h, 0.75f);
    }
    float text_w = hero_w - 64.0f;
    if (media_.HasMedia()) {
        const float pw = 400.0f, ph = 225.0f, px = kMargin + hero_w - pw - 21.0f, py = hero_y + 21.0f;
        text_w -= pw + 24.0f;
        if (media_.HasVideo()) comp.DrawVideoFrame(px, py, pw, ph);
        else {
            comp.DrawRect(px, py, pw, ph, kPanel.r, kPanel.g, kPanel.b, 0.92f);
            RenderMeters(comp, px + 16.0f, py + 16.0f, pw - 26.0f, ph - 32.0f, 1.4f);
        }
    }
    if (now) {
        Text(now->title, kMargin + 32.0f, hero_y + 40.0f, 5.0f, kWhite, text_w);
        Text(now->subtitle, kMargin + 32.0f, hero_y + 96.0f, 2.6f, kSoft, text_w);
    }
    if (media_.HasMedia()) {
        const bool failed = media_.State() == PlaybackState::Failed;
        Text(media_.StatusLine(), kMargin + 32.0f, hero_y + hero_h - 82.0f, 2.0f, failed ? kRed : kGreen, text_w);
        if (!failed) RenderProgress(comp, kMargin + 32.0f, hero_y + hero_h - 46.0f, std::min(text_w, 640.0f));
        else Text("SPACE: TRY AGAIN   BACKSPACE: DISMISS", kMargin + 32.0f, hero_y + hero_h - 46.0f, 1.8f, kSoft, text_w);
    } else {
        const std::string problem = audio_.OutputProblem();
        Text(problem.empty() ? "SOUND: " + audio_.ActiveOutput().label : "SOUND PROBLEM: " + problem,
             kMargin + 32.0f, hero_y + hero_h - 46.0f, 2.0f, problem.empty() ? kSoft : kRed, text_w);
    }

    const float top = hero_y + hero_h + 12.0f;
    comp.PushClip(0.0f, top, sw, comp.Height() - top - 40.0f);
    const auto& shelves = grid_.Shelves();
    for (size_t s = 0; s < shelves.size(); ++s) {
        const auto& shelf = shelves[s];
        const float y = top + 18.0f + static_cast<float>(s) * core::FocusGrid::kShelfPitch - grid_.ScrollOffsetY();
        if (y > comp.Height() || y + core::FocusGrid::kShelfPitch < top) continue;
        Text(shelf.category, kMargin, y, 2.4f, kSoft);
        for (int pass = 0; pass < 2; ++pass) { // the focused card last, on top of its neighbours
            for (size_t i = 0; i < shelf.items.size(); ++i) {
                const bool focused = s == grid_.ActiveShelfIndex() && i == shelf.active_index;
                if (focused != (pass == 1)) continue;
                const auto& item = shelf.items[i];
                const float w = 312.0f * item.focus_scale, h = 164.0f * item.focus_scale;
                const float x = kMargin + static_cast<float>(i) * core::FocusGrid::kCardPitch - shelf.scroll_offset_x - (w - 312.0f) * 0.5f;
                const float cy = y + 36.0f - (h - 164.0f) * 0.5f;
                if (x > sw || x + w < 0.0f) continue;
                comp.DrawRoundedCard(x, cy, w, h, item.r, item.g, item.b, focused);
                if (Picture(comp, item.image_url, x, cy, w, h, 1.0f)) comp.DrawScrim(x, cy + h * 0.35f, w, h * 0.65f, 0.9f);
                Text(item.title, x + 16.0f, cy + h - 32.0f, 2.2f, kWhite, w - 32.0f);
            }
        }
    }
    comp.PopClip();
    Text("ARROWS: MOVE   ENTER: OPEN   BACKSPACE: BACK   M: CONTROL CENTER", kMargin, comp.Height() - 28.0f, 1.7f, kDim);
}

void HomeShelf::RenderPlayer(core::Compositor& comp) {
    const float sw = comp.Width(), sh = comp.Height();
    comp.DrawVideoFrame(0.0f, 0.0f, sw, sh);
    const PlaybackState state = media_.State();
    if (state == PlaybackState::Opening) {
        Text(media_.StatusLine(), kMargin, sh * 0.5f, 3.0f, kWhite, sw - kMargin * 2.0f);
    }
    if (hud_timer_ <= 0.0f && state == PlaybackState::Playing) return;
    comp.DrawScrim(0.0f, sh - 220.0f, sw, 220.0f, 0.92f);
    Text(media_.StatusLine(), kMargin, sh - 128.0f, 3.0f, kWhite, sw - 600.0f);
    RenderProgress(comp, kMargin, sh - 82.0f, sw - 600.0f);
    Text("ENTER: PAUSE   LEFT/RIGHT: 10 SECONDS   F: SHRINK   -/+: VOLUME   DECODER: " + media_.DecoderName(),
         kMargin, sh - 42.0f, 1.7f, kDim, sw - 600.0f);
    RenderMeters(comp, sw - 470.0f, sh - 136.0f, 416.0f, 108.0f, 1.4f);
}

void HomeShelf::RenderMusic(core::Compositor& comp) {
    const float sw = comp.Width(), sh = comp.Height();
    const float list_w = (sw - kMargin * 2.0f) * 0.46f, stage_x = kMargin + list_w + 32.0f, stage_w = sw - kMargin - stage_x;
    Text("BRIANSSTREAMINGMUSIC", kMargin, 74.0f, 3.4f, kGreen);
    Text(shown_.music_status + "  AT  " + settings_.services.music, kMargin, 112.0f, 1.8f, StatusColor(shown_.music_status), list_w);

    constexpr size_t kVisible = 10;
    const auto& tracks = shown_.tracks;
    const size_t first = FirstRow(selected_track_, tracks.size(), kVisible);
    for (size_t i = first; i < std::min(tracks.size(), first + kVisible); ++i) {
        const auto& t = tracks[i];
        const float y = 146.0f + static_cast<float>(i - first) * 68.0f;
        const bool focused = i == selected_track_, playing = t.id == playing_track_;
        comp.DrawRoundedCard(kMargin + 6.0f, y, list_w - 12.0f, 58.0f, focused ? 0.13f : 0.09f, focused ? 0.30f : 0.12f, focused ? 0.24f : 0.18f, focused);
        if (!Picture(comp, t.image_url, kMargin + 12.0f, y + 5.0f, 48.0f, 48.0f, 1.0f)) comp.DrawRect(kMargin + 12.0f, y + 5.0f, 48.0f, 48.0f, 0.16f, 0.42f, 0.30f);
        Text(t.title, kMargin + 74.0f, y + 11.0f, 2.2f, playing ? kGreen : kWhite, list_w - 210.0f);
        Text(t.detail, kMargin + 74.0f, y + 36.0f, 1.7f, kDim, list_w - 210.0f);
        TextRight(Duration(t.seconds), kMargin + list_w - 24.0f, y + 22.0f, 2.0f, kSoft);
    }
    if (tracks.empty()) {
        Text("NOTHING TO PLAY YET", kMargin, 170.0f, 2.6f, kSoft, list_w);
        Text("START THE MUSIC SERVER AND UPLOAD A TRACK,", kMargin, 212.0f, 1.8f, kDim, list_w);
        Text("OR SET MUSIC_URL IN SETTINGS.CONF.", kMargin, 236.0f, 1.8f, kDim, list_w);
    }

    comp.DrawRect(stage_x, 74.0f, stage_w, sh - 138.0f, kPanel.r, kPanel.g, kPanel.b);
    Text(media_.HasMedia() ? media_.Title() : "PICK A TRACK", stage_x + 28.0f, 104.0f, 3.4f, kWhite, stage_w - 56.0f);
    const bool failed = media_.State() == PlaybackState::Failed;
    const std::string problem = audio_.OutputProblem();
    if (failed) Text(media_.Error(), stage_x + 28.0f, 144.0f, 2.0f, kRed, stage_w - 56.0f);
    else if (!problem.empty()) Text("SOUND PROBLEM: " + problem, stage_x + 28.0f, 144.0f, 2.0f, kRed, stage_w - 56.0f);
    else Text((media_.State() == PlaybackState::Paused ? "PAUSED  " : "") + audio_.ActiveOutput().label, stage_x + 28.0f, 144.0f, 2.0f, kSoft, stage_w - 56.0f);
    RenderMeters(comp, stage_x + 28.0f, 186.0f, stage_w - 46.0f, sh - 336.0f, 1.8f);
    if (media_.HasMedia() && !failed) RenderProgress(comp, stage_x + 28.0f, sh - 112.0f, stage_w - 56.0f);
    Text("UP/DOWN: CHOOSE   ENTER: PLAY OR PAUSE   LEFT/RIGHT: 10 SECONDS   O: OUTPUT   BACKSPACE: HOME", kMargin, sh - 28.0f, 1.7f, kDim);
}

void HomeShelf::RenderGuide(core::Compositor& comp) {
    const float sw = comp.Width(), sh = comp.Height();
    const float list_w = (sw - kMargin * 2.0f) * 0.54f, side_x = kMargin + list_w + 32.0f, side_w = sw - kMargin - side_x;
    Text("BRIANSFREESPEECHPLACE", kMargin, 74.0f, 3.4f, {0.45f, 0.82f, 1.0f});
    Text("CHANNELS", kMargin, 112.0f, 1.8f, kDim);

    constexpr size_t kVisible = 10;
    const size_t first = FirstRow(selected_channel_, guide_.size(), kVisible);
    for (size_t i = first; i < std::min(guide_.size(), first + kVisible); ++i) {
        const auto& c = guide_[i];
        const float y = 146.0f + static_cast<float>(i - first) * 68.0f;
        const bool focused = i == selected_channel_, on = media_.HasMedia() && media_.Uri() == c.stream_url;
        comp.DrawRoundedCard(kMargin + 6.0f, y, list_w - 12.0f, 58.0f, focused ? 0.14f : 0.09f, focused ? 0.28f : 0.12f, focused ? 0.44f : 0.18f, focused);
        Text(c.number, kMargin + 24.0f, y + 21.0f, 2.2f, kSoft, 84.0f);
        Text(c.name, kMargin + 118.0f, y + 21.0f, 2.2f, on ? kGreen : kWhite, list_w - 290.0f);
        TextRight(c.group, kMargin + list_w - 24.0f, y + 22.0f, 1.8f, kDim, 130.0f);
    }
    if (guide_.empty()) {
        Text("NO CHANNELS YET", kMargin, 170.0f, 2.6f, kSoft, list_w);
        Text("PUT AN IPTV PLAYLIST AT ~/.CONFIG/BTVOS/CHANNELS.M3U AND PRESS R.", kMargin, 212.0f, 1.8f, kDim, list_w);
        Text("FILMS AND MUSIC FROM YOUR SERVERS APPEAR HERE TOO.", kMargin, 236.0f, 1.8f, kDim, list_w);
    }

    const float video_h = side_w * 9.0f / 16.0f;
    if (media_.HasMedia() && !media_.HasVideo() && media_.State() != PlaybackState::Failed) {
        comp.DrawRect(side_x, 74.0f, side_w, video_h, kPanel.r, kPanel.g, kPanel.b);
        RenderMeters(comp, side_x + 24.0f, 98.0f, side_w - 40.0f, video_h - 48.0f, 1.6f);
    } else if (media_.HasMedia()) {
        comp.DrawVideoFrame(side_x, 74.0f, side_w, video_h);
    } else {
        comp.DrawRect(side_x, 74.0f, side_w, video_h, kPanel.r, kPanel.g, kPanel.b);
        Text("ENTER TUNES IN", side_x + 28.0f, 74.0f + video_h * 0.5f, 2.2f, kDim);
    }
    const bool failed = media_.State() == PlaybackState::Failed;
    if (media_.HasMedia()) Text(media_.StatusLine(), side_x, 74.0f + video_h + 14.0f, 1.8f, failed ? kRed : kGreen, side_w);

    const float feed_y = 74.0f + video_h + 46.0f, feed_h = sh - 52.0f - feed_y;
    comp.DrawRect(side_x, feed_y, side_w, feed_h, kPanel.r, kPanel.g, kPanel.b);
    Text("SIGNED FEED  " + shown_.bfsp_status, side_x + 18.0f, feed_y + 14.0f, 1.8f, StatusColor(shown_.bfsp_status), side_w - 36.0f);
    float y = feed_y + 44.0f;
    for (size_t i = first_post_; i < shown_.posts.size() && y + 46.0f < feed_y + feed_h; ++i) {
        const auto& p = shown_.posts[i];
        using Signature = net::BfspFeedPost::Signature;
        const char* mark = p.signature == Signature::Valid ? "SIGNED" : p.signature == Signature::Invalid ? "BAD SIGNATURE" : "NOT CHECKED";
        const Color tint = p.signature == Signature::Valid ? kGreen : p.signature == Signature::Invalid ? kRed : kDim;
        Text(p.post_id + "  " + p.author_pubkey.substr(0, 12), side_x + 18.0f, y, 1.6f, kDim, side_w - 200.0f);
        TextRight(mark, side_x + side_w - 18.0f, y, 1.6f, tint);
        // Up to three lines, broken at spaces.
        std::string rest = FontRenderer::Fold(p.content);
        const size_t per_line = static_cast<size_t>((side_w - 36.0f) / (6.0f * 1.9f));
        y += 20.0f;
        for (int line = 0; line < 3 && !rest.empty() && y + 14.0f < feed_y + feed_h; ++line, y += 20.0f) {
            size_t cut = rest.size() <= per_line ? rest.size() : rest.rfind(' ', per_line);
            if (cut == std::string::npos || cut == 0) cut = per_line;
            Text(line == 2 ? rest : rest.substr(0, cut), side_x + 18.0f, y, 1.9f, kWhite, side_w - 36.0f);
            rest.erase(0, std::min(rest.size(), cut + 1));
        }
        y += 14.0f;
    }
    Text("UP/DOWN: CHANNEL   ENTER: TUNE   LEFT/RIGHT: FEED   R: REFRESH   BACKSPACE: HOME", kMargin, sh - 28.0f, 1.7f, kDim);
}

void HomeShelf::RenderGames(core::Compositor& comp) {
    const float sw = comp.Width(), sh = comp.Height();
    Text("BRIANSGAMEENGINE", kMargin, 74.0f, 3.4f, {0.40f, 0.76f, 1.0f});
    if (games_.empty()) {
        Text("NO GAMES FOUND", kMargin, 180.0f, 2.8f, kSoft);
        Text("BUILD BRIANSGAMEENGINE IN ~/DOCUMENTS/GITHUB/BRIANSGAMEENGINE, SET BTVOS_GAME_ENGINE_DIR,", kMargin, 226.0f, 1.9f, kDim, sw - kMargin * 2.0f);
        Text("OR LIST ANY GAME IN ~/.CONFIG/BTVOS/GAMES.CONF:  ID | TITLE | GENRE | PROGRAM | ARGUMENT", kMargin, 252.0f, 1.9f, kDim, sw - kMargin * 2.0f);
    }
    const float card_w = 440.0f, card_h = 420.0f, pitch = 472.0f;
    const auto visible = static_cast<size_t>(std::max(1.0f, (sw - kMargin * 2.0f + 32.0f) / pitch));
    const size_t first = FirstRow(selected_game_, games_.size(), visible);
    for (size_t i = first; i < std::min(games_.size(), first + visible); ++i) {
        const auto& g = games_[i];
        const bool focused = i == selected_game_, ready = g.missing.empty();
        const float x = kMargin + 6.0f + static_cast<float>(i - first) * pitch, y = 170.0f, dim = ready ? 1.0f : 0.45f;
        comp.DrawRoundedCard(x, y, card_w, card_h, 0.16f * dim, 0.36f * dim, 0.72f * dim, focused);
        Text(g.title, x + 24.0f, y + 34.0f, 3.0f, kWhite, card_w - 48.0f);
        Text(g.genre, x + 24.0f, y + 74.0f, 1.9f, kSoft, card_w - 48.0f);
        Text(!ready ? "NOT INSTALLED" : focused ? "ENTER TO PLAY" : "READY", x + 24.0f, y + card_h - 40.0f, 2.0f, ready ? kGreen : kRed);
    }
    if (GameRunning()) Text("RUNNING: " + game_title_, kMargin, sh - 90.0f, 2.6f, kGreen, sw - kMargin * 2.0f);
    else if (selected_game_ < games_.size()) Text(games_[selected_game_].missing, kMargin, sh - 90.0f, 1.9f, kRed, sw - kMargin * 2.0f);
    Text("LEFT/RIGHT: CHOOSE   ENTER: PLAY   BACKSPACE: HOME", kMargin, sh - 28.0f, 1.7f, kDim);
}

void HomeShelf::RenderSettings(core::Compositor& comp) {
    const float sw = comp.Width(), sh = comp.Height(), w = sw - kMargin * 2.0f;
    Text("SETTINGS", kMargin, 74.0f, 3.4f, kWhite);
    const std::array<std::pair<std::string, std::string>, 6> rows = {{
        {"SCREEN", kDisplayLabels[settings_.display_mode]},
        {"SOUND OUTPUT", audio_.ActiveOutput().label},
        {"WIRELESS SURROUND ADDRESS", settings_.surround_hosts[settings_.surround_host_idx]},
        {"WIRELESS SURROUND PORT", std::to_string(settings_.udp_port)},
        {"SCREENSAVER AFTER", kAerialLabels[settings_.aerial_timeout_idx]},
        {"WATCH AS A REMOTE", settings_.watch_remote ? "ON, FOR ANYONE ON THIS NETWORK" : "OFF"}
    }};
    for (size_t i = 0; i < rows.size(); ++i) {
        const float y = 130.0f + static_cast<float>(i) * 58.0f;
        const bool focused = i == settings_row_;
        comp.DrawRoundedCard(kMargin + 6.0f, y, w - 12.0f, 48.0f, focused ? 0.14f : 0.09f, focused ? 0.28f : 0.12f, focused ? 0.40f : 0.18f, focused);
        Text(rows[i].first, kMargin + 30.0f, y + 16.0f, 2.3f, kWhite);
        TextRight(focused ? "< " + rows[i].second + " >" : rows[i].second, kMargin + w - 30.0f, y + 16.0f, 2.3f, kGreen, w * 0.55f);
    }
    comp.DrawRect(kMargin, 484.0f, w, 340.0f, kPanel.r, kPanel.g, kPanel.b);
    const std::string problem = audio_.OutputProblem();
    struct Line { std::string what, value; Color color; };
    const std::array<Line, 7> lines = {{
        {"BRIANSFLIX", settings_.services.flix + "   " + shown_.flix_status, StatusColor(shown_.flix_status)},
        {"MUSIC", settings_.services.music + "   " + shown_.music_status, StatusColor(shown_.music_status)},
        {"FREESPEECHPLACE", settings_.services.bfsp + "   " + shown_.bfsp_status, StatusColor(shown_.bfsp_status)},
        {"NETWORK", network_status_, kSoft},
        {"SOUND", problem.empty() ? "WORKING   " + std::to_string(audio_.PacketsSent()) + " PACKETS SENT" : problem, problem.empty() ? kGreen : kRed},
        {"VIDEO DECODER", media_.DecoderName(), kSoft},
        {"VERSION", "BRIANSSOFTWARETVOS " BTVOS_VERSION "   GNU AGPL-3.0-OR-LATER", kSoft}
    }};
    for (size_t i = 0; i < lines.size(); ++i) {
        const float y = 508.0f + static_cast<float>(i) * 44.0f;
        Text(lines[i].what, kMargin + 30.0f, y, 2.0f, kDim);
        Text(lines[i].value, kMargin + 290.0f, y, 2.0f, lines[i].color, w - 320.0f);
    }
    Text("SERVER ADDRESSES ARE IN ~/.CONFIG/BTVOS/SETTINGS.CONF     LEFT/RIGHT: CHANGE   BACKSPACE: HOME", kMargin, sh - 28.0f, 1.7f, kDim);
}

void HomeShelf::RenderAerial(core::Compositor& comp) {
    const float sw = comp.Width(), sh = comp.Height();
    comp.DrawRect(0.0f, 0.0f, sw, sh, 0.01f, 0.02f, 0.04f);
    for (int i = 0; i < 90; ++i) {
        const float fi = static_cast<float>(i);
        const float x = std::fmod(fi * 173.0f + anim_time_ * (6.0f + static_cast<float>((i * 19) % 22)), sw);
        const float y = std::fmod(fi * 97.0f + std::sin(anim_time_ * 0.2f + fi) * 18.0f + sh, sh);
        const float size = i % 4 == 0 ? 3.6f : 2.2f;
        comp.DrawRect(x, y, size, size, 0.72f, 0.86f, 1.0f, 0.35f + 0.55f * std::fabs(std::sin(anim_time_ * 0.8f + fi)));
    }
    const float cx = sw * 0.55f + std::sin(anim_time_ * 0.11f) * 160.0f, cy = sh * 0.44f + std::cos(anim_time_ * 0.09f) * 60.0f;
    comp.DrawRect(cx - 7.0f, cy - 7.0f, 14.0f, 14.0f, 1.0f, 0.86f, 0.52f);
    for (int ring = 1; ring <= 6; ++ring) {
        const float fr = static_cast<float>(ring);
        for (int seg = 0; seg < 72; ++seg) {
            const float a = static_cast<float>(seg) / 72.0f * 6.28318f;
            comp.DrawRect(cx + std::cos(a) * 82.0f * fr, cy + std::sin(a) * 34.0f * fr, 2.2f, 2.2f, 0.20f, 0.48f, 0.80f, 0.45f);
        }
        const float a = anim_time_ * (0.55f / (fr * std::sqrt(fr))) + fr * 2.1f; // Kepler's third law
        const float size = 7.0f + 2.0f * static_cast<float>(ring % 3);
        comp.DrawRect(cx + std::cos(a) * 82.0f * fr - size * 0.5f, cy + std::sin(a) * 34.0f * fr - size * 0.5f, size, size,
                      0.35f + 0.10f * fr, 0.75f, 1.0f - 0.08f * fr);
    }
    // The clock drifts, so that it never burns into the panel.
    const float dx = std::sin(anim_time_ * 0.03f) * 30.0f, dy = std::cos(anim_time_ * 0.023f) * 16.0f;
    Text(Clock(), kMargin + 30.0f + dx, sh - 140.0f + dy, 7.0f, kWhite, sw, 0.9f);
    if (media_.HasMedia()) Text(media_.StatusLine(), kMargin + 30.0f + dx, sh - 66.0f + dy, 2.0f, kDim, sw - 260.0f);
}

void HomeShelf::RenderVolume(core::Compositor& comp) {
    if (volume_timer_ <= 0.0f) return;
    const float w = 600.0f, h = 232.0f, x = (comp.Width() - w) * 0.5f, y = 90.0f, fade = std::min(1.0f, volume_timer_ * 2.5f);
    comp.DrawRect(x, y, w, h, 0.05f, 0.07f, 0.12f, 0.96f * fade);
    Text("VOLUME " + std::to_string(static_cast<int>(std::lround(audio_.Volume() * 100.0f))) + "%", x + 28.0f, y + 26.0f, 2.8f, kWhite, w, fade);
    comp.DrawRect(x + 28.0f, y + 64.0f, w - 56.0f, 14.0f, 0.18f, 0.22f, 0.30f, fade);
    comp.DrawRect(x + 28.0f, y + 64.0f, (w - 56.0f) * audio_.Volume(), 14.0f, 0.22f, 0.88f, 0.48f, fade);
    for (size_t i = 0; i < audio_.Outputs().size(); ++i) {
        const bool on = i == audio_.ActiveOutputIndex();
        Text((on ? "> " : "  ") + audio_.Outputs()[i].label, x + 28.0f, y + 106.0f + static_cast<float>(i) * 32.0f, 2.1f, on ? kGreen : kSoft, w - 56.0f, fade);
    }
    const std::string problem = audio_.OutputProblem();
    if (!problem.empty()) Text(problem, x + 28.0f, y + h - 24.0f, 1.6f, kRed, w - 56.0f, fade);
}

void HomeShelf::RenderControlCenter(core::Compositor& comp) {
    if (!control_center_open_) return;
    const float sw = comp.Width(), sh = comp.Height(), w = 560.0f, x = sw - w - 40.0f, y = 40.0f, h = sh - 80.0f;
    comp.DrawRect(0.0f, 0.0f, sw, sh, 0.01f, 0.02f, 0.04f, 0.65f);
    comp.DrawRect(x, y, w, h, 0.05f, 0.07f, 0.12f, 0.98f);
    Text("CONTROL CENTER", x + 30.0f, y + 30.0f, 3.0f, kWhite);
    TextRight(Clock(), x + w - 30.0f, y + 32.0f, 2.4f, kSoft);
    Text("NETWORK: " + network_status_, x + 30.0f, y + 74.0f, 1.8f, kSoft, w - 60.0f);

    const auto zones = audio_.GetDiscoveredZones();
    std::string zone = "ALL ZONES";
    for (const auto& z : zones) {
        if (z.name == control_zone_) zone = z.name + (z.muted ? " MUTED" : " " + std::to_string(static_cast<int>(std::lround(z.gain * 100.0f))) + "%");
    }
    Text(zones.empty() ? "SURROUND ZONES: NONE HEARD" : "SURROUND ZONES: " + std::to_string(zones.size()), x + 30.0f, y + 102.0f, 1.8f, zones.empty() ? kDim : kGreen, w - 60.0f);

    const int sweep = audio_.SweepChannel();
    const std::array<std::string, kControlRows> rows = {{
        "SOUND: " + audio_.ActiveOutput().label,
        "ZONE: < " + zone + " >",
        "MUTE OR UNMUTE ZONE",
        "ZONE VOLUME: < -10%  +10% >",
        sweep >= 0 ? "TESTING SPEAKER " + std::string(media::kChannelLabels[static_cast<size_t>(sweep)]) : std::string("SPEAKER TEST"),
        "SCREENSAVER",
        "SETTINGS",
        "TURN OFF"
    }};
    for (size_t i = 0; i < rows.size(); ++i) {
        const float ry = y + 146.0f + static_cast<float>(i) * 70.0f;
        const bool focused = i == control_row_, off = i + 1 == rows.size();
        comp.DrawRoundedCard(x + 24.0f, ry, w - 48.0f, 56.0f, focused ? (off ? 0.62f : 0.14f) : 0.10f, focused ? (off ? 0.16f : 0.32f) : 0.14f, focused ? (off ? 0.20f : 0.44f) : 0.21f, focused);
        Text(rows[i], x + 46.0f, ry + 20.0f, 2.1f, kWhite, w - 92.0f);
    }
    Text("ENTER: DO IT   M: CLOSE", x + 30.0f, y + h - 34.0f, 1.7f, kDim);
}

void HomeShelf::RenderMessage(core::Compositor& comp) {
    if (message_timer_ <= 0.0f) return;
    const float fade = std::min(1.0f, message_timer_ * 3.0f), most = comp.Width() - 240.0f;
    const std::string text = FontRenderer::Fit(message_, 2.2f, most);
    const float w = FontRenderer::MeasureWidth(text, 2.2f) + 56.0f, x = (comp.Width() - w) * 0.5f, y = comp.Height() - 128.0f;
    comp.DrawRect(x, y, w, 58.0f, 0.12f, 0.15f, 0.22f, 0.97f * fade);
    comp.DrawRect(x, y, 6.0f, 58.0f, 0.95f, 0.72f, 0.28f, fade);
    Text(text, x + 28.0f, y + 21.0f, 2.2f, kWhite, most, fade);
}

} // namespace btvos::ui
