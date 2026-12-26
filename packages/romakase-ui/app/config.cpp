#include "config.hpp"
#include "avatars.hpp"
#include "json.hpp"

#include <cstdlib>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace rk {

static const std::vector<Scheme>& builtin_schemes() {
    static const std::vector<Scheme> kSchemes = {
        {
            "tokyo-night", "Tokyo Night",
            Color::from_hex(0x1a1b26), Color::from_hex(0xa9b1d6), Color::from_hex(0xc0caf5),
            Color::from_hex(0x565f89), Color::from_hex(0x414868), Color::from_hex(0x7aa2f7),
            Color::from_hex(0x292e42),
        },
        {
            "catppuccin", "Catppuccin",
            Color::from_hex(0x1e1e2e), Color::from_hex(0xcdd6f4), Color::from_hex(0xcdd6f4),
            Color::from_hex(0x6c7086), Color::from_hex(0x585b70), Color::from_hex(0x89b4fa),
            Color::from_hex(0x45475a),
        },
        {
            "gruvbox", "Gruvbox",
            Color::from_hex(0x282828), Color::from_hex(0xd4be98), Color::from_hex(0xd4be98),
            Color::from_hex(0x7c6f64), Color::from_hex(0x665c54), Color::from_hex(0x7daea3),
            Color::from_hex(0x504945),
        },
        {
            "nord", "Nord",
            Color::from_hex(0x2e3440), Color::from_hex(0xd8dee9), Color::from_hex(0xd8dee9),
            Color::from_hex(0x667080), Color::from_hex(0x4c566a), Color::from_hex(0x81a1c1),
            Color::from_hex(0x434c5e),
        },
        {
            "everforest", "Everforest",
            Color::from_hex(0x2d353b), Color::from_hex(0xd3c6aa), Color::from_hex(0xd3c6aa),
            Color::from_hex(0x4f585e), Color::from_hex(0x475258), Color::from_hex(0x7fbbb3),
            Color::from_hex(0x3d484d),
        },
        {
            "kanagawa", "Kanagawa",
            Color::from_hex(0x1f1f28), Color::from_hex(0xdcd7ba), Color::from_hex(0xdcd7ba),
            Color::from_hex(0x727169), Color::from_hex(0x54546d), Color::from_hex(0xdcd7ba),
            Color::from_hex(0x363646),
        },
        {
            "matte-black", "Matte Black",
            Color::from_hex(0x121212), Color::from_hex(0xbebebe), Color::from_hex(0xbebebe),
            Color::from_hex(0x555555), Color::from_hex(0x333333), Color::from_hex(0xe68e0d),
            Color::from_hex(0x2a2a2a),
        },
        {
            "ristretto", "Ristretto",
            Color::from_hex(0x2c2525), Color::from_hex(0xe6d9db), Color::from_hex(0xe6d9db),
            Color::from_hex(0x72696a), Color::from_hex(0x72696a), Color::from_hex(0xf38d70),
            Color::from_hex(0x403e41),
        },
        {
            "retro-82", "Retro 82",
            Color::from_hex(0x05182e), Color::from_hex(0xf6dcac), Color::from_hex(0xf6dcac),
            Color::from_hex(0x3f8f8a), Color::from_hex(0x2a6b78), Color::from_hex(0xfaa968),
            Color::from_hex(0x134e5a),
        },
        {
            "hackerman", "Hackerman",
            Color::from_hex(0x0b0c16), Color::from_hex(0xddf7ff), Color::from_hex(0xddf7ff),
            Color::from_hex(0x6a6e95), Color::from_hex(0x2d3450), Color::from_hex(0x82fb9c),
            Color::from_hex(0x1f253a),
        },
        {
            "lumon", "Lumon",
            Color::from_hex(0x16242d), Color::from_hex(0xd6e2ee), Color::from_hex(0xf2fcff),
            Color::from_hex(0x4d86b0), Color::from_hex(0x304860), Color::from_hex(0x8bc9eb),
            Color::from_hex(0x243d56),
        },
        {
            "ethereal", "Ethereal",
            Color::from_hex(0x060b1e), Color::from_hex(0xffcead), Color::from_hex(0xffcead),
            Color::from_hex(0x6d7db6), Color::from_hex(0x6d7db6), Color::from_hex(0x7d82d9),
            Color::from_hex(0x252e56),
        },
    };
    return kSchemes;
}

static std::vector<Scheme>& scheme_list() {
    static std::vector<Scheme> list = builtin_schemes();
    return list;
}

const std::vector<Scheme>& all_schemes() { return scheme_list(); }

int find_scheme_index(const std::string& id) {
    const auto& schemes = all_schemes();
    const auto it = std::find_if(schemes.begin(), schemes.end(), [&](const Scheme& s) { return s.id == id; });
    return it == schemes.end() ? 0 : static_cast<int>(it - schemes.begin());
}

bool is_builtin_scheme(const std::string& id) {
    const auto& schemes = builtin_schemes();
    return std::any_of(schemes.begin(), schemes.end(), [&](const Scheme& s) { return s.id == id; });
}

// --- Colour schemes and shaders from files ---

bool valid_look_id(const std::string& id) {
    return !id.empty() && id.size() <= 40 && id[0] != '-' &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") == std::string::npos;
}

static std::vector<std::string> look_ids(const std::string& dir, const char* extension) {
    std::vector<std::string> ids;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        const std::string id = entry.path().stem().string();
        if (entry.path().extension() == extension && valid_look_id(id) && entry.is_regular_file(ec)) ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

static std::string trim(const std::string& s);

std::optional<Scheme> parse_scheme(const std::string& id, const std::string& text) {
    Scheme scheme;
    scheme.id = scheme.label = id;
    const struct { const char* key; Color& color; } colors[] = {
        {"bg", scheme.bg}, {"fg", scheme.fg}, {"bright_fg", scheme.bright_fg}, {"dark_fg", scheme.dark_fg},
        {"muted", scheme.muted}, {"accent", scheme.accent}, {"selection", scheme.selection}};
    size_t found = 0;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        line = trim(line);
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (key == "label" && !value.empty()) scheme.label = value;
        for (const auto& c : colors) {
            if (key != c.key) continue;
            if (value.size() != 7 || value[0] != '#' || value.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return {};
            c.color = Color::from_hex(static_cast<uint32_t>(std::stoul(value.substr(1), nullptr, 16)));
            ++found;
        }
    }
    if (found != std::size(colors)) return {};
    return scheme;
}

void load_user_schemes(const std::string& dir) {
    auto& schemes = scheme_list();
    schemes = builtin_schemes();
    for (const auto& id : look_ids(dir, ".conf")) {
        std::ifstream in(fs::path(dir) / (id + ".conf"));
        std::ostringstream text;
        text << in.rdbuf();
        if (is_builtin_scheme(id)) continue;
        if (auto scheme = parse_scheme(id, text.str())) schemes.push_back(std::move(*scheme));
    }
}

bool is_builtin_shader(const std::string& name) { return name == "sharp" || name == "crt" || name == "lcd" || name == "none"; }

std::vector<std::string> user_shaders(const std::string& dir) {
    auto ids = look_ids(dir, ".glsl");
    std::erase_if(ids, is_builtin_shader);
    return ids;
}

std::string shader_source(const std::string& dir, const std::string& name) {
    if (name.empty() || name[0] == '/' || is_builtin_shader(name)) return name;
    return (fs::path(dir) / (name + ".glsl")).string();
}

const std::vector<SystemDef>& all_systems() {
    // Primary ring order matches DESIGN.md and Hero.astro; regional aliases follow.
    static const std::vector<SystemDef> kSystems = {
        {"romakase", "Romakase", "Romakase", "sushi-bar", 0.45f, "love", "crt", false,
         {".love"}},
        {"snes", "Super Nintendo", "SNES", "snes", 0.50f, "snes9x", "crt", false,
         {".sfc", ".smc", ".swc", ".fig", ".bs", ".st", ".zip", ".7z"}},
        {"megadrive", "Mega Drive", "Mega Drive", "megadrive", 0.46f, "genesis_plus_gx", "crt", false,
         {".md", ".smd", ".gen", ".bin", ".68k", ".sgd", ".zip", ".7z"}},
        {"n64", "Nintendo 64", "N64", "n64", 0.50f, "mupen64plus_next", "sharp", false,
         {".z64", ".n64", ".v64", ".ndd", ".zip", ".7z"}},
        // No scene of its own yet
        {"dreamcast", "Dreamcast", "DC", "sushi-bar", 0.45f, "flycast", "sharp", true,
         {".chd", ".gdi", ".cue", ".cdi", ".m3u"}},
        {"mastersystem", "Master System", "SMS", "mastersystem", 0.50f, "genesis_plus_gx", "crt", false,
         {".sms", ".bin", ".sg", ".zip", ".7z"}},
        {"gb", "Game Boy", "GB", "gb", 0.50f, "mgba", "lcd", false,
         {".gb", ".dmg", ".zip", ".7z"}},
        {"gamegear", "Game Gear", "GG", "gamegear", 0.50f, "genesis_plus_gx", "lcd", false,
         {".gg", ".bin", ".sms", ".zip", ".7z"}},
        {"pcengine", "PC Engine", "PCE", "pcengine", 0.50f, "mednafen_pce_fast", "crt", false,
         {".pce", ".sgx", ".zip", ".7z"}},
        {"psx", "PlayStation", "PS1", "psx", 0.50f, "mednafen_psx_hw", "sharp", true,
         {".chd", ".cue", ".m3u", ".pbp", ".iso", ".bin", ".img"}},
        {"gba", "Game Boy Advance", "GBA", "gba", 0.50f, "mgba", "lcd", false,
         {".gba", ".agb", ".mb", ".bin", ".zip", ".7z"}},
        {"nes", "Nintendo", "NES", "nes", 0.515f, "nestopia", "crt", false,
         {".nes", ".unf", ".unif", ".fds", ".zip", ".7z"}},
        {"gbc", "Game Boy Color", "GBC", "gbc", 0.50f, "mgba", "lcd", false,
         {".gbc", ".gb", ".zip", ".7z"}},
        {"dos", "MS-DOS", "MS-DOS", "dos", 0.50f, "dosbox_pure", "sharp", false,
         {".zip", ".dosz", ".exe", ".com", ".bat", ".iso", ".chd", ".cue", ".img", ".ima", ".vhd", ".m3u", ".m3u8"}},
        {"c64", "Commodore 64", "C64", "c64", 0.50f, "vice_x64", "crt", false,
         {".d64", ".d71", ".d81", ".g64", ".t64", ".tap", ".prg", ".p00", ".crt", ".m3u", ".zip", ".7z"}},
        {"amiga", "Amiga", "Amiga", "amiga", 0.50f, "puae2021", "crt", false,
         {".adf", ".adz", ".dms", ".fdi", ".hdf", ".hdz", ".lha", ".cue", ".ccd", ".iso", ".chd", ".m3u", ".uae",
          ".zip", ".7z"}},

        // Regional and add-on folders from config/defaults.yml
        {"sfc", "Super Famicom", "SFC", "sfc", 0.50f, "snes9x", "crt", false,
         {".sfc", ".smc", ".swc", ".fig", ".bs", ".st", ".zip", ".7z"}},
        {"famicom", "Famicom", "Famicom", "famicom", 0.50f, "nestopia", "crt", false,
         {".nes", ".unf", ".unif", ".fds", ".zip", ".7z"}},
        {"fds", "Famicom Disk System", "FDS", "fds", 0.50f, "nestopia", "crt", false,
         {".fds", ".nes", ".zip", ".7z"}},
        {"sg-1000", "SG-1000", "SG-1000", "sg-1000", 0.50f, "genesis_plus_gx", "crt", false,
         {".sg", ".sc", ".sf7", ".bin", ".zip", ".7z"}},
        {"genesis", "Sega Genesis", "Genesis", "genesis", 0.50f, "genesis_plus_gx", "crt", false,
         {".md", ".smd", ".gen", ".bin", ".68k", ".sgd", ".zip", ".7z"}},
        {"segacd", "Sega CD", "Sega CD", "segacd", 0.50f, "genesis_plus_gx", "crt", true,
         {".chd", ".cue", ".iso", ".m3u"}},
        {"megacd", "Mega-CD", "Mega-CD", "megacd", 0.50f, "genesis_plus_gx", "crt", true,
         {".chd", ".cue", ".iso", ".m3u"}},
        {"pcenginecd", "PC Engine CD", "PC Engine CD", "pcenginecd", 0.50f, "mednafen_pce_fast", "crt", true,
         {".chd", ".cue", ".ccd", ".m3u"}},
        {"tg16", "TurboGrafx-16", "TurboGrafx-16", "tg16", 0.50f, "mednafen_pce_fast", "crt", false,
         {".pce", ".sgx", ".zip", ".7z"}},
        {"tg-cd", "TurboGrafx-CD", "TurboGrafx-CD", "tg-cd", 0.50f, "mednafen_pce_fast", "crt", true,
         {".chd", ".cue", ".ccd", ".m3u"}},
    };
    return kSystems;
}

size_t conf_separator(const std::string& line) {
    const size_t eq = line.find('=');
    const size_t game = line.find("[\"");
    if (game == std::string::npos || game > eq) return eq;
    const size_t end = line.find("\"].", game + 2);
    return end == std::string::npos ? eq : line.find('=', end);
}

static std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

static bool split_conf_line(const std::string& raw, std::string& out_key, std::string& out_val) {
    std::string line = trim(raw);
    if (line.empty() || line[0] == '#') return false;
    size_t eq = conf_separator(line);
    if (eq == std::string::npos) return false;
    out_key = trim(line.substr(0, eq));
    out_val = trim(line.substr(eq + 1));
    if (out_val.size() >= 2 && out_val.front() == out_val.back() &&
        (out_val.front() == '"' || out_val.front() == '\'')) {
        out_val = out_val.substr(1, out_val.size() - 2);
    }
    return !out_key.empty();
}

std::string RomakaseConf::make_full_key(const std::string& scope, const std::string& game, const std::string& key) {
    if (game.empty()) return scope + "." + key;
    return scope + "[\"" + game + "\"]." + key;
}

bool RomakaseConf::load(const std::string& path) {
    lines_.clear();
    values_.clear();
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        lines_.push_back(line);
        std::string k, v;
        if (split_conf_line(line, k, v)) {
            values_[k] = v;
        }
    }
    return true;
}

bool RomakaseConf::save(const std::string& path) const {
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        for (const auto& line : lines_) {
            out << line << '\n';
        }
        if (!out.good()) return false;
    }
    fs::rename(tmp, path, ec);
    return !ec;
}

std::string RomakaseConf::get(const std::string& scope, const std::string& game, const std::string& key) const {
    auto it = values_.find(make_full_key(scope, game, key));
    return it == values_.end() ? std::string{} : it->second;
}

void RomakaseConf::set(const std::string& scope, const std::string& game, const std::string& key, const std::string& value) {
    std::string full = make_full_key(scope, game, key);
    values_[full] = value;
    std::string formatted = full + "=" + value;
    int last_match = -1;
    for (int i = 0; i < static_cast<int>(lines_.size()); ++i) {
        std::string k, v;
        if (split_conf_line(lines_[i], k, v) && k == full) {
            last_match = i;
        }
    }
    if (last_match >= 0) {
        lines_[last_match] = formatted;
    } else {
        lines_.push_back(formatted);
    }
}

void RomakaseConf::remove(const std::string& scope, const std::string& game, const std::string& key) {
    std::string full = make_full_key(scope, game, key);
    values_.erase(full);
    std::vector<std::string> kept;
    kept.reserve(lines_.size());
    for (const auto& line : lines_) {
        std::string k, v;
        if (split_conf_line(line, k, v) && k == full) continue;
        kept.push_back(line);
    }
    lines_ = std::move(kept);
}

// --- Profiles ---

bool valid_profile(const std::string& id) {
    if (id == kMainProfile) return true;
    return id.size() >= 2 && id.size() <= 4 && id[0] == 'p' &&
           std::all_of(id.begin() + 1, id.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::vector<Profile> load_profiles(const RomakaseConf& conf) {
    std::vector<Profile> profiles;
    std::istringstream list(std::string(kMainProfile) + "," + conf.get("profile", "", "list"));
    for (std::string id; std::getline(list, id, ',') && profiles.size() < kMaxProfiles;) {
        id = trim(id);
        if (!valid_profile(id) || std::any_of(profiles.begin(), profiles.end(), [&](const Profile& p) { return p.id == id; }))
            continue;
        std::string name = conf.get("profile", "", id + ".name");
        if (name.empty()) name = "Player " + (id == kMainProfile ? "1" : id.substr(1));
        // Without a choice, each profile gets another picture.
        int avatar = id == kMainProfile ? 0 : std::atoi(id.c_str() + 1) * 17 % kAvatarCount;
        const std::string chosen = conf.get("profile", "", id + ".avatar");
        for (int i = 0; i < kAvatarCount; ++i) {
            if (kAvatars[i] == chosen) avatar = i;
        }
        profiles.push_back({id, name, avatar});
    }
    return profiles;
}

std::string active_profile(const RomakaseConf& conf) {
    const std::string active = conf.get("profile", "", "active");
    for (const auto& profile : load_profiles(conf)) {
        if (profile.id == active) return active;
    }
    return kMainProfile;
}

// --- UserState ---

std::string UserState::game_key(const std::string& system_id, const std::string& filename) {
    return system_id + "/" + filename;
}

bool UserState::load(const std::string& path) {
    last_system.clear();
    games.clear();
    kids_day.clear();
    kids_seconds = kids_extra = 0;
    std::ifstream in(path);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string content = ss.str();

    JsonCursor cur{content, 0};
    if (!cur.consume('{')) return false;
    while (cur.pos < content.size() && !cur.consume('}')) {
        std::string key;
        if (!cur.parse_string(key) || !cur.consume(':')) break;
        if (key == "last_system") {
            cur.parse_string(last_system);
        } else if (key == "kids_day") {
            cur.parse_string(kids_day);
        } else if (key == "kids_seconds") {
            cur.parse_int64(kids_seconds);
        } else if (key == "kids_extra") {
            cur.parse_int64(kids_extra);
        } else if (key == "games") {
            if (cur.consume('{')) {
                while (cur.pos < content.size() && !cur.consume('}')) {
                    std::string gkey;
                    if (!cur.parse_string(gkey) || !cur.consume(':')) break;
                    GameState st;
                    if (cur.consume('{')) {
                        while (cur.pos < content.size() && !cur.consume('}')) {
                            std::string f;
                            if (!cur.parse_string(f) || !cur.consume(':')) break;
                            if (f == "last_played") {
                                cur.parse_int64(st.last_played);
                            } else if (f == "play_count") {
                                std::int64_t n = 0;
                                if (cur.parse_int64(n)) st.play_count = static_cast<int>(n);
                            } else if (f == "favorite") {
                                cur.parse_bool(st.favorite);
                            } else if (f == "kids") {
                                bool kids = false;
                                if (cur.parse_bool(kids)) st.kids = kids;
                            } else {
                                cur.skip_value();
                            }
                            cur.consume(',');
                        }
                    } else {
                        cur.skip_value();
                    }
                    games[gkey] = st;
                    cur.consume(',');
                }
            }
        } else {
            cur.skip_value();
        }
        cur.consume(',');
    }
    return true;
}

bool UserState::save(const std::string& path) const {
    std::error_code ec;
    fs::path p(path);
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return false;
        out << "{\n";
        out << "  \"last_system\": \"" << json_escape(last_system) << "\",\n";
        if (!kids_day.empty()) {
            out << "  \"kids_day\": \"" << json_escape(kids_day) << "\",\n";
            out << "  \"kids_seconds\": " << kids_seconds << ",\n";
            out << "  \"kids_extra\": " << kids_extra << ",\n";
        }
        out << "  \"games\": {\n";
        bool first = true;
        for (const auto& [k, st] : games) {
            if (!first) out << ",\n";
            first = false;
            out << "    \"" << json_escape(k) << "\": {\"last_played\": " << st.last_played
                << ", \"play_count\": " << st.play_count
                << ", \"favorite\": " << (st.favorite ? "true" : "false");
            if (st.kids) out << ", \"kids\": " << (*st.kids ? "true" : "false");
            out << "}";
        }
        out << "\n  }\n}\n";
        if (!out.good()) return false;
    }
    fs::rename(tmp, path, ec);
    return !ec;
}

GameState UserState::get_game(const std::string& system_id, const std::string& filename) const {
    auto it = games.find(game_key(system_id, filename));
    return it == games.end() ? GameState{} : it->second;
}

void UserState::record_play(const std::string& system_id, const std::string& filename, std::int64_t timestamp) {
    auto& st = games[game_key(system_id, filename)];
    st.last_played = timestamp;
    st.play_count += 1;
}

std::string format_relative_time(std::int64_t epoch_seconds, std::int64_t now_seconds) {
    if (epoch_seconds <= 0) return "new";
    std::int64_t diff = now_seconds - epoch_seconds;
    if (diff < 60) return "just now";
    if (diff < 3600) {
        std::int64_t m = diff / 60;
        return std::to_string(m) + (m == 1 ? " min ago" : " mins ago");
    }
    if (diff < 86400) {
        std::int64_t h = diff / 3600;
        return std::to_string(h) + (h == 1 ? " hour ago" : " hours ago");
    }
    std::int64_t d = diff / 86400;
    if (d < 30) return std::to_string(d) + (d == 1 ? " day ago" : " days ago");
    std::int64_t mo = d / 30;
    if (mo < 12) return std::to_string(mo) + (mo == 1 ? " month ago" : " months ago");
    std::int64_t y = d / 365;
    return std::to_string(y) + (y == 1 ? " year ago" : " years ago");
}

} // namespace rk
