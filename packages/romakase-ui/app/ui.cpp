#include "ui.hpp"
#include "launcher.hpp"
#include "webdrop_auth.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <utility>

namespace fs = std::filesystem;

namespace rk {

namespace {

constexpr float kHintY = 1012.0f;

// Overlays
constexpr float kHeaderH = 88.0f;
constexpr float kFooterY = 980.0f;
constexpr double kScreensaverSeconds = 600.0;

constexpr int kOskRows = 5;
constexpr const char* kOskLower[4] = {
    "1234567890-=",
    "qwertyuiop[]",
    "asdfghjkl;'/",
    "zxcvbnm,._@#",
};
constexpr const char* kOskUpper[4] = {
    "!@#$%^&*()_+",
    "QWERTYUIOP{}",
    "ASDFGHJKL:\"?",
    "ZXCVBNM<>~`\\",
};
constexpr const char* kOskActionLabels[5] = {"SHIFT", "SPACE", "DEL", nullptr, "CANCEL"};
constexpr size_t kOskMaxText = 63;
constexpr size_t kMaxProfileName = 12;
constexpr size_t kMinPassword = 8; // romakase-access has the same limits

constexpr size_t kPinDigits = 4;
constexpr const char* kPinKeys[4][3] = {{"1", "2", "3"}, {"4", "5", "6"}, {"7", "8", "9"}, {"DEL", "0", "OK"}};
constexpr int kPinTries = 5;
constexpr double kPinBlockSeconds = 30.0;

// The choices for the play time of a day in kids mode. 0 is no limit.
constexpr int kKidsMinutes[] = {0, 15, 30, 45, 60, 90, 120, 180};

constexpr int kWelcomeSteps = 4;

constexpr int kSearchKeyRows = 5;
constexpr size_t kSearchMaxText = 32;
constexpr const char* kSearchKeys[4] = {
    "1234567890",
    "qwertyuiop",
    "asdfghjkl-",
    "zxcvbnm.'!",
};
constexpr const char* kSearchActionLabels[4] = {"SPACE", "DEL", "CLEAR", "RESULTS"};

float screen_margin(float vw) { return vw < kWideMin ? 54.0f : 64.0f; }

bool is_on(const std::string& value) {
    return value == "1" || value == "true" || value == "yes" || value == "on";
}

std::string lowercase_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

constexpr const char* kPad[] = {
    "..###.....###..", ".#############.", ".##.#######.##.", "##...####.#####",
    "###.#######.###", "#####.....#####", "####.......####", ".##.........##."
};
constexpr const char* kArrow[] = {
    "##......", "####....", "######..", "########", "########", "######..", "####....", "##......"
};
constexpr const char* kArrowLeft[] = {
    "......##", "....####", "..######", "########", "########", "..######", "....####", "......##"
};
// Fill a rectangle with an image and crop what does not fit.
void draw_cover(GlRenderer& renderer, const Texture& tex, float x, float y, float w, float h,
                float focus_y, Color tint) {
    if (!tex.id || tex.width <= 0 || tex.height <= 0) return;
    const float box = w / h;
    const float image = static_cast<float>(tex.width) / static_cast<float>(tex.height);
    const float u = std::min(1.0f, box / image);
    const float v = std::min(1.0f, image / box);
    const float u0 = (1.0f - u) * 0.5f;
    const float v0 = std::clamp(focus_y - v * 0.5f, 0.0f, 1.0f - v);
    renderer.draw_texture(tex.id, x, y, w, h, tint, u0, v0, u0 + u, v0 + v);
}

// The accent outline of the focused card, with a gap in the ground color.
void draw_card_ring(GlRenderer& renderer, float cx, float cy, float w, float h, float strength,
                    const Scheme& sc) {
    if (strength <= 0.01f) return;
    const float outer = 28.0f * strength, gap = 16.0f * strength;
    renderer.draw_parallelogram(0, 0, 0, cx, cy, w + outer, h + outer, 0, 0, 1, 1, 1, 0, sc.accent, sc.accent);
    renderer.draw_parallelogram(0, 0, 0, cx, cy, w + gap, h + gap, 0, 0, 1, 1, 1, 0, sc.bg, sc.bg);
}

} // namespace

std::string local_day() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    char text[16]{};
    std::strftime(text, sizeof(text), "%Y-%m-%d", &tm);
    return text;
}

std::string count_minutes(int minutes) {
    return std::to_string(minutes) + (minutes == 1 ? " minute" : " minutes");
}

RomakaseUi::RomakaseUi(Paths paths, GlRenderer& renderer, FontManager& fonts,
                       TextureCache& textures, AudioPlayer& audio)
    : paths_(std::move(paths)), renderer_(renderer), fonts_(fonts),
      textures_(textures), audio_(audio) {}

RomakaseUi::~RomakaseUi() = default;

// A profile without own colours uses the ones of the first profile.
std::string RomakaseUi::saved_scheme() const {
    const std::string own = profile_setting("ui", "scheme");
    return own.empty() ? conf_.get("ui", "", "scheme") : own;
}

const Scheme& RomakaseUi::scheme() const {
    // The community page shows itself in the colours that the player looks at.
    if (const auto* look = selected_community_look(); look && look->kind == CommunityLook::Kind::Scheme) return look->scheme;
    return all_schemes()[static_cast<size_t>(scheme_idx_)];
}

std::string RomakaseUi::scene_path(const std::string& scene_name) const {
    return (fs::path(paths_.scenes_dir) / (scene_name + ".webp")).string();
}

std::string RomakaseUi::webdrop_url() const {
    return lan_ip_.empty() ? ("http://" + mdns_host_) : ("http://" + lan_ip_);
}

void RomakaseUi::refresh_qr() {
    mdns_host_ = get_mdns_host();
    // The page logs in with the code after the #. A browser does not send that part.
    if (webdrop_code_.empty()) webdrop_qr_ = {};
    else encode_qr_code(webdrop_url() + "/#" + webdrop_code_, webdrop_qr_);
    if (pad_code_.empty()) pad_qr_ = {};
    else encode_qr_code(webdrop_url() + "/pad#" + pad_code_, pad_qr_);
}

void RomakaseUi::refresh_access() {
    std::error_code ec;
    has_password_ = fs::exists(paths_.password_flag, ec);
    webdrop_code_.clear();
    if (std::ifstream in(paths_.webdrop_code_path); in) in >> webdrop_code_;
    pad_code_.clear();
    if (std::ifstream in(paths_.pad_code_path); in) in >> pad_code_;
    lan_ip_ = get_lan_ip();
    refresh_qr();
}

// The same rules as in romakase-system-setup.
bool RomakaseUi::system_enabled(const char* key) const {
    std::string value = conf_.get("system", "", key);
    if (value.empty() && std::string_view(key) == "webdrop.enabled") value = conf_.get("system", "", "samba.enabled");
    return value.empty() || is_on(value);
}

bool RomakaseUi::no_sleep() const {
    return is_on(conf_.get("system", "", "nosleep"));
}

// The game menu and Web Drop write the same file, so an old copy here would delete their changes.
bool RomakaseUi::save_setting(const std::string& scope, const std::string& game, const std::string& key,
                              const std::string& value) {
    conf_.load(paths_.conf_path);
    if (value.empty()) conf_.remove(scope, game, key);
    else conf_.set(scope, game, key, value);
    return save_conf();
}

bool RomakaseUi::save_conf() {
    if (conf_.save(paths_.conf_path)) return true;
    std::lock_guard<std::mutex> lock(async_mutex_);
    pending_toast_ = "Could not save romakase.conf";
    return false;
}

void RomakaseUi::load_settings(const std::string& initial_scheme_override) {
    conf_.load(paths_.conf_path);
    load_user_schemes(paths_.schemes_dir);
    profiles_ = load_profiles(conf_);
    profile_ = active_profile(conf_);

    std::string scheme_id = initial_scheme_override;
    if (scheme_id.empty()) scheme_id = saved_scheme();
    scheme_idx_ = find_scheme_index(scheme_id);

    std::string music_val = lowercase_ascii(conf_.get("ui", "", "music"));
    music_enabled_ = !(music_val == "0" || music_val == "false" || music_val == "no" || music_val == "off");
    kids_mode_ = is_on(profile_setting("kids", "enabled"));
    kids_minutes_ = std::clamp(std::atoi(profile_setting("kids", "minutes").c_str()), 0, 24 * 60);

    // On a handheld the launcher starts before romakase-system-setup sets the time zone of the
    // system. The games inherit this variable.
    const std::string zone = "/usr/share/zoneinfo/" + conf_.get("system", "", "timezone");
    std::error_code ec;
    if (fs::is_regular_file(zone, ec)) {
        setenv("TZ", (":" + zone).c_str(), 1);
        tzset();
    }
}

// Reads the history of the profile and the games, and selects the system of the last time.
void RomakaseUi::load_state() {
    state_.gamelist_history = profile_ == kMainProfile;
    state_.load(state_path());
    systems_.clear();
    rescan_library();
    if (!state_.last_system.empty()) {
        for (int i = 0; i < static_cast<int>(systems_.size()); ++i) {
            if (systems_[i].def.id == state_.last_system) {
                selected_sys_ = i;
                break;
            }
        }
    }
    rebuild_game_filter();
}

void RomakaseUi::init_library(ViewMode initial_view) {
    refresh_access();
    battery_pct_ = read_battery_percent(battery_charging_);
    load_state();
    watcher_.reset(paths_.roms_dir);

    deselect_game();
    if (initial_view == ViewMode::Gamelist && !systems_.empty()) view_ = ViewMode::Gamelist;
    details_anim_ = has_details() ? 1.0f : 0.0f;
}

void RomakaseUi::rescan_library() {
    std::string prev_sys_id;
    std::string prev_game_file;
    if (!systems_.empty() && selected_sys_ >= 0 && selected_sys_ < static_cast<int>(systems_.size())) {
        prev_sys_id = systems_[selected_sys_].def.id;
        const auto& games = systems_[selected_sys_].games;
        int sg = systems_[selected_sys_].selected_game;
        if (sg >= 0 && sg < static_cast<int>(games.size())) {
            prev_game_file = games[sg].filename;
        }
    }

    systems_ = scan_library(paths_, state_, kids_mode_);
    if (systems_.empty()) {
        selected_sys_ = 0;
        view_ = ViewMode::System;
        filtered_games_.clear();
        selected_filtered_pos_ = 0;
        return;
    }

    selected_sys_ = 0;
    for (int i = 0; i < static_cast<int>(systems_.size()); ++i) {
        if (systems_[i].def.id == prev_sys_id) {
            selected_sys_ = i;
            if (!prev_game_file.empty()) {
                for (int g = 0; g < static_cast<int>(systems_[i].games.size()); ++g) {
                    if (systems_[i].games[g].filename == prev_game_file) {
                        systems_[i].selected_game = g;
                        break;
                    }
                }
            }
            break;
        }
    }

    rebuild_game_filter();
    if (systems_[selected_sys_].def.id == "recent") view_ = ViewMode::Gamelist;
}

// Shows the system again. Continue Playing keeps its game, because it has no picture of its own.
void RomakaseUi::deselect_game() {
    const bool recent = !systems_.empty() && systems_[selected_sys_].def.id == "recent";
    view_ = recent ? ViewMode::Gamelist : ViewMode::System;
    if (favorites_only_) {
        favorites_only_ = false;
        rebuild_game_filter();
    }
}

void RomakaseUi::preload_visible_sync() {
    if (picker_ != Picker::None) textures_.get_sync(scene_path("avatars"), true, true);
    if (systems_.empty()) {
        textures_.get_sync(scene_path("sushi-bar"), true, true);
        return;
    }
    int n = static_cast<int>(systems_.size());
    for (int k = -2; k <= 4; ++k) {
        const auto& sys = systems_[wrap_index(selected_sys_ + k, n)];
        textures_.get_sync(scene_path(art_system(sys).scene), true, true);
    }
    const auto& cur = systems_[selected_sys_];
    if (view_ == ViewMode::Gamelist && !filtered_games_.empty()) {
        const int n = static_cast<int>(filtered_games_.size());
        for (int i = -std::min(n / 2, 3); i <= std::min(n / 2, 3); ++i) {
            const auto& g = cur.games[filtered_games_[wrap_index(selected_filtered_pos_ + i, n)]];
            if (!g.cover_path.empty()) textures_.get_sync(g.cover_path, false, false);
        }
    }
}

void RomakaseUi::rebuild_game_filter() {
    filtered_games_.clear();
    favorite_count_ = 0;
    selected_filtered_pos_ = 0;
    if (systems_.empty()) return;

    auto& sys = systems_[selected_sys_];
    for (int i = 0; i < static_cast<int>(sys.games.size()); ++i) {
        if (sys.games[i].favorite) ++favorite_count_;
        if (!favorites_only_ || sys.games[i].favorite) filtered_games_.push_back(i);
    }
    if (filtered_games_.empty() && favorites_only_) {
        favorites_only_ = false;
        for (int i = 0; i < static_cast<int>(sys.games.size()); ++i) filtered_games_.push_back(i);
    }
    for (int p = 0; p < static_cast<int>(filtered_games_.size()); ++p) {
        if (filtered_games_[p] == sys.selected_game) {
            selected_filtered_pos_ = p;
            return;
        }
    }
    if (!filtered_games_.empty()) sys.selected_game = filtered_games_[0];
}

void RomakaseUi::select_system(int new_index, int delta_hint) {
    if (systems_.empty()) return;
    int n = static_cast<int>(systems_.size());
    int wrapped = wrap_index(new_index, n);
    if (wrapped == selected_sys_) return;
    selected_sys_ = wrapped;
    deselect_game();
    game_anim_ = 0.0f;
    if (n > 1) {
        sys_anim_ = std::clamp(sys_anim_ + static_cast<float>(delta_hint), -2.5f, 2.5f);
        meta_alpha_ = 0.0f;
        audio_.play_sfx(SfxKind::Move);
    }
    state_.last_system = systems_[selected_sys_].def.id;
    state_dirty_ = true;
    state_dirty_since_ = last_activity_;
    rebuild_game_filter();
}

void RomakaseUi::select_game(int new_pos, int delta_hint) {
    if (systems_.empty() || filtered_games_.empty()) return;
    int n = static_cast<int>(filtered_games_.size());
    int wrapped = wrap_index(new_pos, n);
    if (wrapped == selected_filtered_pos_) return;
    selected_filtered_pos_ = wrapped;
    systems_[selected_sys_].selected_game = filtered_games_[selected_filtered_pos_];
    if (n > 1) {
        game_anim_ = std::clamp(game_anim_ + static_cast<float>(delta_hint), -2.5f, 2.5f);
        meta_alpha_ = 0.0f;
        audio_.play_sfx(SfxKind::Move);
    }
}

void RomakaseUi::launch_game(int sys_idx, int game_idx, LaunchRequest& out) {
    auto& sys = systems_[static_cast<size_t>(sys_idx)];
    const auto& g = sys.games[static_cast<size_t>(game_idx)];
    selected_sys_ = sys_idx;
    sys.selected_game = game_idx;
    view_ = ViewMode::Gamelist;
    favorites_only_ = false;
    rebuild_game_filter();
    out.system_id = g.system_id.empty() ? sys.def.id : g.system_id;
    out.rom_path = g.path;
    out.rom_filename = g.filename;
    out.from_search = true;
    audio_.play_sfx(SfxKind::Accept);
}

void RomakaseUi::open_menu() {
    menu_open_ = true;
    menu_page_ = MenuPage::Main;
    confirm_armed_ = false;
    conf_.load(paths_.conf_path);
    volume_pct_ = read_volume_percent();
    refresh_access();
    load_update_state();
    // Continue Playing is the first list, and its games come from all systems.
    const bool system = selected_game() && systems_[selected_sys_].def.id != "recent";
    menu_scope_ = system ? MenuScope::System : MenuScope::Global;
    menu_group_ = menu_cursor_ = 0;
    menu_in_rows_ = false;
    menu_slide_ = scheme_anim_ = 0.0f;
    build_menu_rows();
    audio_.play_sfx(SfxKind::Accept);
}

void RomakaseUi::close_menu() {
    if (!kids_library_.empty()) close_kids_games();
    kids_setup_ = false;
    pin_.clear();
    menu_open_ = false;
    menu_page_ = MenuPage::Main;
    confirm_armed_ = false;
    audio_.play_sfx(SfxKind::Back);
}

void RomakaseUi::build_menu_rows() {
    using Kind = MenuRowKind;
    // The rows can change under the cursor. It then stays on the same row.
    const Kind current = menu_groups_.empty() || menu_rows().empty() ? Kind::Scheme : menu_rows()[static_cast<size_t>(menu_cursor_)];
    const std::string group = menu_groups_.empty() ? "" : menu_groups_[static_cast<size_t>(menu_group_)].name;

    std::vector<Kind> sound{Kind::Music};
    if (volume_pct_ >= 0) sound.push_back(Kind::Volume);
    if (kids_mode_) {
        // The other rows change games, networks or the system. They come back after the PIN.
        menu_groups_ = {{"Colours", {Kind::Scheme}},
                        {"Sound", sound},
                        {"Connections", {Kind::PadQr}},
                        {"Players", {Kind::Profiles, Kind::Kids}},
                        {"System", {Kind::Reboot, Kind::Poweroff}}};
    } else {
        std::vector<Kind> picture, play;
        // The list of recent games has no system of its own. The scope then follows the selected game.
        if (!systems_.empty() && (systems_[selected_sys_].def.id != "recent" || !filtered_games_.empty())) play.push_back(Kind::Scope);
        // A .love game draws its own picture and saves its own progress, so only the frame rate applies to it.
        if (!scope_has_love_games()) {
            picture = {Kind::Shader, Kind::Scaling, Kind::Aspect};
            play.insert(play.end(), {Kind::Autosave, Kind::Rewind});
            // Run-ahead needs a software core. The N64 and Dreamcast cores draw with the GPU.
            if (current_scope_name() != "n64" && current_scope_name() != "dreamcast") play.push_back(Kind::Runahead);
        }
        picture.push_back(Kind::ShowFps);
        menu_groups_ = {{"Colours", {Kind::Scheme}},
                        {"Sound", sound},
                        {"Picture", picture},
                        {"Play", play},
                        {"Games", {Kind::WebDropQr, Kind::Community, Kind::Rescan}},
                        {"Connections", {Kind::PadQr, Kind::Bluetooth, Kind::Wifi, Kind::Access}},
                        {"Players", {Kind::Profiles, Kind::Kids}},
                        {"System", {Kind::Update, Kind::Developer, Kind::Reboot, Kind::Poweroff, Kind::Quit}}};
    }
    menu_group_ = menu_cursor_ = 0;
    for (size_t i = 0; i < menu_groups_.size(); ++i) {
        if (menu_groups_[i].name == group) menu_group_ = static_cast<int>(i);
    }
    const auto it = std::find(menu_rows().begin(), menu_rows().end(), current);
    if (it != menu_rows().end()) menu_cursor_ = static_cast<int>(it - menu_rows().begin());
}

void RomakaseUi::select_menu_group(MenuRowKind kind) {
    for (size_t i = 0; i < menu_groups_.size(); ++i) {
        const auto& rows = menu_groups_[i].rows;
        const auto it = std::find(rows.begin(), rows.end(), kind);
        if (it == rows.end()) continue;
        menu_group_ = static_cast<int>(i);
        menu_cursor_ = static_cast<int>(it - rows.begin());
        return;
    }
}

std::string RomakaseUi::current_scope_name() const {
    if (menu_scope_ == MenuScope::Global || systems_.empty()) return "global";
    const auto& sys = systems_[selected_sys_];
    if (sys.def.id == "recent") {
        if (!filtered_games_.empty()) return sys.games[filtered_games_[selected_filtered_pos_]].system_id;
        return "global";
    }
    return sys.def.id;
}

std::string RomakaseUi::current_scope_game() const {
    if (menu_scope_ != MenuScope::Game || systems_.empty() || filtered_games_.empty()) return {};
    return systems_[selected_sys_].games[filtered_games_[selected_filtered_pos_]].filename;
}

bool RomakaseUi::scope_has_love_games() const {
    const std::string scope = current_scope_name();
    for (const auto& def : all_systems()) {
        if (def.id == scope) return def.default_core == "love";
    }
    return false;
}

// The value that applies while the scope of the menu has no value of its own.
std::string RomakaseUi::inherited_setting(const std::string& key) const {
    std::string value;
    if (menu_scope_ == MenuScope::Game) value = conf_.get(current_scope_name(), "", key);
    if (value.empty() && menu_scope_ != MenuScope::Global) value = conf_.get("global", "", key);
    return value;
}

static std::string cycle_list(const std::vector<std::string>& opts, const std::string& cur, int dir) {
    int idx = 0;
    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        if (opts[i] == cur) { idx = i; break; }
    }
    idx = wrap_index(idx + dir, static_cast<int>(opts.size()));
    return opts[static_cast<size_t>(idx)];
}

void RomakaseUi::cycle_menu_value(MenuRowKind kind, int dir) {
    confirm_armed_ = false;
    audio_.play_sfx(SfxKind::Move);

    if (kind == MenuRowKind::Scheme) {
        scheme_idx_ = wrap_index(scheme_idx_ + dir, static_cast<int>(all_schemes().size()));
        scheme_anim_ = std::clamp(scheme_anim_ + static_cast<float>(dir), -1.0f, 1.0f);
        save_profile_setting("ui", "scheme", scheme().id);
        return;
    }
    if (kind == MenuRowKind::Music) {
        music_enabled_ = !music_enabled_;
        audio_.set_enabled(music_enabled_);
        save_setting("ui", "", "music", music_enabled_ ? "on" : "off");
        return;
    }
    if (kind == MenuRowKind::Scope) {
        const bool has_game = !systems_.empty() && !filtered_games_.empty();
        int count = has_game ? 3 : 2;
        int cur = static_cast<int>(menu_scope_);
        menu_scope_ = static_cast<MenuScope>(wrap_index(cur + dir, count));
        build_menu_rows();
        return;
    }
    if (kind == MenuRowKind::Volume) {
        if (volume_pct_ < 0) return;
        volume_pct_ = std::clamp(volume_pct_ + dir * 5, 0, 100);
        set_volume_percent(volume_pct_);
        return;
    }

    std::string scope = current_scope_name();
    std::string game = current_scope_game();
    std::string key;
    std::vector<std::string> opts;

    switch (kind) {
        case MenuRowKind::Shader:
            key = "shader";
            opts = {"", "crt", "lcd", "sharp"};
            for (auto& id : user_shaders(paths_.shaders_dir)) opts.push_back(std::move(id));
            break;
        case MenuRowKind::Scaling:  key = "scaling";  opts = {"", "integer", "fit", "stretch"}; break;
        case MenuRowKind::Aspect:   key = "aspect";   opts = {"", "core", "4:3", "16:9", "8:7", "square", "full"}; break;
        case MenuRowKind::Runahead: key = "runahead"; opts = {"", "0", "1", "2", "3", "4"}; break;
        case MenuRowKind::Rewind:   key = "rewind";   opts = {"", "false", "true"}; break;
        case MenuRowKind::Autosave: key = "autosave"; opts = {"", "true", "false"}; break;
        case MenuRowKind::ShowFps:  key = "show_fps"; opts = {"", "false", "true"}; break;
        default: return;
    }

    std::string next = cycle_list(opts, conf_.get(scope, game, key), dir);
    save_setting(scope, game, key, next);
}

std::string RomakaseUi::menu_row_label(MenuRowKind kind) const {
    switch (kind) {
        case MenuRowKind::Scheme:    return "Colour scheme";
        case MenuRowKind::Music:     return "Background music";
        case MenuRowKind::Scope:     return "Apply settings to";
        case MenuRowKind::Shader:    return "Shader";
        case MenuRowKind::Scaling:   return "Scaling";
        case MenuRowKind::Aspect:    return "Aspect ratio";
        case MenuRowKind::Runahead:  return "Run-ahead frames";
        case MenuRowKind::Rewind:    return "Rewind";
        case MenuRowKind::Autosave:  return "Auto-save";
        case MenuRowKind::ShowFps:   return "Show FPS";
        case MenuRowKind::Volume:    return "Volume";
        case MenuRowKind::Wifi:      return "Wi-Fi";
        case MenuRowKind::Bluetooth: return "Bluetooth";
        case MenuRowKind::Community: return "Community";
        case MenuRowKind::WebDropQr: return "Upload games";
        case MenuRowKind::PadQr:     return "Phone gamepad";
        case MenuRowKind::Access:    return "Remote access";
        case MenuRowKind::Profiles:  return "Profile";
        case MenuRowKind::Kids:      return "Kids mode";
        case MenuRowKind::Update:    return "System update";
        case MenuRowKind::Developer: return "Developer mode";
        case MenuRowKind::Rescan:    return "Rescan games";
        case MenuRowKind::Reboot:    return "Restart";
        case MenuRowKind::Poweroff:  return "Power off";
        case MenuRowKind::Quit:      return "Quit launcher";
    }
    return {};
}

std::string RomakaseUi::menu_row_value(MenuRowKind kind) const {
    std::string scope = current_scope_name();
    std::string game = current_scope_game();

    auto on_off = [](const std::string& v) -> std::string {
        if (v == "true") return "on";
        if (v == "false") return "off";
        return v;
    };
    auto setting = [&](const char* key) -> std::string {
        const std::string own = conf_.get(scope, game, key);
        if (!own.empty()) return on_off(own);
        const std::string inherited = inherited_setting(key);
        return inherited.empty() ? "default" : "default (" + on_off(inherited) + ")";
    };

    switch (kind) {
        case MenuRowKind::Scheme:    return scheme().label;
        case MenuRowKind::Music:     return music_enabled_ ? "on" : "off";
        case MenuRowKind::Scope:
            if (menu_scope_ == MenuScope::Global) return "All systems";
            if (menu_scope_ == MenuScope::System) return "System: " + scope;
            return "This game";
        case MenuRowKind::Shader:    return setting("shader");
        case MenuRowKind::Scaling:   return setting("scaling");
        case MenuRowKind::Aspect:    return setting("aspect");
        case MenuRowKind::Runahead:  return setting("runahead");
        case MenuRowKind::Rewind:    return setting("rewind");
        case MenuRowKind::Autosave:  return setting("autosave");
        case MenuRowKind::ShowFps:   return setting("show_fps");
        case MenuRowKind::Volume:    return std::to_string(volume_pct_) + "%";
        case MenuRowKind::Wifi:      return "Networks >";
        case MenuRowKind::Bluetooth: return "Devices >";
        case MenuRowKind::Community: return installing_ ? "Installing >" : "Browse >";
        case MenuRowKind::WebDropQr:
        case MenuRowKind::PadQr:     return "QR code >";
        case MenuRowKind::Access:    return has_password_ ? "Password, SSH >" : "Set a password >";
        case MenuRowKind::Profiles:  return profile_name() + " >";
        case MenuRowKind::Kids:      return kids_mode_ ? "on >" : "off >";
        case MenuRowKind::Update:
            if (system_update_.state == SystemUpdate::State::Installing) return std::to_string(system_update_.percent) + "% >";
            if (system_update_.state == SystemUpdate::State::Restart) return "Restart to finish >";
            if (system_update_.state == SystemUpdate::State::Available) return "New: " + system_update_.version + " >";
            return running_version_ + " >";
        case MenuRowKind::Developer: return no_sleep() ? "No sleep >" : "off >";
        case MenuRowKind::Rescan:    return "";
        case MenuRowKind::Reboot:
            return (confirm_armed_ && confirm_kind_ == kind) ? "press A again" : "";
        case MenuRowKind::Poweroff:
            return (confirm_armed_ && confirm_kind_ == kind) ? "press A again" : "";
        case MenuRowKind::Quit:
            return "";
    }
    return {};
}

// --- Async Wi-Fi & Bluetooth workers ---

void RomakaseUi::start_wifi_scan() {
    if (async_busy_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        async_status_ = "scanning networks...";
    }
    device_worker_ = std::jthread([this]() {
        auto list = wifi_scan_networks();
        {
            std::lock_guard<std::mutex> lock(async_mutex_);
            wifi_nets_ = std::move(list);
            wifi_cursor_ = 0;
            async_status_.clear();
        }
        async_busy_ = false;
    });
}

void RomakaseUi::start_wifi_connect(const std::string& ssid, const std::string& pass) {
    if (async_busy_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        async_status_ = "connecting to " + ssid + "...";
    }
    device_worker_ = std::jthread([this, ssid, pass]() {
        std::string msg;
        wifi_connect_network(ssid, pass, msg);
        auto list = wifi_scan_networks();
        std::string ip = get_lan_ip();
        {
            std::lock_guard<std::mutex> lock(async_mutex_);
            wifi_nets_ = std::move(list);
            wifi_cursor_ = 0;
            pending_ip_ = std::move(ip);
            async_status_.clear();
            pending_toast_ = msg;
        }
        async_busy_ = false;
    });
}

void RomakaseUi::start_bt_refresh(bool with_scan) {
    if (async_busy_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        async_status_ = with_scan ? "scanning bluetooth (5s)..." : "loading devices...";
    }
    device_worker_ = std::jthread([this, with_scan]() {
        if (with_scan) bt_scan_brief(5);
        auto list = bt_list_devices();
        {
            std::lock_guard<std::mutex> lock(async_mutex_);
            bt_devs_ = std::move(list);
            if (bt_cursor_ >= static_cast<int>(bt_devs_.size())) bt_cursor_ = 0;
            async_status_.clear();
        }
        async_busy_ = false;
    });
}

void RomakaseUi::start_bt_toggle(const BtDevice& dev) {
    if (async_busy_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        async_status_ = (dev.connected ? "disconnecting " : "connecting ") + dev.name + "...";
    }
    device_worker_ = std::jthread([this, dev]() {
        std::string msg;
        bt_toggle_device(dev, msg);
        auto list = bt_list_devices();
        {
            std::lock_guard<std::mutex> lock(async_mutex_);
            bt_devs_ = std::move(list);
            if (bt_cursor_ >= static_cast<int>(bt_devs_.size())) bt_cursor_ = 0;
            async_status_.clear();
            pending_toast_ = msg;
        }
        async_busy_ = false;
    });
}

void RomakaseUi::start_set_password(const std::string& current, const std::string& password) {
    if (async_busy_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        async_status_ = "setting the password...";
    }
    device_worker_ = std::jthread([this, current, password]() {
        std::string msg = set_access_password(current, password);
        {
            std::lock_guard<std::mutex> lock(async_mutex_);
            async_status_.clear();
            pending_toast_ = std::move(msg);
        }
        async_busy_ = false;
    });
}

void RomakaseUi::start_apply_settings() {
    if (async_busy_.exchange(true)) return;
    device_worker_ = std::jthread([this]() {
        apply_system_settings();
        async_busy_ = false;
    });
}

void RomakaseUi::load_update_state() {
    running_version_ = running_version(paths_);
    previous_version_ = previous_version(paths_);
    if (update_busy_ || system_update_.state == SystemUpdate::State::Installing) return;
    SystemUpdate state = read_update_state(paths_);
    if (state.state == SystemUpdate::State::Installing || state.state == SystemUpdate::State::Restart) {
        system_update_ = std::move(state);
    } else if (system_update_.state == SystemUpdate::State::Restart) {
        system_update_ = {};
    }
}

void RomakaseUi::start_update_job(std::function<SystemUpdate(std::stop_token)> job) {
    if (update_busy_.exchange(true)) return;
    update_worker_ = std::jthread([this, job = std::move(job)](std::stop_token stop) {
        SystemUpdate result = job(stop);
        {
            std::lock_guard<std::mutex> lock(async_mutex_);
            pending_update_ = std::move(result);
        }
        update_busy_ = false;
    });
}

void RomakaseUi::start_update_check() {
    if (update_busy_) return;
    system_update_ = {};
    system_update_.state = SystemUpdate::State::Checking;
    start_update_job([paths = paths_](std::stop_token stop) { return check_system_update(paths, stop); });
}

// Follows the install. It can continue while the menu is closed or while a game runs.
void RomakaseUi::poll_update(double now_sec) {
    using State = SystemUpdate::State;
    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        if (pending_update_) {
            system_update_ = std::move(*pending_update_);
            pending_update_.reset();
            previous_version_ = previous_version(paths_);
        }
    }
    if (update_busy_ || system_update_.state != State::Installing || now_sec - last_update_poll_ < 0.5) return;
    last_update_poll_ = now_sec;

    SystemUpdate now = read_update_state(paths_);
    if (now.state == State::Unknown) {
        now.state = State::Failed;
        now.error = "The update stopped. Install it again to continue.";
    }
    if (now.version.empty()) now.version = system_update_.version;
    now.size = system_update_.size;
    system_update_ = std::move(now);
    if (system_update_.state == State::Installing) return;
    previous_version_ = previous_version(paths_);
    if (!menu_open_ || menu_page_ != MenuPage::Update) {
        toast_text_ = system_update_.state == State::Restart ? "The update is installed. Restart to use it."
                                                             : "The update did not finish.";
        toast_until_ = now_sec + 5.0;
    }
}

void RomakaseUi::open_osk(OskPurpose purpose) {
    osk_purpose_ = purpose;
    osk_text_.clear();
    osk_row_ = 1;
    osk_col_ = 0;
    osk_shift_ = false;
    typing_ = false;
    menu_page_ = MenuPage::Osk;
}

size_t RomakaseUi::osk_limit() const {
    return osk_purpose_ == OskPurpose::ProfileName ? kMaxProfileName : kOskMaxText;
}

void RomakaseUi::close_osk() {
    menu_page_ = osk_purpose_ == OskPurpose::Wifi          ? MenuPage::Wifi
               : osk_purpose_ == OskPurpose::ProfileName ? MenuPage::Profiles
                                                         : MenuPage::Access;
    if (picker_ != Picker::None) close_menu();
    osk_text_.clear();
    current_password_.clear();
}

void RomakaseUi::submit_osk(double now_sec) {
    if (osk_purpose_ == OskPurpose::NewPassword && osk_text_.size() < kMinPassword) {
        toast_text_ = "Use " + std::to_string(kMinPassword) + " characters or more.";
        toast_until_ = now_sec + 2.5;
        audio_.play_sfx(SfxKind::Back);
        return;
    }
    audio_.play_sfx(SfxKind::Accept);
    if (osk_purpose_ == OskPurpose::ProfileName) {
        const std::string name = osk_text_;
        close_osk();
        save_profile_name(name, now_sec);
        return;
    }
    if (osk_purpose_ == OskPurpose::CurrentPassword) {
        current_password_ = osk_text_;
        open_osk(OskPurpose::NewPassword);
        return;
    }
    if (osk_purpose_ == OskPurpose::Wifi) start_wifi_connect(osk_ssid_, osk_text_);
    else start_set_password(current_password_, osk_text_);
    close_osk();
}

void RomakaseUi::handle_access_action(Action act) {
    constexpr int kRows = 3;
    if (act == Action::Back) { menu_page_ = MenuPage::Main; audio_.play_sfx(SfxKind::Back); return; }
    if (act == Action::Menu) { close_menu(); return; }
    if (act == Action::Up || act == Action::Down) {
        access_cursor_ = wrap_index(access_cursor_ + (act == Action::Up ? -1 : 1), kRows);
        audio_.play_sfx(SfxKind::Move);
        return;
    }
    const bool change = act == Action::Left || act == Action::Right;
    if ((act != Action::Accept && !change) || async_busy_) return;

    const auto row = static_cast<AccessRow>(access_cursor_);
    if (row == AccessRow::Password) {
        if (change) return;
        audio_.play_sfx(SfxKind::Accept);
        open_osk(has_password_ ? OskPurpose::CurrentPassword : OskPurpose::NewPassword);
        return;
    }
    const char* key = row == AccessRow::Ssh ? "ssh.enabled" : "webdrop.enabled";
    save_setting("system", "", key, system_enabled(key) ? "0" : "1");
    audio_.play_sfx(SfxKind::Move);
    start_apply_settings();
}

void RomakaseUi::handle_developer_action(Action act) {
    if (act == Action::Back) { leave_page(); return; }
    if (act == Action::Menu) { close_menu(); return; }
    if ((act != Action::Accept && act != Action::Left && act != Action::Right) || async_busy_) return;
    save_setting("system", "", "nosleep", no_sleep() ? "0" : "1");
    audio_.play_sfx(SfxKind::Move);
    start_apply_settings();
}

// Go back from a page of the menu. The introduction and the picker open single pages, so the menu then closes.
void RomakaseUi::leave_page() {
    if (welcome_open_ || picker_ != Picker::None) {
        close_menu();
        return;
    }
    menu_page_ = MenuPage::Main;
    audio_.play_sfx(SfxKind::Back);
}

// --- Kids mode ---

void RomakaseUi::open_kids() {
    kids_cursor_ = 0;
    if (kids_mode_ && !conf_.get("kids", "", "pin").empty()) open_pin(PinPurpose::Unlock);
    else menu_page_ = MenuPage::Kids;
}

void RomakaseUi::open_kids_games() {
    menu_page_ = MenuPage::KidsGames;
    kids_library_ = scan_library(paths_, state_);
    std::erase_if(kids_library_, [](const SystemLibrary& lib) { return lib.def.id == "recent"; });
    kids_picks_.clear();
    for (int s = 0; s < static_cast<int>(kids_library_.size()); ++s) {
        kids_picks_.push_back({s, -1});
        for (int g = 0; g < static_cast<int>(kids_library_[s].games.size()); ++g) kids_picks_.push_back({s, g});
    }
    kids_pick_ = 0;
}

void RomakaseUi::close_kids_games() {
    kids_library_.clear();
    kids_picks_.clear();
    flush_state();
    rescan_library();
}

int RomakaseUi::count_kids_games() const {
    int count = 0;
    for (const auto& lib : kids_library_.empty() ? systems_ : kids_library_) {
        if (lib.def.id == "recent") continue;
        count += static_cast<int>(std::count_if(lib.games.begin(), lib.games.end(),
                                                [](const GameEntry& g) { return g.kids; }));
    }
    return count;
}

void RomakaseUi::toggle_kids_pick() {
    if (kids_picks_.empty()) return;
    const KidsPick pick = kids_picks_[static_cast<size_t>(kids_pick_)];
    auto& games = kids_library_[static_cast<size_t>(pick.sys)].games;
    const auto set = [&](GameEntry& g, bool on) {
        g.kids = on;
        const auto [it, added] = state_.games.try_emplace(UserState::game_key(g.system_id, g.filename));
        if (added) it->second.favorite = g.favorite; // state.json now replaces the favorite of gamelist.xml
        it->second.kids = on;
    };
    if (pick.game >= 0) {
        auto& g = games[static_cast<size_t>(pick.game)];
        set(g, !g.kids);
    } else {
        const bool all = std::all_of(games.begin(), games.end(), [](const GameEntry& g) { return g.kids; });
        for (auto& g : games) set(g, !all);
    }
    state_dirty_ = true;
    state_dirty_since_ = last_activity_;
}

void RomakaseUi::set_kids_mode(bool on, double now_sec) {
    save_profile_setting("kids", "enabled", on ? "1" : "0");
    kids_mode_ = on;
    close_menu();
    if (welcome_open_) close_welcome();
    view_ = ViewMode::System;
    favorites_only_ = false;
    sys_anim_ = 0.0f;
    meta_alpha_ = 0.0f;
    rescan_library();
    toast_text_ = on ? "Kids mode is on" : "Kids mode is off";
    toast_until_ = now_sec + 2.5;
}

// A device without a network can start with an old date. The day therefore changes only to a later one.
void RomakaseUi::start_kids_day() {
    const std::string today = local_day();
    if (today <= state_.kids_day) return;
    state_.kids_day = today;
    state_.kids_seconds = state_.kids_extra = 0;
}

std::optional<int> RomakaseUi::kids_seconds_left() const {
    if (!kids_mode_ || kids_minutes_ == 0) return {};
    std::int64_t left = kids_minutes_ * 60;
    if (local_day() <= state_.kids_day) left += state_.kids_extra - state_.kids_seconds;
    return left < 10 ? 0 : static_cast<int>(left); // a game needs a few seconds to open
}

void RomakaseUi::add_kids_seconds(int seconds) {
    start_kids_day();
    state_.kids_seconds += seconds;
    state_.save(state_path()); // the time also counts when the power goes off
}

bool RomakaseUi::play_time_over(double now_sec) {
    if (kids_seconds_left().value_or(1) > 0) return false;
    if (search_open_) close_search();
    if (!conf_.get("kids", "", "pin").empty()) {
        open_menu();
        open_pin(PinPurpose::MoreTime);
    }
    toast_text_ = "The play time for today is over.";
    toast_until_ = now_sec + 4.0;
    audio_.play_sfx(SfxKind::Back);
    return true;
}

void RomakaseUi::open_pin(PinPurpose purpose) {
    pin_purpose_ = purpose;
    pin_.clear();
    pin_row_ = pin_col_ = 1;
    typing_ = false;
    menu_page_ = MenuPage::Pin;
}

void RomakaseUi::type_pin(char digit, double now_sec) {
    if (pin_purpose_ != PinPurpose::Create && now_sec < pin_blocked_until_) {
        toast_text_ = "Wait " + std::to_string(static_cast<int>(std::ceil(pin_blocked_until_ - now_sec))) + " seconds.";
        toast_until_ = now_sec + 2.0;
        audio_.play_sfx(SfxKind::Back);
        return;
    }
    if (pin_.size() >= kPinDigits) return;
    pin_.push_back(digit);
    audio_.play_sfx(SfxKind::Move);
    if (pin_.size() < kPinDigits) return;
    if (pin_purpose_ != PinPurpose::Create) {
        submit_pin(now_sec);
        return;
    }
    // The player reads the new PIN again, then presses OK.
    pin_row_ = 3;
    pin_col_ = 2;
}

void RomakaseUi::submit_pin(double now_sec) {
    if (pin_.size() < kPinDigits) return;
    const std::string pin = std::exchange(pin_, {});
    if (pin_purpose_ == PinPurpose::Create) {
        save_setting("kids", "", "pin", make_password_key(pin));
        audio_.play_sfx(SfxKind::Accept);
        if (kids_setup_) {
            set_kids_mode(true, now_sec);
            return;
        }
        menu_page_ = MenuPage::Kids;
        toast_text_ = "The PIN is set.";
        toast_until_ = now_sec + 2.0;
        return;
    }
    if (check_password_key(conf_.get("kids", "", "pin"), pin)) {
        pin_misses_ = 0;
        audio_.play_sfx(SfxKind::Accept);
        if (pin_purpose_ == PinPurpose::Picker) {
            close_menu();
            choose_profile(now_sec, true);
            return;
        }
        if (pin_purpose_ == PinPurpose::Unlock || pin_purpose_ == PinPurpose::Profiles) {
            menu_page_ = pin_purpose_ == PinPurpose::Unlock ? MenuPage::Kids : MenuPage::Profiles;
            return;
        }
        start_kids_day();
        state_.kids_extra += kMoreMinutes * 60;
        state_.save(state_path());
        close_menu();
        toast_text_ = count_minutes(kMoreMinutes) + " more";
        toast_until_ = now_sec + 2.5;
        return;
    }
    if (++pin_misses_ >= kPinTries) {
        pin_misses_ = 0;
        pin_blocked_until_ = now_sec + kPinBlockSeconds;
    }
    toast_text_ = "Wrong PIN.";
    toast_until_ = now_sec + 2.0;
    audio_.play_sfx(SfxKind::Back);
}

void RomakaseUi::handle_kids_action(Action act, double now_sec) {
    constexpr int kRows = 4;
    if (act == Action::Back) { leave_page(); return; }
    if (act == Action::Menu) { close_menu(); return; }
    if (act == Action::Up || act == Action::Down) {
        kids_cursor_ = wrap_index(kids_cursor_ + (act == Action::Up ? -1 : 1), kRows);
        audio_.play_sfx(SfxKind::Move);
        return;
    }
    const auto row = static_cast<KidsRow>(kids_cursor_);
    if (row == KidsRow::Time && (act == Action::Left || act == Action::Right || act == Action::Accept)) {
        constexpr int kChoices = static_cast<int>(std::size(kKidsMinutes));
        const int at = static_cast<int>(std::lower_bound(kKidsMinutes, kKidsMinutes + kChoices, kids_minutes_) - kKidsMinutes);
        kids_minutes_ = kKidsMinutes[wrap_index(at + (act == Action::Left ? -1 : 1), kChoices)];
        save_profile_setting("kids", "minutes", std::to_string(kids_minutes_));
        audio_.play_sfx(SfxKind::Move);
        return;
    }
    const bool change = row == KidsRow::Mode && (act == Action::Left || act == Action::Right);
    if (act != Action::Accept && !change) return;

    audio_.play_sfx(SfxKind::Accept);
    if (row == KidsRow::Pin) {
        open_pin(PinPurpose::Create);
    } else if (row == KidsRow::Games) {
        open_kids_games();
    } else if (kids_mode_) {
        set_kids_mode(false, now_sec);
    } else if (conf_.get("kids", "", "pin").empty() || count_kids_games() == 0) {
        kids_setup_ = true;
        open_kids_games();
    } else {
        set_kids_mode(true, now_sec);
    }
}

void RomakaseUi::handle_kids_games_action(Action act, double now_sec) {
    if (act == Action::Menu && kids_setup_) {
        if (count_kids_games() == 0) {
            toast_text_ = "Pick 1 game or more.";
            toast_until_ = now_sec + 2.0;
            audio_.play_sfx(SfxKind::Back);
            return;
        }
        close_kids_games();
        audio_.play_sfx(SfxKind::Accept);
        open_pin(PinPurpose::Create);
        return;
    }
    if (act == Action::Back || act == Action::Menu) {
        if (act == Action::Menu || welcome_open_) {
            close_menu();
            return;
        }
        kids_setup_ = false;
        close_kids_games();
        menu_page_ = MenuPage::Kids;
        audio_.play_sfx(SfxKind::Back);
        return;
    }

    const int n = static_cast<int>(kids_picks_.size());
    if (n == 0) return;
    int next = kids_pick_;
    switch (act) {
        case Action::Up:    next = wrap_index(kids_pick_ - 1, n); break;
        case Action::Down:  next = wrap_index(kids_pick_ + 1, n); break;
        case Action::Left:  next = std::max(kids_pick_ - kListRows, 0); break;
        case Action::Right: next = std::min(kids_pick_ + kListRows, n - 1); break;
        case Action::PagePrev:
            for (--next; next > 0 && kids_picks_[static_cast<size_t>(next)].game >= 0;) --next;
            next = std::max(next, 0);
            break;
        case Action::PageNext:
            for (++next; next < n && kids_picks_[static_cast<size_t>(next)].game >= 0;) ++next;
            if (next == n) next = kids_pick_;
            break;
        case Action::Accept:
            toggle_kids_pick();
            audio_.play_sfx(SfxKind::Favorite);
            return;
        default:
            return;
    }
    if (next == kids_pick_) return;
    kids_pick_ = next;
    audio_.play_sfx(SfxKind::Move);
}

void RomakaseUi::handle_pin_action(Action act, double now_sec) {
    switch (act) {
        case Action::Left:
        case Action::Right:
            pin_col_ = wrap_index(pin_col_ + (act == Action::Left ? -1 : 1), 3);
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Up:
        case Action::Down:
            pin_row_ = wrap_index(pin_row_ + (act == Action::Up ? -1 : 1), 4);
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::ActionX:
            if (!pin_.empty()) pin_.pop_back();
            audio_.play_sfx(SfxKind::Back);
            break;
        case Action::Back:
        case Action::Menu:
            pin_.clear();
            if (pin_purpose_ == PinPurpose::Unlock || pin_purpose_ == PinPurpose::Profiles || pin_purpose_ == PinPurpose::Picker) {
                leave_page();
                return;
            }
            if (pin_purpose_ == PinPurpose::MoreTime) {
                close_menu();
                return;
            }
            if (kids_setup_) open_kids_games();
            else menu_page_ = MenuPage::Kids;
            audio_.play_sfx(SfxKind::Back);
            break;
        case Action::Accept:
            if (pin_row_ < 3 || pin_col_ == 1) type_pin(kPinKeys[pin_row_][pin_col_][0], now_sec);
            else if (pin_col_ == 0) handle_pin_action(Action::ActionX, now_sec);
            else submit_pin(now_sec);
            break;
        default:
            break;
    }
}

// --- Introduction ---

void RomakaseUi::open_welcome(bool only_once) {
    if (kids_mode_ || (only_once && conf_.get("ui", "", "welcome") == "done")) return;
    welcome_open_ = true;
    welcome_step_ = WelcomeStep::Buttons;
    welcome_kids_ = false;
}

void RomakaseUi::close_welcome() {
    welcome_open_ = false;
    save_setting("ui", "", "welcome", "done");
    meta_alpha_ = 0.0f;
    audio_.play_sfx(SfxKind::Accept);
}

void RomakaseUi::handle_welcome_action(Action act) {
    const auto go = [&](int delta, SfxKind sfx) {
        welcome_step_ = static_cast<WelcomeStep>(static_cast<int>(welcome_step_) + delta);
        meta_alpha_ = 0.0f;
        audio_.play_sfx(sfx);
    };
    if (act == Action::Menu) {
        close_welcome();
        return;
    }
    if (act == Action::Back) {
        if (welcome_step_ != WelcomeStep::Buttons) go(-1, SfxKind::Back);
        return;
    }
    if (welcome_step_ == WelcomeStep::Colours && (act == Action::Left || act == Action::Right)) {
        cycle_menu_value(MenuRowKind::Scheme, act == Action::Left ? -1 : 1);
        return;
    }
    if (welcome_step_ == WelcomeStep::Games && act == Action::ActionX) {
        open_menu();
        menu_page_ = MenuPage::Wifi;
        start_wifi_scan();
        return;
    }
    if (welcome_step_ == WelcomeStep::Players && (act == Action::Up || act == Action::Down)) {
        welcome_kids_ = !welcome_kids_;
        audio_.play_sfx(SfxKind::Move);
        return;
    }
    if (act != Action::Accept) return;
    if (welcome_step_ != WelcomeStep::Players) {
        go(1, SfxKind::Accept);
    } else if (welcome_kids_) {
        open_menu();
        kids_setup_ = true;
        open_kids_games();
    } else {
        close_welcome();
    }
}

void RomakaseUi::handle_update_action(Action act, bool& out_quit) {
    using State = SystemUpdate::State;
    if (act == Action::Back) {
        menu_page_ = MenuPage::Main;
        confirm_armed_ = false;
        audio_.play_sfx(SfxKind::Back);
        return;
    }
    if (act == Action::Menu) { close_menu(); return; }
    if (act == Action::Up || act == Action::Down) {
        update_cursor_ = wrap_index(update_cursor_ + (act == Action::Up ? -1 : 1), previous_version_.empty() ? 1 : 2);
        confirm_armed_ = false;
        audio_.play_sfx(SfxKind::Move);
        return;
    }
    if (act != Action::Accept || update_busy_ || system_update_.state == State::Installing) return;
    audio_.play_sfx(SfxKind::Accept);

    if (update_cursor_ == 1) {
        if (!confirm_armed_) {
            confirm_armed_ = true;
            confirm_kind_ = MenuRowKind::Update;
            return;
        }
        confirm_armed_ = false;
        update_cursor_ = 0;
        start_update_job([paths = paths_](std::stop_token) {
            SystemUpdate result;
            result.error = roll_back_system(paths);
            if (result.error.empty()) result = read_update_state(paths);
            else result.state = State::Failed;
            return result;
        });
        return;
    }

    if (system_update_.state == State::Restart) {
        run_system_power_action("reboot");
        out_quit = true;
    } else if (system_update_.state == State::Available) {
        system_update_.state = State::Installing;
        system_update_.percent = 0;
        start_update_job([update = system_update_](std::stop_token) mutable {
            update.error = start_system_update();
            if (!update.error.empty()) update.state = State::Failed;
            return update;
        });
    } else {
        start_update_check();
    }
}

void RomakaseUi::handle_osk_action(Action act, double now_sec) {
    int cols = (osk_row_ < 4) ? 12 : 5;
    switch (act) {
        case Action::Left:
            osk_col_ = wrap_index(osk_col_ - 1, cols);
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Right:
            osk_col_ = wrap_index(osk_col_ + 1, cols);
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Up:
            osk_row_ = wrap_index(osk_row_ - 1, kOskRows);
            osk_col_ = std::min(osk_col_, (osk_row_ < 4 ? 11 : 4));
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Down:
            osk_row_ = wrap_index(osk_row_ + 1, kOskRows);
            osk_col_ = std::min(osk_col_, (osk_row_ < 4 ? 11 : 4));
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::ActionY:
            osk_shift_ = !osk_shift_;
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::ActionX:
            if (!osk_text_.empty()) osk_text_.pop_back();
            audio_.play_sfx(SfxKind::Back);
            break;
        case Action::Back:
        case Action::Menu:
            close_osk();
            audio_.play_sfx(SfxKind::Back);
            break;
        case Action::Accept:
            if (osk_row_ < 4) {
                const char* row_str = osk_shift_ ? kOskUpper[osk_row_] : kOskLower[osk_row_];
                if (osk_text_.size() < osk_limit()) osk_text_.push_back(row_str[osk_col_]);
                // A name starts with 1 capital letter.
                if (osk_purpose_ == OskPurpose::ProfileName && osk_text_.size() == 1) osk_shift_ = false;
                audio_.play_sfx(SfxKind::Move);
            } else {
                if (osk_col_ == 0) { osk_shift_ = !osk_shift_; audio_.play_sfx(SfxKind::Move); }
                else if (osk_col_ == 1) { if (osk_text_.size() < osk_limit()) osk_text_.push_back(' '); audio_.play_sfx(SfxKind::Move); }
                else if (osk_col_ == 2) { if (!osk_text_.empty()) osk_text_.pop_back(); audio_.play_sfx(SfxKind::Back); }
                else if (osk_col_ == 3) { submit_osk(now_sec); }
                else { close_osk(); audio_.play_sfx(SfxKind::Back); }
            }
            break;
        default:
            break;
    }
}

// Enter after typed text confirms the text. Enter after an arrow key presses the selected key.
bool RomakaseUi::handle_typed(char c, double now_sec, LaunchRequest* out_launch) {
    if (!wants_text()) return false;
    if (search_open_) {
        if (c == '\n') {
            const bool results = typing_ && !search_in_results_;
            return handle_search_action(results ? Action::ActionY : Action::Accept, now_sec, out_launch);
        }
        typing_ = true;
        search_in_results_ = false;
        if (c == '\b') return handle_search_action(Action::ActionX, now_sec, out_launch);
        if (c < ' ' || c > '~' || search_query_.size() >= kSearchMaxText) return false;
        if (c == ' ' && (search_query_.empty() || search_query_.back() == ' ')) return false;
        search_query_.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        rebuild_search_results();
        audio_.play_sfx(SfxKind::Move);
        return false;
    }
    if (menu_page_ == MenuPage::Pin) {
        if (c == '\n') {
            if (!typing_ || pin_.size() == kPinDigits) handle_pin_action(Action::Accept, now_sec);
            return false;
        }
        typing_ = true;
        if (c == '\b') handle_pin_action(Action::ActionX, now_sec);
        else if (c >= '0' && c <= '9') type_pin(c, now_sec);
        return false;
    }
    if (c == '\n') {
        if (typing_) submit_osk(now_sec);
        else handle_osk_action(Action::Accept, now_sec);
        return false;
    }
    typing_ = true;
    if (c == '\b') {
        handle_osk_action(Action::ActionX, now_sec);
    } else if (c >= ' ' && c <= '~' && osk_text_.size() < osk_limit()) {
        osk_text_.push_back(c);
        audio_.play_sfx(SfxKind::Move);
    }
    return false;
}

void RomakaseUi::handle_menu_action(Action act, double now_sec, bool& out_quit) {
    if (menu_page_ == MenuPage::WebDropQr || menu_page_ == MenuPage::PadQr) {
        if (act == Action::Back || act == Action::Accept || act == Action::Menu) {
            menu_page_ = MenuPage::Main;
            audio_.play_sfx(SfxKind::Back);
        }
        return;
    }

    if (menu_page_ == MenuPage::Osk) {
        handle_osk_action(act, now_sec);
        return;
    }

    if (menu_page_ == MenuPage::Update) {
        handle_update_action(act, out_quit);
        return;
    }

    if (menu_page_ == MenuPage::Access) {
        handle_access_action(act);
        return;
    }

    if (menu_page_ == MenuPage::Developer) {
        handle_developer_action(act);
        return;
    }

    if (menu_page_ == MenuPage::Profiles) {
        handle_profiles_action(act, now_sec);
        return;
    }

    if (menu_page_ == MenuPage::Kids) {
        handle_kids_action(act, now_sec);
        return;
    }

    if (menu_page_ == MenuPage::KidsGames) {
        handle_kids_games_action(act, now_sec);
        return;
    }

    if (menu_page_ == MenuPage::Pin) {
        handle_pin_action(act, now_sec);
        return;
    }

    if (menu_page_ == MenuPage::Wifi) {
        if (act == Action::Back) { leave_page(); return; }
        if (act == Action::Menu) { close_menu(); return; }
        if (act == Action::ActionX) { audio_.play_sfx(SfxKind::Accept); start_wifi_scan(); return; }
        std::unique_lock lock(async_mutex_);
        int n = static_cast<int>(wifi_nets_.size());
        if (n == 0) return;
        if (act == Action::Up) { wifi_cursor_ = wrap_index(wifi_cursor_ - 1, n); audio_.play_sfx(SfxKind::Move); }
        else if (act == Action::Down) { wifi_cursor_ = wrap_index(wifi_cursor_ + 1, n); audio_.play_sfx(SfxKind::Move); }
        else if (act == Action::Accept && !async_busy_) {
            WifiNetwork net = wifi_nets_[static_cast<size_t>(wifi_cursor_)];
            lock.unlock();
            audio_.play_sfx(SfxKind::Accept);
            if (net.secured) {
                osk_ssid_ = net.ssid;
                open_osk(OskPurpose::Wifi);
            } else {
                start_wifi_connect(net.ssid, "");
            }
        }
        return;
    }

    if (menu_page_ == MenuPage::Bluetooth) {
        if (act == Action::Back) { menu_page_ = MenuPage::Main; audio_.play_sfx(SfxKind::Back); return; }
        if (act == Action::Menu) { close_menu(); return; }
        if (act == Action::ActionX) { audio_.play_sfx(SfxKind::Accept); start_bt_refresh(true); return; }
        std::unique_lock lock(async_mutex_);
        int n = static_cast<int>(bt_devs_.size());
        if (n == 0) return;
        if (act == Action::Up) { bt_cursor_ = wrap_index(bt_cursor_ - 1, n); audio_.play_sfx(SfxKind::Move); }
        else if (act == Action::Down) { bt_cursor_ = wrap_index(bt_cursor_ + 1, n); audio_.play_sfx(SfxKind::Move); }
        else if (act == Action::Accept && !async_busy_) {
            BtDevice dev = bt_devs_[static_cast<size_t>(bt_cursor_)];
            lock.unlock();
            audio_.play_sfx(SfxKind::Accept);
            start_bt_toggle(dev);
        }
        return;
    }

    if (!menu_in_rows_) {
        switch (act) {
            case Action::Up:
            case Action::Down:
                menu_group_ = wrap_index(menu_group_ + (act == Action::Up ? -1 : 1), static_cast<int>(menu_groups_.size()));
                menu_cursor_ = 0;
                audio_.play_sfx(SfxKind::Move);
                break;
            case Action::Left:
                if (on_schemes()) cycle_menu_value(MenuRowKind::Scheme, -1);
                break;
            case Action::Right:
            case Action::Accept:
                if (on_schemes()) {
                    cycle_menu_value(MenuRowKind::Scheme, 1);
                    break;
                }
                menu_in_rows_ = true;
                audio_.play_sfx(SfxKind::Accept);
                break;
            case Action::Back:
            case Action::Menu:
                close_menu();
                break;
            default:
                break;
        }
        return;
    }

    const MenuRowKind cur = menu_rows()[static_cast<size_t>(menu_cursor_)];
    const auto back_to_groups = [&] {
        menu_in_rows_ = confirm_armed_ = false;
        audio_.play_sfx(SfxKind::Back);
    };
    switch (act) {
        case Action::Up:
        case Action::Down:
            menu_cursor_ = wrap_index(menu_cursor_ + (act == Action::Up ? -1 : 1), static_cast<int>(menu_rows().size()));
            confirm_armed_ = false;
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Left:
            if (cur < MenuRowKind::Wifi) cycle_menu_value(cur, -1);
            else back_to_groups();
            break;
        case Action::Right:
            if (cur < MenuRowKind::Wifi) cycle_menu_value(cur, 1);
            break;
        case Action::Accept:
            if (cur == MenuRowKind::Wifi) {
                menu_page_ = MenuPage::Wifi;
                audio_.play_sfx(SfxKind::Accept);
                start_wifi_scan();
            } else if (cur == MenuRowKind::Bluetooth) {
                menu_page_ = MenuPage::Bluetooth;
                audio_.play_sfx(SfxKind::Accept);
                start_bt_refresh(false);
            } else if (cur == MenuRowKind::Community) {
                open_community();
            } else if (cur == MenuRowKind::WebDropQr || cur == MenuRowKind::PadQr) {
                refresh_access();
                menu_page_ = cur == MenuRowKind::PadQr ? MenuPage::PadQr : MenuPage::WebDropQr;
                audio_.play_sfx(SfxKind::Accept);
            } else if (cur == MenuRowKind::Access) {
                refresh_access();
                menu_page_ = MenuPage::Access;
                access_cursor_ = 0;
                audio_.play_sfx(SfxKind::Accept);
            } else if (cur == MenuRowKind::Profiles) {
                audio_.play_sfx(SfxKind::Accept);
                open_profiles();
            } else if (cur == MenuRowKind::Kids) {
                audio_.play_sfx(SfxKind::Accept);
                open_kids();
            } else if (cur == MenuRowKind::Update) {
                load_update_state();
                menu_page_ = MenuPage::Update;
                update_cursor_ = 0;
                toast_text_.clear();
                audio_.play_sfx(SfxKind::Accept);
                if (system_update_.state != SystemUpdate::State::Restart &&
                    system_update_.state != SystemUpdate::State::Installing) start_update_check();
            } else if (cur == MenuRowKind::Developer) {
                menu_page_ = MenuPage::Developer;
                audio_.play_sfx(SfxKind::Accept);
            } else if (cur == MenuRowKind::Rescan) {
                rescan_library();
                toast_text_ = "library rescanned";
                toast_until_ = now_sec + 2.0;
                close_menu();
            } else if ((cur == MenuRowKind::Reboot || cur == MenuRowKind::Poweroff) &&
                       system_update_.state == SystemUpdate::State::Installing) {
                toast_text_ = "Wait until the update is installed.";
                toast_until_ = now_sec + 2.5;
                audio_.play_sfx(SfxKind::Back);
            } else if (cur == MenuRowKind::Reboot) {
                if (confirm_armed_ && confirm_kind_ == cur) {
                    run_system_power_action("reboot");
                    out_quit = true;
                    return;
                }
                confirm_armed_ = true;
                confirm_kind_ = cur;
                audio_.play_sfx(SfxKind::Accept);
            } else if (cur == MenuRowKind::Poweroff) {
                if (confirm_armed_ && confirm_kind_ == cur) {
                    run_system_power_action("poweroff");
                    out_quit = true;
                    return;
                }
                confirm_armed_ = true;
                confirm_kind_ = cur;
                audio_.play_sfx(SfxKind::Accept);
            } else if (cur == MenuRowKind::Quit) {
                out_quit = true;
            } else {
                cycle_menu_value(cur, 1);
            }
            break;
        case Action::Back:
            back_to_groups();
            break;
        case Action::Menu:
            close_menu();
            break;
        default:
            break;
    }
}

bool RomakaseUi::update(double now_sec, double dt_sec, const std::vector<Action>& actions,
                        bool had_activity, int controller_count, LaunchRequest* out_launch,
                        const std::string& typed) {
    if (controller_count > controller_count_ && menu_open_ && menu_page_ == MenuPage::PadQr) {
        toast_text_ = "A gamepad is connected.";
        toast_until_ = now_sec + 3.0;
        audio_.play_sfx(SfxKind::Accept);
    }
    controller_count_ = controller_count;
    if (last_activity_ <= 0.0) last_activity_ = now_sec;

    if (now_sec - last_battery_poll_ >= 10.0) {
        last_battery_poll_ = now_sec;
        battery_pct_ = read_battery_percent(battery_charging_);
    }

    // The address and the login code can change while the player looks at them.
    if ((menu_open_ || welcome_open_ || systems_.empty()) && now_sec - last_access_poll_ >= 2.0) {
        last_access_poll_ = now_sec;
        refresh_access();
    }

    poll_update(now_sec);
    poll_community(now_sec);

    if (volume_osd_.poll(now_sec)) {
        volume_pct_ = volume_osd_.percent();
        last_activity_ = now_sec;
    }

    {
        std::lock_guard<std::mutex> lock(async_mutex_);
        if (pending_ip_) {
            lan_ip_ = std::move(*pending_ip_);
            pending_ip_.reset();
            refresh_qr();
        }
        if (!pending_toast_.empty()) {
            toast_text_ = pending_toast_;
            toast_until_ = now_sec + 2.5;
            pending_toast_.clear();
        }
    }

    if (had_activity) {
        bool was_dimmed = screensaver_dim_ > 0.2f;
        last_activity_ = now_sec;
        if (was_dimmed) {
            screensaver_dim_ = 0.0f;
            return std::find(actions.begin(), actions.end(), Action::Quit) == actions.end();
        }
    }

    if (watcher_.poll_changed(now_sec)) {
        rescan_library();
        watcher_.reset(paths_.roms_dir);
        toast_text_ = library_note_.empty() ? "library updated" : library_note_;
        toast_until_ = now_sec + 2.2;
        library_note_.clear();
    }

    for (char c : typed) {
        if (handle_typed(c, now_sec, out_launch)) return true;
    }

    for (Action act : actions) {
        if (act == Action::Quit) return false;
        if (act == Action::Left || act == Action::Right || act == Action::Up || act == Action::Down) typing_ = false;
        if (act == Action::Rescan) {
            rescan_library();
            if (search_open_) rebuild_search_results();
            toast_text_ = "library rescanned";
            toast_until_ = now_sec + 2.0;
            continue;
        }

        if (picker_ == Picker::Avatar) {
            handle_avatar_action(act);
            continue;
        }
        if (picker_ == Picker::Profile && !menu_open_) {
            handle_picker_action(act, now_sec);
            continue;
        }

        if (search_open_) {
            if (handle_search_action(act, now_sec, out_launch)) return true;
            continue;
        }

        if (menu_open_) {
            bool quit = false;
            handle_menu_action(act, now_sec, quit);
            if (quit) return false;
            continue;
        }

        if (welcome_open_) {
            handle_welcome_action(act);
            continue;
        }

        if (community_.open) {
            if (handle_community_action(act, now_sec, out_launch)) return true;
            continue;
        }

        if (act == Action::Menu) {
            open_menu();
            continue;
        }

        const bool recent = !systems_.empty() && systems_[selected_sys_].def.id == "recent";
        if (act == Action::Filter && (view_ == ViewMode::System || recent)) {
            open_menu();
            select_menu_group(MenuRowKind::Profiles);
            open_profiles();
            continue;
        }

        if (systems_.empty()) continue;

        // Select a game. The first press after a change of the system keeps the game under the cursor.
        const auto show_game = [&] {
            if (view_ == ViewMode::Gamelist) return;
            view_ = ViewMode::Gamelist;
            meta_alpha_ = 0.0f;
            audio_.play_sfx(SfxKind::Move);
        };
        const int count = static_cast<int>(filtered_games_.size());
        switch (act) {
            case Action::Left:
                select_system(selected_sys_ - 1, -1);
                break;
            case Action::Right:
                select_system(selected_sys_ + 1, 1);
                break;
            case Action::Up:
                if (view_ == ViewMode::Gamelist) select_game(selected_filtered_pos_ - 1, -1);
                show_game();
                break;
            case Action::Down:
                select_game(selected_filtered_pos_ + 1, 1);
                show_game();
                break;
            case Action::PagePrev:
            case Action::PageNext: {
                // Move one page. Stop at the ends so that a long press does not wrap.
                const int step = act == Action::PagePrev ? -kListRows : kListRows;
                select_game(std::clamp(selected_filtered_pos_ + step, 0, std::max(0, count - 1)), 0);
                show_game();
                break;
            }
            case Action::Back:
                if (view_ == ViewMode::System || recent) break;
                deselect_game();
                meta_alpha_ = 0.0f;
                audio_.play_sfx(SfxKind::Back);
                break;
            case Action::ActionX:
                open_search(view_ == ViewMode::System || recent);
                break;
            case Action::ActionY:
                toggle_favorite(now_sec);
                break;
            case Action::Filter: {
                const auto& games = systems_[selected_sys_].games;
                if (favorites_only_) {
                    favorites_only_ = false;
                    toast_text_ = "showing all games";
                } else if (std::any_of(games.begin(), games.end(), [](const GameEntry& g) { return g.favorite; })) {
                    favorites_only_ = true;
                    toast_text_ = "showing favorites";
                } else {
                    toast_text_ = "no favorites in this system";
                }
                rebuild_game_filter();
                toast_until_ = now_sec + 1.6;
                audio_.play_sfx(SfxKind::Move);
                break;
            }
            case Action::Accept:
                if (out_launch && count > 0 && !play_time_over(now_sec)) {
                    const auto& sys = systems_[selected_sys_];
                    const auto& g = sys.games[filtered_games_[selected_filtered_pos_]];
                    out_launch->system_id = g.system_id.empty() ? sys.def.id : g.system_id;
                    out_launch->rom_path = g.path;
                    out_launch->rom_filename = g.filename;
                    audio_.play_sfx(SfxKind::Accept);
                    return true;
                }
                break;
            default:
                break;
        }
    }

    float decay = 1.0f - std::exp(-static_cast<float>(dt_sec) * 14.0f);
    sys_anim_ *= (1.0f - decay);
    if (std::abs(sys_anim_) < 0.001f) sys_anim_ = 0.0f;

    game_anim_ *= (1.0f - decay);
    if (std::abs(game_anim_) < 0.001f) game_anim_ = 0.0f;

    const auto ease = [](float& value, float target, float part) {
        value += (target - value) * part;
        if (std::abs(target - value) < 0.002f) value = target;
    };
    ease(details_anim_, has_details() ? 1.0f : 0.0f, decay);
    ease(menu_slide_, menu_in_rows_ || menu_page_ != MenuPage::Main ? 1.0f : 0.0f, decay);
    ease(scheme_anim_, 0.0f, decay);

    meta_alpha_ = std::min(1.0f, meta_alpha_ + static_cast<float>(dt_sec) * 6.0f);

    float target_menu = menu_open_ ? 1.0f : 0.0f;
    menu_anim_ += (target_menu - menu_anim_) * (1.0f - std::exp(-static_cast<float>(dt_sec) * 16.0f));
    if (std::abs(target_menu - menu_anim_) < 0.002f) menu_anim_ = target_menu;

    bool idle_timeout = (now_sec - last_activity_) >= kScreensaverSeconds && !no_sleep();
    float target_dim = idle_timeout ? 0.72f : 0.0f;
    screensaver_dim_ += (target_dim - screensaver_dim_) * std::min(1.0f, static_cast<float>(dt_sec) * 3.0f);

    if (state_dirty_ && (now_sec - state_dirty_since_) >= 1.5) {
        flush_state();
    }

    return true;
}

void RomakaseUi::toggle_favorite(double now_sec) {
    if (filtered_games_.empty()) return;
    auto& sys = systems_[selected_sys_];
    auto& g = sys.games[filtered_games_[selected_filtered_pos_]];
    const std::string real_sys = g.system_id.empty() ? sys.def.id : g.system_id;
    const std::string filename = g.filename;
    const bool favorite = !g.favorite;
    state_.games[UserState::game_key(real_sys, filename)].favorite = favorite;
    // Continue Playing and the source system share one favorite.
    for (auto& library : systems_) {
        if (library.def.id != "recent" && library.def.id != real_sys) continue;
        for (auto& item : library.games) {
            if (item.system_id == real_sys && item.filename == filename) item.favorite = favorite;
        }
    }
    state_.save(state_path());
    audio_.play_sfx(SfxKind::Favorite);
    toast_text_ = favorite ? "added to favorites" : "removed from favorites";
    toast_until_ = now_sec + 1.6;
    rebuild_game_filter();
}

void RomakaseUi::flush_state() {
    if (!state_dirty_) return;
    state_.save(state_path());
    state_dirty_ = false;
}

void RomakaseUi::on_game_returned(const LaunchRequest& req, bool failed) {
    if (failed) {
        std::lock_guard lock(async_mutex_);
        pending_toast_ = systems_[selected_sys_].games[filtered_games_[selected_filtered_pos_]].title + " did not start";
    } else {
        std::int64_t now_epoch = static_cast<std::int64_t>(std::time(nullptr));
        state_.record_play(req.system_id, req.rom_filename, now_epoch);
        state_.save(state_path());
        state_dirty_ = false;
        if (const auto left = kids_seconds_left()) {
            std::lock_guard lock(async_mutex_);
            pending_toast_ = *left > 0 ? count_minutes((*left + 59) / 60) + " left today" : "The play time for today is over.";
        }
    }
    volume_osd_.sync(); // Ignore the presses during the game.
    rescan_library();
}

bool RomakaseUi::is_animating() const {
    return sys_anim_ != 0.0f || game_anim_ != 0.0f || meta_alpha_ < 1.0f || scheme_anim_ != 0.0f ||
           details_anim_ != (has_details() ? 1.0f : 0.0f) ||
           (menu_open_ && menu_slide_ != (menu_in_rows_ || menu_page_ != MenuPage::Main ? 1.0f : 0.0f)) ||
           (menu_anim_ > 0.0f && menu_anim_ < 1.0f) || textures_.has_pending() || async_busy_;
}

void RomakaseUi::render(double now_sec) {
    if (picker_ == Picker::Avatar) {
        render_avatars();
    } else if (picker_ == Picker::Profile) {
        render_picker();
    } else if (welcome_open_) {
        render_welcome();
    } else {
        if (community_.open) render_community_view();
        else if (systems_.empty()) render_empty_state();
        else render_home();
        if (community_.open) render_community_confirm();
    }

    if (menu_anim_ > 0.002f && picker_ != Picker::Avatar) {
        if (picker_ == Picker::None) render_menu_overlay();
        if (menu_page_ == MenuPage::Osk) render_osk_overlay();
        else if (menu_page_ == MenuPage::WebDropQr || menu_page_ == MenuPage::PadQr) render_qr_modal();
        else if (menu_page_ == MenuPage::Pin) render_pin_overlay();
    }

    if (search_open_) {
        render_search_overlay();
    }

    render_hints();
    render_toast(now_sec);

    if (screensaver_dim_ > 0.005f) {
        renderer_.draw_rect(0.0f, 0.0f, renderer_.vw(), GlRenderer::VH,
                            Color{0.0f, 0.0f, 0.0f, screensaver_dim_});
    }
    volume_osd_.render(renderer_, fonts_, scheme(), now_sec, 24.0f);
}

float RomakaseUi::draw_status(float right, float y, float min_x, float size, float alpha) {
    const Color ink = scheme().fg.with_alpha(alpha), bright = scheme().bright_fg.with_alpha(alpha);
    const float k = size / 54.0f;

    std::time_t t = std::time(nullptr);
    std::int64_t minute = static_cast<std::int64_t>(t) / 60;
    if (minute != clock_minute_) {
        clock_minute_ = minute;
        std::tm tm{};
        localtime_r(&t, &tm);
        char clock_buf[8]{};
        std::strftime(clock_buf, sizeof(clock_buf), "%H:%M", &tm);
        clock_str_ = clock_buf;
    }
    fonts_.draw_text(renderer_, FontWeight::Display, size, clock_str_, right, y, ink, TextAlign::Right);
    right -= fonts_.measure_width(FontWeight::Display, size, clock_str_) + 24 * k;

    if (battery_pct_ >= 0) {
        const float w = 48 * k, h = 28 * k, line = 4 * k, step = k;
        const std::string charge = std::to_string(battery_pct_) + "%";
        const float text_w = fonts_.measure_width(FontWeight::Display, size, charge);
        if (right - text_w - 16 * k - w >= min_x) {
            fonts_.draw_text(renderer_, FontWeight::Display, size, charge, right, y, ink, TextAlign::Right);
            right -= text_w + 16 * k;
        }
        if (right - w - 6 * step < min_x) return right;
        right -= 6 * step;
        renderer_.draw_rect(right, y - 6 * step, 6 * step, 12 * step, ink);
        renderer_.draw_rect_outline(right - w, y - h / 2, w, h, line, ink);
        const float fill = (w - 4 * line) * battery_pct_ / 100.0f;
        renderer_.draw_rect(right - w + 2 * line, y - h / 2 + 2 * line, fill, h - 4 * line, ink);
        right -= w + 14 * step;
        if (battery_charging_ && right - 20 * step >= min_x) {
            renderer_.draw_rect(right - 20 * step, y - 3 * step, 20 * step, 6 * step, bright);
            renderer_.draw_rect(right - 13 * step, y - 10 * step, 6 * step, 20 * step, bright);
            right -= 34 * step;
        }
        right -= 18 * step;
    }
    if (const auto left = kids_seconds_left()) {
        const std::string text = std::to_string((*left + 59) / 60) + " min";
        const float text_w = fonts_.measure_width(FontWeight::Display, size, text);
        if (right - text_w < min_x) return right;
        fonts_.draw_text(renderer_, FontWeight::Display, size, text, right, y, scheme().accent.with_alpha(alpha), TextAlign::Right);
        right -= text_w + 32 * k;
    }
    if (profiles_.size() > 1) {
        const std::string name = profile_name();
        const float text_w = fonts_.measure_width(FontWeight::Display, size, name);
        if (right - text_w < min_x) return right;
        fonts_.draw_text(renderer_, FontWeight::Display, size, name, right, y, ink, TextAlign::Right);
        right -= text_w + 32 * k;
    }
    if (controller_count_ > 0) {
        const std::string count = std::to_string(controller_count_);
        const float text_w = fonts_.measure_width(FontWeight::Display, size, count);
        if (right - text_w - 76 * k < min_x) return right;
        fonts_.draw_text(renderer_, FontWeight::Display, size, count, right, y, ink, TextAlign::Right);
        draw_icon(renderer_, kPad, right - text_w - 76 * k, y, 32 * k, ink);
        right -= text_w + 76 * k;
    }
    return right;
}

void RomakaseUi::render_hints() {
    const Scheme& sc = scheme();
    const float vw = renderer_.vw();
    const bool wide = vw >= kWideMin;

    if (search_open_) {
        const float x = wide ? 64.0f : 28.0f;
        renderer_.draw_rect(0, kFooterY, vw, GlRenderer::VH - kFooterY, sc.bg);
        renderer_.draw_full_rule(kFooterY, 1.0f, sc.muted);
        std::vector<Hint> hints;
        if (!search_in_results_) hints = {{"A", "Type"}, {"X", "Delete"}};
        else if (!search_hits_.empty()) hints = {{"A", "Play"}};
        if (search_in_results_) hints.push_back({"Y", "Keys"});
        else if (!search_hits_.empty()) hints.push_back({"Y", "Results"});
        hints.push_back({"B", search_in_results_ ? "Back" : "Close"});
        if (systems_.size() > 1) hints.push_back({"SELECT", search_all_systems_ ? "System" : "All"});
        draw_hint_row(renderer_, fonts_, sc, hints, x, (kFooterY + GlRenderer::VH) / 2, wide ? 36.0f : 40.0f, vw - 2 * x);
        return;
    }
    if (picker_ == Picker::Avatar || (picker_ == Picker::Profile && !menu_open_)) {
        render_picker_hints();
        return;
    }
    if (menu_open_) {
        render_menu_hints();
        return;
    }
    if (welcome_open_) {
        const float x = screen_margin(vw), width = vw - 2 * x;
        const bool pad = controller_count_ > 0;
        const Hint next{pad ? "A" : "ENTER", welcome_step_ != WelcomeStep::Players ? "Next" : welcome_kids_ ? "Pick games" : "Play"};
        const Hint back{pad ? "B" : "BACKSPACE", "Back"}, skip{pad ? "START" : "ESC", "Skip"};
        std::vector<Hint> hints{next, back, skip};
        if (welcome_step_ == WelcomeStep::Buttons) hints = {next, skip};
        else if (welcome_step_ == WelcomeStep::Games) hints = {next, {pad ? "X" : "A", "Wi-Fi"}, back, skip};
        draw_hint_row(renderer_, fonts_, sc, hints, x, kHintY, 40, width);
        return;
    }
    if (menu_anim_ > 0.0f) return; // the menu still leaves
    if (community_.open) render_community_hints();
    else if (systems_.empty()) draw_list_hints({{"START", "Menu"}, {"F5", "Rescan"}});
    else if (wide) draw_list_hints({{"A", "Play"}, {"Y", "Favorite"}, {"START", "Menu"}});
    else draw_list_hints({{"A", "Play"}, {"START", "Menu"}});
}

void RomakaseUi::render_qr_box(const QrCode& qr, float cx, float cy, float box_size) {
    if (qr.size <= 0) return;
    const Scheme& sc = scheme();
    const int n = qr.size;
    const int quiet = 4;
    const float scale = renderer_.dpi_scale();
    const float cell = std::max(1.0f, std::floor(box_size * scale / (n + quiet * 2))) / scale;
    const float total = cell * static_cast<float>(n + quiet * 2);
    const float x0 = cx - total * 0.5f;
    const float y0 = cy - total * 0.5f;

    // High-contrast light field + dark modules so phone cameras lock immediately.
    renderer_.draw_rect(x0, y0, total, total, Color{0.96f, 0.97f, 0.99f, 1.0f});
    renderer_.draw_rect_outline(x0 - 2.0f, y0 - 2.0f, total + 4.0f, total + 4.0f, 2.0f, sc.accent);
    Color dark = Color{0.07f, 0.08f, 0.12f, 1.0f};
    for (int y = 0; y < n; ++y) {
        const float ry = y0 + static_cast<float>(y + quiet) * cell;
        for (int x = 0; x < n;) {
            if (!qr.at(x, y)) { ++x; continue; }
            const int start = x;
            while (x < n && qr.at(x, y)) ++x;
            renderer_.draw_rect(x0 + static_cast<float>(start + quiet) * cell,
                                ry, static_cast<float>(x - start) * cell, cell, dark);
        }
    }
}

void RomakaseUi::render_qr_modal() {
    const Scheme& sc = scheme();
    const float vw = renderer_.vw();
    const bool pad = menu_page_ == MenuPage::PadQr;
    const std::string& code = pad ? pad_code_ : webdrop_code_;
    float box_w = std::min(700.0f, vw - 80.0f);
    float box_h = code.empty() ? 200.0f : 640.0f;
    float bx = (vw - box_w) * 0.5f;
    float by = (GlRenderer::VH - box_h) * 0.5f - 16.0f;

    renderer_.draw_rect(bx, by, box_w, box_h, sc.bg);
    renderer_.draw_rect_outline(bx, by, box_w, box_h, 2.0f, sc.accent);

    fonts_.draw_text(renderer_, FontWeight::Bold, 32.0f, pad ? "Phone gamepad" : "Upload games",
                     vw * 0.5f, by + 44.0f, sc.bright_fg, TextAlign::Center);
    if (code.empty()) {
        fonts_.draw_text(renderer_, FontWeight::Medium, 24, "Web Drop is off.",
                         vw * 0.5f, by + 104, sc.bright_fg, TextAlign::Center);
        fonts_.draw_text(renderer_, FontWeight::Regular, 24, "Open Remote access to turn it on.",
                         vw * 0.5f, by + 146, sc.fg, TextAlign::Center, box_w - 48.0f);
        return;
    }
    render_qr_box(pad ? pad_qr_ : webdrop_qr_, vw * 0.5f, by + 278.0f, 380.0f);
    fonts_.draw_text(renderer_, FontWeight::Bold, 28, webdrop_url() + (pad ? "/pad" : ""),
                     vw * 0.5f, by + 506, sc.accent, TextAlign::Center, box_w - 48.0f);
    fonts_.draw_text(renderer_, FontWeight::Bold, 28, "Login code " + code,
                     vw * 0.5f, by + 550, sc.bright_fg, TextAlign::Center, box_w - 48.0f);
    std::string subtitle = pad ? "Each phone is one player."
        : lan_ip_.empty() ? "Scan to upload ROMs or BIOS files."
        : ("Scan or open http://" + mdns_host_);
    fonts_.draw_text(renderer_, FontWeight::Regular, 24, subtitle,
                     vw * 0.5f, by + 596, sc.fg, TextAlign::Center, box_w - 48.0f);
}

void RomakaseUi::render_pin_overlay() {
    const Scheme& sc = scheme();
    const bool create = pin_purpose_ == PinPurpose::Create;
    constexpr float kW = 520.0f, kH = 560.0f, kPad = 32.0f, kGap = 10.0f, kKeyH = 76.0f;
    const float bx = (renderer_.vw() - kW) * 0.5f, by = (kFooterY - kH) * 0.5f;
    renderer_.draw_rect(bx, by, kW, kH, sc.bg);
    renderer_.draw_rect_outline(bx, by, kW, kH, 2.0f, sc.accent);
    const std::string title = create ? "Choose a PIN" : pin_purpose_ == PinPurpose::MoreTime
        ? "PIN: +" + count_minutes(kMoreMinutes) : "PIN of the parent";
    fonts_.draw_text(renderer_, FontWeight::Bold, 28, title,
                     bx + kW * 0.5f, by + 42.0f, sc.bright_fg, TextAlign::Center, kW - 2 * kPad);

    // A new PIN stays visible, because nobody can check stars.
    const Color well = mix(sc.bg, Color{0, 0, 0, 1}, 0.25f);
    const float key_w = (kW - 2 * kPad - 2 * kGap) / 3.0f;
    const float cell = (kW - 2 * kPad - 3 * kGap) / kPinDigits;
    for (size_t i = 0; i < kPinDigits; ++i) {
        const float x = bx + kPad + static_cast<float>(i) * (cell + kGap), y = by + 80.0f;
        renderer_.draw_rect(x, y, cell, 72.0f, well);
        renderer_.draw_rect_outline(x, y, cell, 72.0f, i == pin_.size() ? 3.0f : 2.0f, i == pin_.size() ? sc.accent : sc.muted);
        if (i >= pin_.size()) continue;
        if (create) {
            fonts_.draw_text(renderer_, FontWeight::Bold, 40, std::string(1, pin_[i]), x + cell * 0.5f, y + 36.0f,
                             sc.bright_fg, TextAlign::Center);
        } else {
            renderer_.draw_rect(x + cell * 0.5f - 10.0f, y + 26.0f, 20.0f, 20.0f, sc.bright_fg);
        }
    }
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 3; ++c) {
            const bool on = r == pin_row_ && c == pin_col_;
            const bool ready = r < 3 || c < 2 || pin_.size() == kPinDigits;
            const float x = bx + kPad + c * (key_w + kGap), y = by + 176.0f + r * (kKeyH + kGap);
            renderer_.draw_rect(x, y, key_w, kKeyH, on ? sc.accent : sc.selection);
            fonts_.draw_text(renderer_, FontWeight::Bold, r == 3 && c != 1 ? 24.0f : 30.0f, kPinKeys[r][c], x + key_w * 0.5f,
                             y + kKeyH * 0.5f, on ? sc.bg : ready ? sc.bright_fg : sc.dark_fg, TextAlign::Center);
        }
    }
}

void RomakaseUi::render_welcome() {
    const Scheme& sc = scheme();
    const float vw = renderer_.vw(), margin = screen_margin(vw), room = vw - 2 * margin;
    const bool wide = vw >= kWideMin;
    const float art_h = wide ? 500.0f : 400.0f;
    const int step = static_cast<int>(welcome_step_);
    draw_cover(renderer_, textures_.get_async(scene_path("sushi-bar"), true, true), 0, 0, vw, art_h, 0.46f, {1, 1, 1, 1});

    // The tiles of the boot splash fill up with each step.
    const float unit = renderer_.tile_unit(6);
    const int tiles = static_cast<int>(std::ceil(vw / (6 * unit))) + 1;
    renderer_.draw_tiles(-2 * unit, art_h + 5 * unit, tiles, unit, tiles * (step + 1.0f) / kWelcomeSteps, 2.0f * tiles, sc);

    const Color ink = sc.bright_fg.with_alpha(meta_alpha_), soft = sc.fg.with_alpha(meta_alpha_);
    const std::string page = std::to_string(step + 1) + " / " + std::to_string(kWelcomeSteps);
    const float page_w = fonts_.measure_width(FontWeight::Display, 44, page);
    static constexpr const char* kTitles[kWelcomeSteps] = {"Welcome", "Pick your colours", "Add your games", "Who plays here?"};
    const float title_y = art_h + 116.0f, title_room = room - page_w - 40.0f;
    fonts_.draw_text(renderer_, FontWeight::Display, fonts_.fit_display(135, 54, kTitles[step], title_room), kTitles[step],
                     margin, title_y, ink, TextAlign::Left, title_room);
    fonts_.draw_text(renderer_, FontWeight::Display, 44, page, vw - margin, title_y, sc.fg, TextAlign::Right);

    const float body = fonts_.actual_size(FontWeight::Display, 44), line_h = body * 1.1f;
    float y = title_y + 100.0f;
    const auto write = [&](const std::string& text, int max_lines) {
        for (const auto& line : fonts_.wrap(FontWeight::Display, 44, text, room, max_lines)) {
            fonts_.draw_text(renderer_, FontWeight::Display, 44, line, margin, y, soft);
            y += line_h;
        }
    };

    if (welcome_step_ == WelcomeStep::Buttons) {
        const bool pad = controller_count_ > 0;
        const float row = body * 1.5f + 28.0f;
        y += 16.0f;
        draw_hint_row(renderer_, fonts_, sc, {{pad ? "A" : "ENTER", "Open and play"}, {pad ? "B" : "BACKSPACE", "Go back"}}, margin, y, 44, room);
        draw_hint_row(renderer_, fonts_, sc,
                      {{pad ? "START" : "ESC", "Menu"}, {pad ? "SELECT + START" : "RIGHT SHIFT + ENTER", "Leave a game"}},
                      margin, y + row, 44, room);
    } else if (welcome_step_ == WelcomeStep::Colours) {
        const auto& schemes = all_schemes();
        const float pitch = room / schemes.size(), cy = y + 60.0f;
        for (size_t i = 0; i < schemes.size(); ++i) {
            const bool on = static_cast<int>(i) == scheme_idx_;
            const float h = on ? 150.0f : 110.0f, w = pitch - 40.0f;
            const float cx = margin + (static_cast<float>(i) + 0.5f) * pitch;
            if (on) draw_card_ring(renderer_, cx, cy, w, h, 0.8f, sc);
            renderer_.draw_parallelogram(0, 0, 0, cx, cy, w, h, 0, 0, 1, 1, 1, 8.0f, schemes[i].accent, schemes[i].bg);
        }
        y = cy + 146.0f;
        const float name_w = fonts_.measure_width(FontWeight::Display, 66, sc.label);
        draw_icon(renderer_, kArrowLeft, margin, y, 40, sc.accent);
        fonts_.draw_text(renderer_, FontWeight::Display, 66, sc.label, margin + 64.0f, y, ink);
        draw_icon(renderer_, kArrow, margin + 64.0f + name_w + 24.0f, y, 40, sc.accent);
    } else if (welcome_step_ == WelcomeStep::Games) {
        if (webdrop_qr_.size > 0 && !lan_ip_.empty()) {
            const float box = art_h - 40.0f;
            render_qr_box(webdrop_qr_, vw - margin - box * 0.5f, art_h * 0.5f, box);
            write("Scan the code with a phone, or open " + webdrop_url() + " and type " + webdrop_code_ + ".", 3);
        } else {
            write("Connect to Wi-Fi, then copy games from a phone or a computer.", 3);
        }
        write("To do this later, open the menu.", 2);
    } else {
        const float row = std::max(84.0f, fonts_.actual_size(FontWeight::Display, 66) * 1.2f);
        const char* names[] = {"Everyone", "Kids"};
        for (int i = 0; i < 2; ++i) {
            const bool on = welcome_kids_ == (i == 1);
            fonts_.draw_text(renderer_, FontWeight::Display, on ? 66 : 54, names[i], margin + 62.0f, y + i * row, on ? ink : soft);
            if (on) draw_icon(renderer_, kArrow, margin, y + i * row, 40, sc.accent);
        }
        y += 2 * row;
        write(welcome_kids_ ? "Only the games that you pick. A PIN protects the settings." : "All games and all settings.", 2);
    }
}

void RomakaseUi::open_search(bool all_systems) {
    if (systems_.empty()) return;
    search_open_ = true;
    search_all_systems_ = all_systems || (systems_[selected_sys_].def.id == "recent");
    search_in_results_ = false;
    search_query_.clear();
    search_row_ = 1;
    search_col_ = 0;
    search_cursor_ = 0;
    typing_ = false;
    rebuild_search_results();
    audio_.play_sfx(SfxKind::Accept);
}

void RomakaseUi::close_search() {
    search_open_ = false;
    search_in_results_ = false;
    audio_.play_sfx(SfxKind::Back);
}

void RomakaseUi::rebuild_search_results() {
    search_hits_.clear();
    if (systems_.empty()) {
        search_cursor_ = 0;
        return;
    }
    const std::string q = lowercase_ascii(search_query_);
    std::vector<SearchHit> prefix_hits;
    std::vector<SearchHit> sub_hits;

    auto scan_sys = [&](int s_idx) {
        const auto& sys = systems_[static_cast<size_t>(s_idx)];
        for (int g_idx = 0; g_idx < static_cast<int>(sys.games.size()); ++g_idx) {
            const auto& g = sys.games[static_cast<size_t>(g_idx)];
            if (q.empty()) {
                sub_hits.push_back(SearchHit{s_idx, g_idx});
                continue;
            }
            const std::string tl = lowercase_ascii(g.title);
            const size_t pos = tl.find(q);
            if (pos == 0) {
                prefix_hits.push_back(SearchHit{s_idx, g_idx});
            } else if (pos != std::string::npos) {
                sub_hits.push_back(SearchHit{s_idx, g_idx});
            } else {
                const std::string fl = lowercase_ascii(g.filename);
                if (fl.find(q) != std::string::npos) {
                    sub_hits.push_back(SearchHit{s_idx, g_idx});
                }
            }
        }
    };

    if (search_all_systems_) {
        for (int s = 0; s < static_cast<int>(systems_.size()); ++s) {
            if (systems_[static_cast<size_t>(s)].def.id == "recent") continue;
            scan_sys(s);
        }
    } else {
        scan_sys(selected_sys_);
    }

    auto cmp = [&](const SearchHit& a, const SearchHit& b) {
        const std::string& ta = systems_[static_cast<size_t>(a.sys_idx)].games[static_cast<size_t>(a.game_idx)].title;
        const std::string& tb = systems_[static_cast<size_t>(b.sys_idx)].games[static_cast<size_t>(b.game_idx)].title;
        const size_t n = std::min(ta.size(), tb.size());
        for (size_t i = 0; i < n; ++i) {
            unsigned char ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(ta[i])));
            unsigned char cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(tb[i])));
            if (ca != cb) return ca < cb;
        }
        return ta.size() < tb.size();
    };
    std::sort(prefix_hits.begin(), prefix_hits.end(), cmp);
    std::sort(sub_hits.begin(), sub_hits.end(), cmp);

    search_hits_.reserve(prefix_hits.size() + sub_hits.size());
    search_hits_.insert(search_hits_.end(), prefix_hits.begin(), prefix_hits.end());
    search_hits_.insert(search_hits_.end(), sub_hits.begin(), sub_hits.end());
    search_cursor_ = 0;
    if (search_hits_.empty()) search_in_results_ = false;
}

bool RomakaseUi::handle_search_action(Action act, double now_sec, LaunchRequest* out_launch) {
    (void)now_sec;
    if (act == Action::Filter && systems_.size() > 1) {
        if (systems_[selected_sys_].def.id != "recent") {
            search_all_systems_ = !search_all_systems_;
            rebuild_search_results();
            audio_.play_sfx(SfxKind::Move);
        }
        return false;
    }

    if (search_in_results_) {
        const int n = static_cast<int>(search_hits_.size());
        switch (act) {
            case Action::Up:
                if (n > 0) { search_cursor_ = wrap_index(search_cursor_ - 1, n); audio_.play_sfx(SfxKind::Move); }
                break;
            case Action::Down:
                if (n > 0) { search_cursor_ = wrap_index(search_cursor_ + 1, n); audio_.play_sfx(SfxKind::Move); }
                break;
            case Action::PagePrev:
                if (n > 0) { search_cursor_ = std::max(0, search_cursor_ - 5); audio_.play_sfx(SfxKind::Move); }
                break;
            case Action::PageNext:
                if (n > 0) { search_cursor_ = std::min(n - 1, search_cursor_ + 5); audio_.play_sfx(SfxKind::Move); }
                break;
            case Action::ActionY:
                search_in_results_ = false;
                audio_.play_sfx(SfxKind::Move);
                break;
            case Action::ActionX:
                if (!search_query_.empty()) {
                    search_query_.pop_back();
                    rebuild_search_results();
                }
                search_in_results_ = false;
                audio_.play_sfx(SfxKind::Back);
                break;
            case Action::Back:
                search_in_results_ = false;
                audio_.play_sfx(SfxKind::Back);
                break;
            case Action::Menu:
                close_search();
                break;
            case Action::Accept:
                if (out_launch && n > 0 && !play_time_over(now_sec)) {
                    const SearchHit hit = search_hits_[static_cast<size_t>(search_cursor_)];
                    search_open_ = false;
                    search_in_results_ = false;
                    launch_game(hit.sys_idx, hit.game_idx, *out_launch);
                    return true;
                }
                break;
            default:
                break;
        }
        return false;
    }

    const int cols = (search_row_ < 4) ? 10 : 4;
    switch (act) {
        case Action::Left:
            search_col_ = wrap_index(search_col_ - 1, cols);
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Right:
            search_col_ = wrap_index(search_col_ + 1, cols);
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Up:
            if (search_row_ == 0 && !search_hits_.empty()) {
                search_in_results_ = true;
            } else {
                search_row_ = wrap_index(search_row_ - 1, kSearchKeyRows);
                search_col_ = std::min(search_col_, (search_row_ < 4 ? 9 : 3));
            }
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::Down:
            search_row_ = wrap_index(search_row_ + 1, kSearchKeyRows);
            search_col_ = std::min(search_col_, (search_row_ < 4 ? 9 : 3));
            audio_.play_sfx(SfxKind::Move);
            break;
        case Action::PagePrev:
            if (!search_hits_.empty()) {
                search_cursor_ = wrap_index(search_cursor_ - 1, static_cast<int>(search_hits_.size()));
                audio_.play_sfx(SfxKind::Move);
            }
            break;
        case Action::PageNext:
            if (!search_hits_.empty()) {
                search_cursor_ = wrap_index(search_cursor_ + 1, static_cast<int>(search_hits_.size()));
                audio_.play_sfx(SfxKind::Move);
            }
            break;
        case Action::ActionX:
            if (!search_query_.empty()) {
                search_query_.pop_back();
                rebuild_search_results();
                audio_.play_sfx(SfxKind::Back);
            }
            break;
        case Action::ActionY:
            if (!search_hits_.empty()) {
                search_in_results_ = true;
                audio_.play_sfx(SfxKind::Move);
            }
            break;
        case Action::Back:
        case Action::Menu:
            close_search();
            break;
        case Action::Accept:
            if (search_row_ < 4) {
                if (search_query_.size() < kSearchMaxText) {
                    search_query_.push_back(kSearchKeys[search_row_][search_col_]);
                    rebuild_search_results();
                }
                audio_.play_sfx(SfxKind::Move);
            } else {
                if (search_col_ == 0) {
                    if (search_query_.size() < kSearchMaxText && !search_query_.empty() && search_query_.back() != ' ') {
                        search_query_.push_back(' ');
                        rebuild_search_results();
                    }
                    audio_.play_sfx(SfxKind::Move);
                } else if (search_col_ == 1) {
                    if (!search_query_.empty()) {
                        search_query_.pop_back();
                        rebuild_search_results();
                    }
                    audio_.play_sfx(SfxKind::Back);
                } else if (search_col_ == 2) {
                    search_query_.clear();
                    rebuild_search_results();
                    audio_.play_sfx(SfxKind::Back);
                } else if (search_col_ == 3) {
                    if (!search_hits_.empty()) {
                        search_in_results_ = true;
                        audio_.play_sfx(SfxKind::Accept);
                    }
                }
            }
            break;
        default:
            break;
    }
    return false;
}

void RomakaseUi::render_search_overlay() {
    const Scheme& sc = scheme();
    const float vw = renderer_.vw();
    renderer_.draw_rect(0.0f, 0.0f, vw, kFooterY, sc.bg.with_alpha(0.84f));

    const float box_w = std::min(1160.0f, vw - 48.0f);
    const float box_h = 776.0f;
    const float bx = (vw - box_w) * 0.5f;
    const float by = kHeaderH + (kFooterY - kHeaderH - box_h) * 0.5f;
    const float pad = 26.0f;
    const float inner_w = box_w - pad * 2.0f;

    renderer_.draw_rect(bx, by, box_w, box_h, sc.bg);
    renderer_.draw_rect_outline(bx, by, box_w, box_h, 2.0f, sc.accent);

    // Header: title, scope badge, match count
    const std::string scope_lbl = search_all_systems_
        ? "ALL SYSTEMS"
        : systems_[selected_sys_].def.name;
    fonts_.draw_text(renderer_, FontWeight::Bold, 24.0f, "SEARCH  ·  " + scope_lbl,
                     bx + pad, by + 30.0f, sc.bright_fg, TextAlign::Left, inner_w - 180.0f);
    const int n_hits = static_cast<int>(search_hits_.size());
    const std::string count_lbl = std::to_string(n_hits) + (n_hits == 1 ? " match" : " matches");
    fonts_.draw_text(renderer_, FontWeight::Medium, 22.0f, count_lbl,
                     bx + box_w - pad, by + 30.0f, sc.fg, TextAlign::Right);

    // Query well
    Color well = mix(sc.bg, Color{0, 0, 0, 1}, 0.28f);
    const float qy = by + 56.0f;
    const float qh = 52.0f;
    renderer_.draw_rect(bx + pad, qy, inner_w, qh, well);
    renderer_.draw_rect_outline(bx + pad, qy, inner_w, qh, search_in_results_ ? 1.0f : 2.0f,
                                search_in_results_ ? sc.muted : sc.accent);
    if (search_query_.empty()) {
        fonts_.draw_text(renderer_, FontWeight::Medium, 24.0f, "type to search games...",
                         bx + pad + 16.0f, qy + qh * 0.5f, sc.muted, TextAlign::Left, inner_w - 32.0f);
    } else {
        fonts_.draw_text(renderer_, FontWeight::Bold, 25.0f, search_query_ + "_",
                         bx + pad + 16.0f, qy + qh * 0.5f, sc.bright_fg, TextAlign::Left, inner_w - 32.0f);
    }

    // Results list (left) + live screenshot preview (right)
    const float res_y = qy + qh + 16.0f;
    const float res_h = 310.0f;
    const float prev_w = std::min(380.0f, inner_w * 0.36f);
    const float list_w = inner_w - prev_w - 16.0f;

    renderer_.draw_rect(bx + pad, res_y, list_w, res_h, well);
    renderer_.draw_rect_outline(bx + pad, res_y, list_w, res_h, search_in_results_ ? 2.0f : 1.0f,
                                search_in_results_ ? sc.accent : sc.muted);

    if (n_hits == 0) {
        fonts_.draw_text(renderer_, FontWeight::Medium, 23.0f, "No matching games",
                         bx + pad + list_w * 0.5f, res_y + res_h * 0.5f, sc.muted, TextAlign::Center);
    } else {
        constexpr int kVisibleRows = 5;
        const float row_h = (res_h - 12.0f) / kVisibleRows;
        int start = std::clamp(search_cursor_ - kVisibleRows / 2, 0, std::max(0, n_hits - kVisibleRows));
        for (int i = 0; i < kVisibleRows && start + i < n_hits; ++i) {
            const int idx = start + i;
            const SearchHit hit = search_hits_[static_cast<size_t>(idx)];
            const auto& sys = systems_[static_cast<size_t>(hit.sys_idx)];
            const auto& g = sys.games[static_cast<size_t>(hit.game_idx)];
            const bool active = (idx == search_cursor_);
            const float ry = res_y + 6.0f + i * row_h;
            if (active) {
                Color row_bg = search_in_results_ ? sc.accent : sc.selection;
                renderer_.draw_rect(bx + pad + 6.0f, ry + 2.0f, list_w - 12.0f, row_h - 4.0f, row_bg);
            }
            const Color title_col = (active && search_in_results_) ? sc.bg : (active ? sc.bright_fg : sc.fg);
            const float tag_w = search_all_systems_ ? 100.0f : 0.0f;
            fonts_.draw_text(renderer_, active ? FontWeight::Bold : FontWeight::Medium, 22.0f, g.title,
                             bx + pad + 18.0f, ry + row_h * 0.5f, title_col, TextAlign::Left,
                             list_w - 36.0f - tag_w);
            if (search_all_systems_) {
                const Color tag_col = (active && search_in_results_) ? sc.bg : sc.muted;
                fonts_.draw_text(renderer_, FontWeight::Bold, 17.0f, sys.def.id,
                                 bx + pad + list_w - 18.0f, ry + row_h * 0.5f, tag_col, TextAlign::Right);
            }
        }
    }

    // Preview box on the right
    const float prev_x = bx + pad + list_w + 16.0f;
    renderer_.draw_rect(prev_x, res_y, prev_w, res_h, well);
    renderer_.draw_rect_outline(prev_x, res_y, prev_w, res_h, 1.0f, sc.muted);
    if (n_hits > 0) {
        const SearchHit hit = search_hits_[static_cast<size_t>(search_cursor_)];
        const auto& sys = systems_[static_cast<size_t>(hit.sys_idx)];
        const auto& g = sys.games[static_cast<size_t>(hit.game_idx)];
        Texture tex = !g.cover_path.empty() ? textures_.get_async(g.cover_path, false, false, true) : Texture{};
        if (!tex.id) tex = textures_.get_async(scene_path(sys.def.scene), true, true);
        if (tex.id && tex.width > 0 && tex.height > 0) {
            const float max_w = prev_w - 16.0f;
            const float max_h = res_h - 16.0f;
            const float aspect = static_cast<float>(tex.width) / static_cast<float>(tex.height);
            float dw = max_w;
            float dh = dw / aspect;
            if (dh > max_h) { dh = max_h; dw = dh * aspect; }
            renderer_.draw_texture(tex.id, prev_x + (prev_w - dw) * 0.5f,
                                   res_y + (res_h - dh) * 0.5f, dw, dh, Color{1, 1, 1, 1});
        }
    }

    // On-screen keyboard (5 rows: 4x10 chars + 1x4 action bar)
    const float key_gap = 7.0f;
    const float grid_x = bx + pad;
    const float grid_y = res_y + res_h + 18.0f;
    const float key_h = 54.0f;
    const float key_w = (inner_w - key_gap * 9.0f) / 10.0f;

    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 10; ++c) {
            const bool foc = (!search_in_results_ && search_row_ == r && search_col_ == c);
            const float kx = grid_x + c * (key_w + key_gap);
            const float ky = grid_y + r * (key_h + key_gap);
            renderer_.draw_rect(kx, ky, key_w, key_h, foc ? sc.accent : sc.selection);
            fonts_.draw_text(renderer_, FontWeight::Bold, 23.0f, std::string(1, kSearchKeys[r][c]),
                             kx + key_w * 0.5f, ky + key_h * 0.5f,
                             foc ? sc.bg : sc.bright_fg, TextAlign::Center);
        }
    }

    const float ay = grid_y + 4.0f * (key_h + key_gap);
    const float act_w = (inner_w - key_gap * 3.0f) / 4.0f;
    for (int c = 0; c < 4; ++c) {
        const bool foc = (!search_in_results_ && search_row_ == 4 && search_col_ == c);
        const float kx = grid_x + c * (act_w + key_gap);
        const bool disabled = (c == 3 && n_hits == 0);
        Color fill = foc ? sc.accent : sc.selection;
        Color fg = foc ? sc.bg : (disabled ? sc.muted : sc.bright_fg);
        renderer_.draw_rect(kx, ay, act_w, key_h, fill);
        fonts_.draw_text(renderer_, FontWeight::Bold, 20.0f, kSearchActionLabels[c],
                         kx + act_w * 0.5f, ay + key_h * 0.5f, fg, TextAlign::Center);
    }
}

void RomakaseUi::render_osk_overlay() {
    const Scheme& sc = scheme();
    const float vw = renderer_.vw();
    float box_w = std::min(1020.0f, vw - 48.0f);
    float box_h = 460.0f;
    float bx = (vw - box_w) * 0.5f;
    float by = (GlRenderer::VH - box_h) * 0.5f - 20.0f;

    renderer_.draw_rect(bx, by, box_w, box_h, sc.bg);
    renderer_.draw_rect_outline(bx, by, box_w, box_h, 2.0f, sc.accent);

    const bool wifi = osk_purpose_ == OskPurpose::Wifi;
    const bool create = osk_purpose_ == OskPurpose::NewPassword;
    const bool name = osk_purpose_ == OskPurpose::ProfileName;
    const std::string title = wifi ? "PASSWORD FOR " + osk_ssid_
                            : name ? "NAME OF THE PROFILE"
                            : create ? "NEW PASSWORD, " + std::to_string(kMinPassword) + " CHARACTERS OR MORE"
                                     : "CURRENT PASSWORD";
    fonts_.draw_text(renderer_, FontWeight::Bold, 22.0f, title,
                     bx + 28.0f, by + 34.0f, sc.bright_fg, TextAlign::Left, box_w - 56.0f);

    Color well = mix(sc.bg, Color{0, 0, 0, 1}, 0.25f);
    renderer_.draw_rect(bx + 28.0f, by + 62.0f, box_w - 56.0f, 52.0f, well);
    renderer_.draw_rect_outline(bx + 28.0f, by + 62.0f, box_w - 56.0f, 52.0f, 1.0f, sc.muted);
    // A new password stays visible, because nobody can check stars. Long text shows its end.
    const std::string shown = create || name ? osk_text_ : std::string(osk_text_.size(), '*');
    const size_t room = static_cast<size_t>((box_w - 88.0f) / fonts_.measure_width(FontWeight::Medium, 24.0f, "0")) - 1;
    fonts_.draw_text(renderer_, FontWeight::Medium, 24.0f, shown.substr(shown.size() - std::min(shown.size(), room)) + "_",
                     bx + 44.0f, by + 88.0f, sc.bright_fg, TextAlign::Left, box_w - 88.0f);

    float key_gap = 8.0f;
    float grid_x = bx + 28.0f;
    float grid_y = by + 134.0f;
    float key_w = (box_w - 56.0f - key_gap * 11.0f) / 12.0f;
    float key_h = 54.0f;

    for (int r = 0; r < 4; ++r) {
        const char* row_str = osk_shift_ ? kOskUpper[r] : kOskLower[r];
        for (int c = 0; c < 12; ++c) {
            bool foc = (osk_row_ == r && osk_col_ == c);
            float kx = grid_x + c * (key_w + key_gap);
            float ky = grid_y + r * (key_h + key_gap);
            renderer_.draw_rect(kx, ky, key_w, key_h, foc ? sc.accent : sc.selection);
            fonts_.draw_text(renderer_, FontWeight::Bold, 22.0f, std::string(1, row_str[c]),
                             kx + key_w * 0.5f, ky + key_h * 0.5f,
                             foc ? sc.bg : sc.bright_fg, TextAlign::Center);
        }
    }

    float ay = grid_y + 4 * (key_h + key_gap);
    float act_w = (box_w - 56.0f - key_gap * 4.0f) / 5.0f;
    for (int c = 0; c < 5; ++c) {
        bool foc = (osk_row_ == 4 && osk_col_ == c);
        float kx = grid_x + c * (act_w + key_gap);
        Color fill = foc ? sc.accent : ((c == 0 && osk_shift_) ? sc.muted : sc.selection);
        renderer_.draw_rect(kx, ay, act_w, key_h, fill);
        const char* label = c != 3 ? kOskActionLabels[c] : wifi ? "CONNECT" : create || name ? "SAVE" : "NEXT";
        fonts_.draw_text(renderer_, FontWeight::Bold, 19.0f, label,
                         kx + act_w * 0.5f, ay + key_h * 0.5f,
                         foc ? sc.bg : sc.bright_fg, TextAlign::Center);
    }
}

void RomakaseUi::render_toast(double now_sec) {
    if (toast_text_.empty() || now_sec >= toast_until_) return;
    const Scheme& sc = scheme();
    const float vw = renderer_.vw();
    float alpha = static_cast<float>(std::min(1.0, (toast_until_ - now_sec) * 2.5));
    const auto message = fonts_.ellipsize(FontWeight::Medium, 24, toast_text_, vw - 120);
    float tw = fonts_.measure_width(FontWeight::Medium, 24, message);
    float box_w = tw + 44.0f;
    float box_h = 56.0f;
    float bx = vw * 0.5f - box_w * 0.5f;
    float by = 118.0f;

    renderer_.draw_rect(bx, by, box_w, box_h, sc.selection.with_alpha(0.95f * alpha));
    renderer_.draw_rect_outline(bx, by, box_w, box_h, 2.0f, sc.accent.with_alpha(alpha));
    fonts_.draw_text(renderer_, FontWeight::Medium, 24, message,
                     vw * 0.5f, by + box_h * 0.5f, sc.bright_fg.with_alpha(alpha), TextAlign::Center);
}

} // namespace rk
