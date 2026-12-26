#include "library.hpp"
#include "community.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/inotify.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace rk {

static std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

static std::string xml_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (s.compare(i, 5, "&amp;") == 0) { out.push_back('&'); i += 4; }
            else if (s.compare(i, 4, "&lt;") == 0) { out.push_back('<'); i += 3; }
            else if (s.compare(i, 4, "&gt;") == 0) { out.push_back('>'); i += 3; }
            else if (s.compare(i, 6, "&quot;") == 0) { out.push_back('"'); i += 5; }
            else if (s.compare(i, 6, "&apos;") == 0) { out.push_back('\''); i += 5; }
            else out.push_back(s[i]);
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

struct XmlGameMeta {
    std::string name;
    std::string desc;
    std::string genre;
    std::string players;
    std::int64_t last_played = 0;
    int play_count = 0;
    bool favorite = false;
    bool kids = false;
};

static std::int64_t parse_es_datetime(const std::string& s) {
    // ES-DE format: YYYYMMDDTHHMMSS
    if (s.size() < 15 || s[8] != 'T') return 0;
    std::tm tm{};
    try {
        tm.tm_year = std::stoi(s.substr(0, 4)) - 1900;
        tm.tm_mon = std::stoi(s.substr(4, 2)) - 1;
        tm.tm_mday = std::stoi(s.substr(6, 2));
        tm.tm_hour = std::stoi(s.substr(9, 2));
        tm.tm_min = std::stoi(s.substr(11, 2));
        tm.tm_sec = std::stoi(s.substr(13, 2));
    } catch (...) {
        return 0;
    }
    tm.tm_isdst = -1;
    std::time_t t = std::mktime(&tm);
    return t > 0 ? static_cast<std::int64_t>(t) : 0;
}

static std::string extract_tag(const std::string& block, const char* tag) {
    std::string open = std::string("<") + tag + ">";
    std::string close = std::string("</") + tag + ">";
    size_t a = block.find(open);
    if (a == std::string::npos) return {};
    a += open.size();
    size_t b = block.find(close, a);
    if (b == std::string::npos) return {};
    return xml_unescape(block.substr(a, b - a));
}

static void parse_gamelist_xml(const std::string& xml_path, std::unordered_map<std::string, XmlGameMeta>& out) {
    std::ifstream in(xml_path);
    if (!in) return;
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();

    size_t pos = 0;
    while (true) {
        size_t a = text.find("<game>", pos);
        if (a == std::string::npos) break;
        size_t b = text.find("</game>", a);
        if (b == std::string::npos) break;
        std::string block = text.substr(a + 6, b - (a + 6));
        pos = b + 7;

        std::string rel_path = extract_tag(block, "path");
        if (rel_path.empty()) continue;
        std::string fname = fs::path(rel_path).filename().string();
        if (fname.empty()) continue;

        XmlGameMeta meta;
        meta.name = extract_tag(block, "name");
        meta.desc = extract_tag(block, "desc");
        meta.genre = extract_tag(block, "genre");
        meta.players = extract_tag(block, "players");
        meta.last_played = parse_es_datetime(extract_tag(block, "lastplayed"));
        std::string pc = extract_tag(block, "playcount");
        if (!pc.empty()) {
            try { meta.play_count = std::stoi(pc); } catch (...) {}
        }
        std::string fav = to_lower(extract_tag(block, "favorite"));
        meta.favorite = (fav == "true" || fav == "1");
        const std::string kids = to_lower(extract_tag(block, "kidgame")); // the tag of ES-DE
        meta.kids = kids == "true" || kids == "1";
        out[fname] = std::move(meta);
    }
}

// Single-pass index of game art per system. The launcher shows art in a wide frame, so captures win over box art.
// O(files) instead of O(games * 20 stat calls).
static std::unordered_map<std::string, std::string> build_cover_index(
    const std::string& media_dir, const std::string& sys_id) {
    static const char* kBuckets[] = {"screenshots", "titlescreens", "miximages", "fanart", "covers"};
    std::unordered_map<std::string, std::pair<int, std::string>> best;
    std::error_code ec;
    fs::path sys_media = fs::path(media_dir) / sys_id;
    if (!fs::is_directory(sys_media, ec)) return {};

    auto ext_rank = [](const std::string& ext) -> int {
        if (ext == ".webp") return 0;
        if (ext == ".png") return 1;
        if (ext == ".jpg") return 2;
        if (ext == ".jpeg") return 3;
        return -1;
    };

    for (int b = 0; b < 5; ++b) {
        fs::path dir = sys_media / kBuckets[b];
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec) && !entry.is_symlink(ec)) continue;
            fs::path p = entry.path();
            int er = ext_rank(to_lower(p.extension().string()));
            if (er < 0) continue;
            int rank = b * 4 + er;
            std::string stem = p.stem().string();
            auto it = best.find(stem);
            if (it == best.end() || rank < it->second.first) {
                best[stem] = {rank, p.string()};
            }
        }
    }

    std::unordered_map<std::string, std::string> out;
    out.reserve(best.size());
    for (auto& [stem, entry] : best) {
        out.emplace(stem, std::move(entry.second));
    }
    return out;
}

std::vector<SystemLibrary> scan_library(const Paths& paths, const UserState& state, bool kids_only) {
    std::vector<SystemLibrary> result;
    std::error_code ec;

    for (const auto& def : all_systems()) {
        fs::path sys_dir = fs::path(paths.roms_dir) / def.id;
        if (!fs::is_directory(sys_dir, ec)) continue;

        std::unordered_set<std::string> allowed(def.extensions.begin(), def.extensions.end());
        std::vector<fs::path> raw_files;
        bool has_cue_or_m3u = false;

        if (def.id == "dreamcast") {
            // Without the core, the games cannot start.
            const char* core_dir = std::getenv("ROMAKASE_CORE_DIR");
            if (!fs::exists(fs::path(core_dir ? core_dir : "/usr/lib/libretro") / "flycast_libretro.so", ec)) continue;
            // A GDI game has many files, so it often has a folder of its own.
            for (const auto& dir : fs::directory_iterator(sys_dir, ec)) {
                if (!dir.is_directory(ec) || dir.path().filename().string().starts_with('.')) continue;
                for (const auto& entry : fs::directory_iterator(dir.path(), ec)) {
                    if (to_lower(entry.path().extension().string()) == ".gdi" && entry.is_regular_file(ec)) raw_files.push_back(entry.path());
                }
            }
        }
        for (const auto& entry : fs::directory_iterator(sys_dir, ec)) {
            if (!entry.is_regular_file(ec) && !entry.is_symlink(ec)) continue;
            fs::path p = entry.path();
            std::string fname = p.filename().string();
            if (fname.empty() || fname[0] == '.') continue;
            std::error_code sz_ec;
            if (fs::file_size(p, sz_ec) == 0 && !sz_ec) continue;
            std::string ext = to_lower(p.extension().string());
            if (allowed.find(ext) == allowed.end()) continue;
            if (ext == ".cue" || ext == ".m3u") has_cue_or_m3u = true;
            raw_files.push_back(std::move(p));
        }

        if (raw_files.empty()) continue;

        std::unordered_map<std::string, XmlGameMeta> xml_meta;
        if (def.id == "romakase") {
            for (const auto& g : installed_community_games(paths)) {
                xml_meta[g.id + ".love"] = {.name = g.name, .desc = g.desc, .genre = g.genre, .players = g.players};
            }
        }
        parse_gamelist_xml((fs::path(paths.esde_gamelists_dir) / def.id / "gamelist.xml").string(), xml_meta);
        parse_gamelist_xml((sys_dir / "gamelist.xml").string(), xml_meta);
        auto cover_index = build_cover_index(paths.media_dir, def.id);

        SystemLibrary lib;
        lib.def = def;
        lib.games.reserve(raw_files.size());
        for (const auto& p : raw_files) {
            std::string ext = to_lower(p.extension().string());
            if (def.is_cd && has_cue_or_m3u && (ext == ".bin" || ext == ".img")) {
                continue;
            }
            GameEntry g;
            g.system_id = def.id;
            g.filename = p.filename().string();
            g.path = p.string();
            std::string stem = p.stem().string();
            g.title = stem;

            auto xit = xml_meta.find(g.filename);
            if (xit != xml_meta.end()) {
                if (!xit->second.name.empty()) g.title = xit->second.name;
                g.desc = xit->second.desc;
                g.genre = xit->second.genre;
                g.players = xit->second.players;
                if (state.gamelist_history) {
                    g.last_played = xit->second.last_played;
                    g.play_count = xit->second.play_count;
                    g.favorite = xit->second.favorite;
                }
                g.kids = xit->second.kids;
            }

            GameState st = state.get_game(def.id, g.filename);
            if (st.last_played > g.last_played) g.last_played = st.last_played;
            if (st.play_count > g.play_count) g.play_count = st.play_count;
            if (state.games.find(UserState::game_key(def.id, g.filename)) != state.games.end()) {
                g.favorite = st.favorite;
            }
            g.kids = st.kids.value_or(g.kids);
            if (kids_only && !g.kids) continue;

            if (auto cit = cover_index.find(stem); cit != cover_index.end()) {
                g.cover_path = cit->second;
            }
            lib.games.push_back(std::move(g));
        }

        if (lib.games.empty()) continue;

        // Sort case-insensitively without allocating lowered strings per comparison.
        std::sort(lib.games.begin(), lib.games.end(), [](const GameEntry& a, const GameEntry& b) {
            size_t n = std::min(a.title.size(), b.title.size());
            for (size_t i = 0; i < n; ++i) {
                unsigned char ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a.title[i])));
                unsigned char cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b.title[i])));
                if (ca != cb) return ca < cb;
            }
            return a.title.size() < b.title.size();
        });

        result.push_back(std::move(lib));
    }

    // Prepend a virtual "Continue Playing" row when at least one game has play history.
    std::vector<GameEntry> recent_games;
    for (const auto& lib : result) {
        for (const auto& g : lib.games) {
            if (g.last_played > 0) recent_games.push_back(g);
        }
    }
    if (!recent_games.empty()) {
        std::sort(recent_games.begin(), recent_games.end(), [](const GameEntry& a, const GameEntry& b) {
            return a.last_played > b.last_played;
        });
        if (recent_games.size() > 20) recent_games.resize(20);

        std::string top_scene = "sushi-bar";
        for (const auto& lib : result) {
            if (lib.def.id == recent_games[0].system_id) {
                top_scene = lib.def.scene;
                break;
            }
        }
        SystemLibrary recent;
        recent.def = {"recent", "Continue Playing", "Continue", top_scene, 0.50f, "", "", false, {}};
        recent.games = std::move(recent_games);
        result.insert(result.begin(), std::move(recent));
    }

    return result;
}

// --- InotifyWatcher ---

InotifyWatcher::InotifyWatcher() {
    fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
}

InotifyWatcher::~InotifyWatcher() {
    clear_watches();
    if (fd_ >= 0) close(fd_);
}

void InotifyWatcher::clear_watches() {
    if (fd_ < 0) return;
    for (int wd : watch_fds_) {
        inotify_rm_watch(fd_, wd);
    }
    watch_fds_.clear();
}

void InotifyWatcher::reset(const std::string& roms_dir) {
    clear_watches();
    pending_ = false;
    if (fd_ < 0) return;

    const uint32_t mask = IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_DELETE | IN_CREATE;
    int root_wd = inotify_add_watch(fd_, roms_dir.c_str(), mask);
    if (root_wd >= 0) watch_fds_.push_back(root_wd);

    std::error_code ec;
    if (fs::is_directory(roms_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(roms_dir, ec)) {
            if (entry.is_directory(ec)) {
                int wd = inotify_add_watch(fd_, entry.path().c_str(), mask);
                if (wd >= 0) watch_fds_.push_back(wd);
            }
        }
    }
}

bool InotifyWatcher::poll_changed(double now_seconds) {
    if (fd_ < 0) return false;

    alignas(inotify_event) char buf[4096];
    bool saw_event = false;
    while (true) {
        ssize_t n = read(fd_, buf, sizeof(buf));
        if (n <= 0) break;
        for (const char* p = buf; p < buf + n;) {
            const auto* event = reinterpret_cast<const inotify_event*>(p);
            // The kernel sends IN_IGNORED for each watch that reset() removes. The library did not change.
            if (!(event->mask & IN_IGNORED)) saw_event = true;
            p += sizeof(inotify_event) + event->len;
        }
    }

    if (saw_event) {
        pending_ = true;
        last_event_time_ = now_seconds;
    }

    if (pending_ && (now_seconds - last_event_time_) >= 0.45) {
        pending_ = false;
        return true;
    }
    return false;
}

} // namespace rk
