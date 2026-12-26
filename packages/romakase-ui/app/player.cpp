#include "config.hpp"
#include "configgen.hpp"
#include "core_audio.hpp"
#include "core_input.hpp"
#include "core_states.hpp"
#include "core_video.hpp"
#include "font.hpp"
#include "gl_api.hpp"
#include "gl_renderer.hpp"
#include "libretro_core.hpp"
#include "pause_menu.hpp"
#include "play_time.hpp"
#include "volume_osd.hpp"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>
#include <string>
#include <time.h>
#include <vector>

namespace fs = std::filesystem;

namespace rk {

namespace {

int64_t monotonic_ns() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + static_cast<int64_t>(ts.tv_nsec);
}

void sleep_until_ns(int64_t target_ns, int64_t spin_ns) {
    int64_t now = monotonic_ns();
    if (now >= target_ns) return;

    // Sleep until spin_ns before deadline, then spin with CPU relax hint for tight pacing.
    int64_t coarse_ns = target_ns - spin_ns;
    if (coarse_ns > now) {
        struct timespec ts{};
        ts.tv_sec = static_cast<time_t>(coarse_ns / 1000000000LL);
        ts.tv_nsec = static_cast<long>(coarse_ns % 1000000000LL);
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
    }
    while (monotonic_ns() < target_ns) {
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
        asm volatile("yield" ::: "memory");
#endif
    }
}

std::string timestamp_str() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d%02d%02d-%02d%02d%02d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                  tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

double detect_display_hz(SDL_Window* win) {
    SDL_DisplayMode mode{};
    int idx = SDL_GetWindowDisplayIndex(win);
    if (idx < 0) idx = 0;
    if (SDL_GetCurrentDisplayMode(idx, &mode) == 0 && mode.refresh_rate > 0) {
        return static_cast<double>(mode.refresh_rate);
    }
    return 60.0;
}

bool create_gl_window_and_context(const PlayerConfig& cfg,
                                  const LibretroCore& core,
                                  SDL_Window*& out_win,
                                  SDL_GLContext& out_ctx,
                                  bool& out_is_gles) {
    out_win = nullptr;
    out_ctx = nullptr;
    out_is_gles = true;

    struct GlAttempt {
        int profile;
        int major;
        int minor;
        bool is_gles;
    };
    std::vector<GlAttempt> attempts;

    if (core.hw_render_enabled()) {
        const auto& hw = core.hw_render();
        if (hw.context_type == RETRO_HW_CONTEXT_OPENGL_CORE) {
            int maj = hw.version_major ? static_cast<int>(hw.version_major) : 3;
            int min = hw.version_major ? static_cast<int>(hw.version_minor) : 3;
            attempts.push_back({SDL_GL_CONTEXT_PROFILE_CORE, maj, min, false});
            if (maj != 3 || min != 3) {
                attempts.push_back({SDL_GL_CONTEXT_PROFILE_CORE, 3, 3, false});
            }
        } else if (hw.context_type == RETRO_HW_CONTEXT_OPENGL) {
            attempts.push_back({SDL_GL_CONTEXT_PROFILE_COMPATIBILITY, 3, 2, false});
            attempts.push_back({SDL_GL_CONTEXT_PROFILE_CORE, 3, 3, false});
        } else if (hw.context_type == RETRO_HW_CONTEXT_OPENGLES_VERSION) {
            int maj = hw.version_major ? static_cast<int>(hw.version_major) : 3;
            int min = hw.version_major ? static_cast<int>(hw.version_minor) : 0;
            attempts.push_back({SDL_GL_CONTEXT_PROFILE_ES, maj, min, true});
            if (maj != 3 || min != 0) {
                attempts.push_back({SDL_GL_CONTEXT_PROFILE_ES, 3, 0, true});
            }
        } else {
            attempts.push_back({SDL_GL_CONTEXT_PROFILE_ES, 3, 0, true});
        }
    } else {
        attempts.push_back({SDL_GL_CONTEXT_PROFILE_ES, 3, 0, true});
        attempts.push_back({SDL_GL_CONTEXT_PROFILE_CORE, 3, 3, false});
    }

    const bool headless = (std::getenv("ROMAKASE_PLAY_HEADLESS") != nullptr);
    Uint32 win_flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI;
    if (headless) {
        win_flags |= SDL_WINDOW_HIDDEN;
    } else if (cfg.windowed) {
        win_flags |= SDL_WINDOW_RESIZABLE;
    } else {
        win_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    }

    const int req_w = cfg.windowed || headless ? cfg.window_w : 1920;
    const int req_h = cfg.windowed || headless ? cfg.window_h : 1080;

    // gamescope uses X11 windows. X11 shows a window before it has a picture, as a black screen. Keep the
    // window transparent until its first picture, so that the loading screen of the launcher stays visible.
    const char* driver = SDL_GetCurrentVideoDriver();
    const bool transparent = !headless && driver && std::strcmp(driver, "x11") == 0;
    if (transparent) win_flags |= SDL_WINDOW_HIDDEN;

    for (const auto& a : attempts) {
        SDL_GL_ResetAttributes();
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, a.profile);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, a.major);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, a.minor);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        if (core.hw_render_enabled()) {
            if (core.hw_render().depth) SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
            if (core.hw_render().stencil) SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
        }

        SDL_Window* win = SDL_CreateWindow(
            ("Romakase - " + cfg.rom_stem).c_str(),
            SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            req_w, req_h, win_flags);
        if (!win) continue;
        if (transparent) {
            SDL_SetWindowOpacity(win, 0);
            SDL_ShowWindow(win);
        }

        SDL_GLContext ctx = SDL_GL_CreateContext(win);
        if (!ctx) {
            SDL_DestroyWindow(win);
            continue;
        }
        if (!rk::gl::load(a.is_gles)) {
            SDL_GL_DeleteContext(ctx);
            SDL_DestroyWindow(win);
            continue;
        }
        if (const char* dbg = std::getenv("ROMAKASE_DEBUG"); dbg && *dbg && std::strcmp(dbg, "0") != 0) {
            const auto* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
            const auto* ren = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            std::fprintf(stderr, "romakase-play: GL context ready (%s | %s)\n",
                         ver ? ver : "unknown", ren ? ren : "unknown");
        }
        out_win = win;
        out_ctx = ctx;
        out_is_gles = a.is_gles;
        return true;
    }
    return false;
}

} // namespace

int run_player_with_config(const PlayerConfig& initial_cfg) {
    PlayerConfig cfg = initial_cfg;

    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "0");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "romakase-play: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    // Optional automated test harness env vars:
    //   ROMAKASE_PLAY_FRAMES=N     run N frames then exit cleanly with stats
    //   ROMAKASE_PLAY_SHOT=path    capture screenshot at the end of run
    //   ROMAKASE_PLAY_MENU_SHOT=path  capture screenshot with pause menu open
    int max_frames = 0;
    if (const char* v = std::getenv("ROMAKASE_PLAY_FRAMES")) {
        max_frames = std::max(0, std::atoi(v));
    }
    const std::string auto_shot = std::getenv("ROMAKASE_PLAY_SHOT") ? std::getenv("ROMAKASE_PLAY_SHOT") : "";
    // ROMAKASE_PLAY_MENU_PRESS=down,a presses these buttons in the menu before the screenshot.
    const std::string auto_menu_press = std::getenv("ROMAKASE_PLAY_MENU_PRESS") ? std::getenv("ROMAKASE_PLAY_MENU_PRESS") : "";
    const std::string auto_menu_shot = std::getenv("ROMAKASE_PLAY_MENU_SHOT") ? std::getenv("ROMAKASE_PLAY_MENU_SHOT") : "";

    int exit_code = 0;
    SDL_Window* window = nullptr;
    SDL_GLContext gl_ctx = nullptr;
    bool is_gles = true;

    {
        LibretroCore core;
        CoreVideo video;
        CoreAudio audio;
        CoreInput input;
        CoreStates states;

        bool loading_auto = false;
        std::string toast_text;
        double toast_until = 0.0;
        double now_sec = 0.0;

        auto show_toast = [&](const std::string& msg, double dur = 2.0) {
            toast_text = msg;
            toast_until = now_sec + dur;
        };

        // Wire callbacks before loading core.
        bool new_picture = true; // false if the core repeats the last picture
        core.on_video = [&](const void* data, unsigned w, unsigned h, size_t pitch) {
            new_picture = data != nullptr;
            video.submit_frame(data, w, h, pitch);
        };
        core.on_audio_sample = [&](int16_t l, int16_t r) {
            audio.push_sample(l, r);
        };
        core.on_audio_batch = [&](const int16_t* data, size_t frames) -> size_t {
            return audio.push_batch(data, frames);
        };
        core.on_input_poll = [&]() {
            // The main loop polls SDL once per frame before retro_run().
            input.latch_mouse();
        };
        core.on_input_state = [&](unsigned port, unsigned dev, unsigned idx, unsigned id) -> int16_t {
            return input.query_state(port, dev, idx, id);
        };
        core.on_rumble = [&](unsigned port, retro_rumble_effect eff, uint16_t strength) -> bool {
            return input.set_rumble(port, eff, strength);
        };
        core.on_get_hw_framebuffer = [&]() -> uintptr_t {
            return video.hw_framebuffer_id();
        };
        core.on_geometry_changed = [&](const retro_game_geometry& g) {
            video.set_geometry(g.base_width, g.base_height, g.aspect_ratio);
        };
        core.on_av_info_changed = [&](const retro_system_av_info& av) {
            video.set_geometry(av.geometry.base_width, av.geometry.base_height, av.geometry.aspect_ratio);
            audio.set_core_rate(av.timing.sample_rate);
        };
        core.on_message = [&](const std::string& msg, unsigned frames) {
            if (!loading_auto) show_toast(msg, std::clamp(static_cast<double>(frames) / 60.0, 1.5, 4.0));
        };

        std::string err;
        if (!core.load(cfg, true, err)) {
            std::fprintf(stderr, "romakase-play: %s\n", err.c_str());
            exit_code = 1;
            goto cleanup_sdl;
        }

        if (!create_gl_window_and_context(cfg, core, window, gl_ctx, is_gles)) {
            // If HW-render context failed (e.g. headless or limited GPU), retry software fallback.
            if (core.hw_render_enabled()) {
                std::fprintf(stderr, "romakase-play: HW GL context failed, retrying software renderer\n");
                // Detect available LLE RSP plugin before unloading mupen64plus_next for Angrylion fallback.
                std::string n64_sw_rsp;
                if (cfg.system_id == "n64" || cfg.core_name == "mupen64plus_next") {
                    for (const auto& opt : core.options()) {
                        if (opt.key != "mupen64plus-rsp-plugin") continue;
                        for (const auto& [val, lbl] : opt.values) {
                            if (val == "parallel") { n64_sw_rsp = "parallel"; break; }
                            if (val == "cxd4" && n64_sw_rsp.empty()) n64_sw_rsp = "cxd4";
                        }
                    }
                }
                core.unload();
                cfg.core_options["beetle_psx_hw_renderer"] = "software";
                if (cfg.system_id == "n64" || cfg.core_name == "mupen64plus_next") {
                    cfg.core_options["mupen64plus-rdp-plugin"] = "angrylion";
                    if (!n64_sw_rsp.empty()) {
                        cfg.core_options["mupen64plus-rsp-plugin"] = n64_sw_rsp;
                    }
                }
                if (!core.load(cfg, false, err) || !create_gl_window_and_context(cfg, core, window, gl_ctx, is_gles)) {
                    std::fprintf(stderr, "romakase-play: failed to initialize GL context: %s\n", err.c_str());
                    exit_code = 1;
                    goto cleanup_sdl;
                }
            } else {
                std::fprintf(stderr, "romakase-play: failed to initialize GL context: %s\n", SDL_GetError());
                exit_code = 1;
                goto cleanup_sdl;
            }
        }

        SDL_ShowCursor(SDL_DISABLE);

        const auto& av = core.av_info();
        const bool hw = core.hw_render_enabled();
        if (!video.init(shader_source(cfg.shaders_dir, cfg.shader), cfg.scaling, cfg.aspect, cfg.smooth,
                        hw, hw ? core.hw_render().depth : false,
                        hw ? core.hw_render().stencil : false,
                        hw ? core.hw_render().bottom_left_origin : true,
                        av.geometry.max_width, av.geometry.max_height)) {
            std::fprintf(stderr, "romakase-play: CoreVideo init failed\n");
            exit_code = 1;
            goto cleanup_sdl;
        }
        video.set_pixel_format(core.pixel_format());
        video.set_geometry(av.geometry.base_width, av.geometry.base_height, av.geometry.aspect_ratio);
        video.set_rotation(core.rotation());

        // Notify HW core that the GL context and FBO are ready.
        if (hw) {
            video.begin_hw_core_frame();
            core.hw_context_reset();
            video.end_hw_core_frame();
        }

        // Lazily initialize HUD/Game Menu renderer & FreeType on first use for instant game startup.
        GlRenderer ui_renderer;
        FontManager fonts;
        bool ui_attempted = false;
        bool ui_ready = false;
        auto ensure_ui = [&]() -> bool {
            if (!ui_attempted) {
                ui_attempted = true;
                ui_ready = ui_renderer.init(true) && fonts.init(cfg.fonts_dir);
                if (!ui_ready) {
                    std::fprintf(stderr, "romakase-play: warning: HUD/pause menu renderer unavailable\n");
                }
                video.invalidate_gl_state();
            }
            return ui_ready;
        };

        const bool skip_audio = (std::getenv("ROMAKASE_PLAY_HEADLESS") != nullptr);
        if (!skip_audio) {
            audio.init(av.timing.sample_rate, cfg.audio_latency_ms, cfg.handheld);
            audio.set_rebuffer(cfg.system_id == "dreamcast");
        }

        // Left stick mirrors D-pad on 8/16-bit consoles & handhelds; N64 and Dreamcast use the native analog stick.
        // A computer has its own use for the stick, such as the mouse.
        const bool computer = core.has_keyboard();
        const bool analog_dpad = (cfg.system_id != "n64" && cfg.system_id != "dreamcast") && !computer;
        input.init(cfg, analog_dpad);
        if (computer) {
            // VICE and PUAE expect that the cursor keys move the joystick. They have an option to change that.
            const bool cursor_joystick = std::any_of(core.options().begin(), core.options().end(), [](const CoreOption& o) {
                return o.key.ends_with("_physical_keyboard_pass_through");
            });
            // VICE and PUAE leave a port empty until the player names a controller for it.
            for (unsigned port = 0; port < 4; ++port) core.set_controller_device(port, RETRO_DEVICE_JOYPAD);
            input.set_computer(cursor_joystick, [&core](bool down, unsigned key, uint16_t modifiers) {
                core.key_event(down, key, modifiers);
            });
        }

        states.init(cfg, core);
        states.load_battery_saves();

        // Warm-up 1 frame before auto-load so cores (mGBA, Snes9x, Beetle PSX) finish internal init.
        if (cfg.autosave) {
            if (hw) video.begin_hw_core_frame();
            core.run_frame();
            const bool loaded_auto = !computer && states.load_auto();
            if (hw) video.end_hw_core_frame();
            if (loaded_auto) {
                show_toast("Resumed auto-save", 1.8);
            }
        }

        // DOS accepts a state only while the game runs, so the player tries again until then.
        bool auto_pending = computer && states.has_auto();
        double next_auto_try = 0.0;

        PauseMenu pause_menu(cfg, core, states, ui_renderer, fonts);
        VolumeOsd volume_osd;
        const Scheme& active_scheme = all_schemes()[static_cast<size_t>(find_scheme_index(cfg.scheme_id))];

        // Display & pacing setup
        double display_hz = detect_display_hz(window);
        double core_fps = core.av_info().timing.fps;
        auto vsync_fits = [&]() {
            return cfg.vsync && !skip_audio && (std::abs(display_hz - core_fps) <= core_fps * 0.06);
        };
        bool use_vsync = vsync_fits();
        // Many Dreamcast games draw 30 pictures per second. A swap without a new picture waits for the display
        // and takes the time that the next picture needs. Without that swap, the clock sets the pace.
        const bool skip_repeats = hw && cfg.system_id == "dreamcast" && !skip_audio;
        int clock_frames = 0; // frames left with the clock
        int repeats = 0;      // pictures in a row that are not new
        SDL_GL_SetSwapInterval(use_vsync ? 1 : 0);

        int active_slot = 0;
        bool paused = false;
        bool fast_forward = false;
        bool fast = false; // The player or the core asks for full speed.
        bool running = true;

        int64_t t_start_ns = monotonic_ns();
        int64_t prev_tick_ns = t_start_ns;
        int64_t next_frame_ns = t_start_ns;
        uint64_t frame_count = 0;
        double fps_smooth = core_fps;
        int64_t fps_window_start = t_start_ns;
        uint64_t fps_window_frames = 0;

        HotkeyState hk{};
        std::vector<Action> menu_actions;
        menu_actions.reserve(16);

        auto render_clean_frame_for_capture = [&](int dw, int dh) {
            video.present(dw, dh, frame_count);
        };

        // The Game Menu moves the picture of the game to its place beside the rows.
        auto present_game = [&](int dw, int dh) {
            const ViewportRect area = pause_menu.picture_area(dw, dh);
            video.present(dw, dh, frame_count, pause_menu.anim() > 0.005f ? &area : nullptr, pause_menu.picture_cover());
        };

        bool hud_shown = false; // The last swap showed something on top of the game.
        auto render_hud = [&](int dw, int dh, bool rewinding) {
            hud_shown = false;
            const bool need_menu = pause_menu.anim() > 0.005f;
            const bool need_toast = (!toast_text.empty() && now_sec < toast_until);
            const bool need_badge = (paused && !pause_menu.is_open()) || fast_forward || rewinding;
            const bool need_volume = volume_osd.visible(now_sec);
            char time_left[8];
            const bool need_time = play_time_notice(time_left);
            if (!need_menu && !need_toast && !need_badge && !need_volume && !need_time && !cfg.show_fps) return;
            hud_shown = true;
            if (!ensure_ui()) return;

            ui_renderer.begin_overlay(dw, dh);
            fonts.set_dpi_scale(ui_renderer.dpi_scale());

            if (cfg.show_fps && !pause_menu.is_open()) {
                char fbuf[32];
                std::snprintf(fbuf, sizeof(fbuf), "%.1f FPS", fps_smooth);
                float tw = fonts.measure_width(FontWeight::Bold, 22.0f, fbuf) + 24.0f;
                float bx = ui_renderer.vw() - tw - 24.0f;
                float by = 24.0f;
                ui_renderer.draw_rect(bx, by, tw, 40.0f, active_scheme.bg.with_alpha(0.82f));
                ui_renderer.draw_rect_outline(bx, by, tw, 40.0f, 1.0f, active_scheme.muted);
                fonts.draw_text(ui_renderer, FontWeight::Bold, 22.0f, fbuf,
                                bx + tw * 0.5f, by + 20.0f, active_scheme.bright_fg, TextAlign::Center);
            }

            if (need_badge) {
                const char* badge = rewinding ? "<< REWIND" : (fast_forward ? ">> FAST FORWARD" : "PAUSED");
                float tw = fonts.measure_width(FontWeight::Bold, 22.0f, badge) + 28.0f;
                float bx = 24.0f;
                float by = 24.0f;
                ui_renderer.draw_rect(bx, by, tw, 42.0f, active_scheme.bg.with_alpha(0.86f));
                ui_renderer.draw_rect_outline(bx, by, tw, 42.0f, 2.0f, active_scheme.accent);
                fonts.draw_text(ui_renderer, FontWeight::Bold, 22.0f, badge,
                                bx + tw * 0.5f, by + 21.0f, active_scheme.bright_fg, TextAlign::Center);
            }

            if (need_menu) {
                pause_menu.render(now_sec);
            }

            if (need_time) {
                const float tw = fonts.measure_width(FontWeight::Bold, 30.0f, time_left) + 32.0f;
                const float bx = ui_renderer.vw() - tw - 24.0f;
                const float by = cfg.show_fps && !pause_menu.is_open() ? 74.0f : 24.0f;
                ui_renderer.draw_rect(bx, by, tw, 52.0f, active_scheme.bg.with_alpha(0.9f));
                ui_renderer.draw_rect_outline(bx, by, tw, 52.0f, 2.0f, active_scheme.accent);
                fonts.draw_text(ui_renderer, FontWeight::Bold, 30.0f, time_left,
                                bx + tw * 0.5f, by + 26.0f, active_scheme.bright_fg, TextAlign::Center);
            }

            if (need_toast) {
                float alpha = static_cast<float>(std::min(1.0, (toast_until - now_sec) * 2.5));
                const float vw = ui_renderer.vw();
                std::string msg = fonts.ellipsize(FontWeight::Medium, 24.0f, toast_text, vw - 120.0f);
                float tw = fonts.measure_width(FontWeight::Medium, 24.0f, msg);
                float box_w = tw + 44.0f;
                float box_h = 54.0f;
                float bx = vw * 0.5f - box_w * 0.5f;
                float by = 92.0f;
                ui_renderer.draw_rect(bx, by, box_w, box_h, active_scheme.selection.with_alpha(0.95f * alpha));
                ui_renderer.draw_rect_outline(bx, by, box_w, box_h, 2.0f, active_scheme.accent.with_alpha(alpha));
                fonts.draw_text(ui_renderer, FontWeight::Medium, 24.0f, msg,
                                vw * 0.5f, by + box_h * 0.5f, active_scheme.bright_fg.with_alpha(alpha),
                                TextAlign::Center);
            }

            volume_osd.render(ui_renderer, fonts, active_scheme, now_sec);

            ui_renderer.end_frame();
            video.invalidate_gl_state();
        };

        auto do_save_state = [&](int dw, int dh) {
            std::string serr;
            if (hw) video.begin_hw_core_frame();
            bool saved = states.save_slot(active_slot, serr);
            if (hw) video.end_hw_core_frame();
            if (saved) {
                render_clean_frame_for_capture(dw, dh);
                video.save_thumbnail(states.slot_thumb_path(active_slot), dw, dh, 320);
                pause_menu.refresh_slot_preview();
                show_toast("Saved state (slot " + std::to_string(active_slot) + ")");
            } else {
                show_toast(serr);
            }
        };

        auto do_load_state = [&]() {
            std::string lerr;
            if (hw) video.begin_hw_core_frame();
            bool loaded = states.load_slot(active_slot, lerr);
            if (hw) video.end_hw_core_frame();
            if (loaded) {
                audio.flush();
                show_toast("Loaded state (slot " + std::to_string(active_slot) + ")");
            } else {
                show_toast(lerr);
            }
        };

        auto do_screenshot = [&](int dw, int dh) {
            render_clean_frame_for_capture(dw, dh);
            std::string spath = (fs::path(cfg.screenshots_dir) /
                                 (cfg.rom_stem + "-" + timestamp_str() + ".png")).string();
            if (video.save_screenshot(spath, dw, dh)) {
                show_toast("Screenshot saved");
            } else {
                show_toast("Screenshot failed");
            }
        };

        int dw = 0, dh = 0;
        SDL_GL_GetDrawableSize(window, &dw, &dh);
        if (dw <= 0 || dh <= 0) { dw = 1280; dh = 720; }
        const int64_t spin_ns = cfg.handheld ? 150000LL : 250000LL;
        float opacity = 1.0f;
        SDL_GetWindowOpacity(window, &opacity);
        auto swap = [&]() {
            SDL_GL_SwapWindow(window);
            if (opacity < 1.0f) SDL_SetWindowOpacity(window, opacity = 1.0f); // now it has a picture
        };

        while (running && !core.shutdown_requested()) {
            int64_t now_ns = monotonic_ns();
            now_sec = static_cast<double>(now_ns - t_start_ns) / 1e9;
            double dt_sec = std::min(0.05, static_cast<double>(now_ns - prev_tick_ns) / 1e9);
            prev_tick_ns = now_ns;

            input.poll(now_sec, hk, menu_actions);
            if (volume_osd.poll(now_sec)) pause_menu.set_volume(volume_osd.percent());

            if (hk.quit) {
                running = false;
                break;
            }

            if (hk.window_resized) {
                SDL_GL_GetDrawableSize(window, &dw, &dh);
                if (dw <= 0 || dh <= 0) { dw = 1280; dh = 720; }
            }

            if (hk.menu_toggle && ensure_ui()) {
                if (pause_menu.is_open()) {
                    pause_menu.close();
                    input.set_menu_open(false);
                    audio.play_ui_sfx(SfxKind::Back);
                    audio.set_muted(paused);
                    next_frame_ns = monotonic_ns();
                } else {
                    pause_menu.set_nintendo_labels(input.p1_nintendo_layout());
                    pause_menu.open(active_slot);
                    input.set_menu_open(true);
                    audio.set_muted(true);
                    audio.play_ui_sfx(SfxKind::Accept);
                }
            }

            if (pause_menu.is_open()) {
                PauseMenuResult res{};
                pause_menu.update(dt_sec, menu_actions, res);
                active_slot = pause_menu.active_slot();

                if (res.sfx >= 0) audio.play_ui_sfx(static_cast<SfxKind>(res.sfx));
                if (!res.toast.empty()) show_toast(res.toast);
                if (res.video_changed) {
                    video.set_shader(shader_source(cfg.shaders_dir, cfg.shader));
                    video.set_scaling(cfg.scaling);
                    video.set_aspect(cfg.aspect);
                    video.set_smooth(cfg.smooth);
                }
                if (res.rewind_changed) {
                    if (cfg.rewind) states.rewind_init(static_cast<size_t>(cfg.rewind_buffer_mb));
                    else states.rewind_clear();
                }
                if (res.controller_changed) {
                    core.set_controller_device(0, res.new_controller_device);
                    const bool is_analog_dev = ((res.new_controller_device & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG);
                    input.set_analog_to_dpad(analog_dpad && !is_analog_dev);
                }
                if (res.show_keyboard) {
                    // The button that shows the keyboard of the core: L3 in DOSBox Pure, SELECT in VICE and PUAE.
                    const bool dos = !core.get_option_value("dosbox_pure_on_screen_keyboard").empty();
                    input.tap_button(dos ? RETRO_DEVICE_ID_JOYPAD_L3 : RETRO_DEVICE_ID_JOYPAD_SELECT);
                }
                if (res.save_state) do_save_state(dw, dh);
                if (res.load_state) do_load_state();
                if (res.screenshot) do_screenshot(dw, dh);
                if (res.restart_game) {
                    core.reset();
                    audio.flush();
                    auto_pending = false;
                    show_toast("Game restarted");
                }
                if (res.switch_disc >= 0) {
                    if (core.switch_disc(static_cast<unsigned>(res.switch_disc))) {
                        show_toast("Switched to " + core.disc_label(static_cast<unsigned>(res.switch_disc)));
                    } else {
                        show_toast("Disc switch failed");
                    }
                }
                if (res.quit_game) {
                    running = false;
                    break;
                }
                if (res.resume) {
                    pause_menu.close();
                    input.set_menu_open(false);
                    audio.set_muted(paused);
                    next_frame_ns = monotonic_ns();
                }

                present_game(dw, dh);
                render_hud(dw, dh, false);
                swap();
                const bool menu_idle = !pause_menu.moving() &&
                                       (toast_text.empty() || now_sec >= toast_until) &&
                                       !volume_osd.visible(now_sec);
                if (menu_idle) {
                    SDL_WaitEventTimeout(nullptr, 50);
                } else if (!use_vsync) {
                    SDL_Delay(14);
                }
                continue;
            }

            // Still animate menu slide-out smoothly when just closed
            if (pause_menu.anim() > 0.005f) {
                PauseMenuResult dummy{};
                pause_menu.update(dt_sec, {}, dummy);
            }

            // In-game hotkey actions
            if (hk.save_state) do_save_state(dw, dh);
            if (hk.load_state) do_load_state();
            if (hk.slot_up) {
                active_slot = (active_slot + 1) % 10;
                show_toast("State slot " + std::to_string(active_slot), 1.4);
            }
            if (hk.slot_down) {
                active_slot = (active_slot + 9) % 10;
                show_toast("State slot " + std::to_string(active_slot), 1.4);
            }
            if (hk.screenshot) do_screenshot(dw, dh);
            if (hk.pause_toggle) {
                paused = !paused;
                audio.set_muted(paused);
                next_frame_ns = monotonic_ns();
            }
            if (hk.fast_forward_toggle) {
                fast_forward = !fast_forward;
                core.set_fast_forwarding(fast_forward);
            }
            const bool loading = !fast_forward && core.wants_fast_forward();
            if (fast != (fast_forward || loading)) {
                fast = !fast;
                audio.set_fast_forward(fast);
                SDL_GL_SetSwapInterval((!fast && use_vsync) ? 1 : 0);
                next_frame_ns = monotonic_ns();
            }

            bool rewinding = false;
            if (!paused) {
                if (core.av_info().timing.fps != core_fps) {
                    // A DOS game changes the screen mode, for example from 60 to 70 Hz.
                    core_fps = core.av_info().timing.fps;
                    use_vsync = vsync_fits();
                    SDL_GL_SetSwapInterval((!fast && use_vsync) ? 1 : 0);
                    next_frame_ns = monotonic_ns();
                }
                video.set_rotation(core.rotation());
                if (auto_pending && now_sec >= next_auto_try) {
                    next_auto_try = now_sec + 0.5;
                    loading_auto = true;
                    if (hw) video.begin_hw_core_frame();
                    const bool loaded = states.load_auto();
                    if (hw) video.end_hw_core_frame();
                    loading_auto = false;
                    auto_pending = !loaded && now_sec < 120.0;
                    if (loaded) show_toast("Resumed auto-save", 1.8);
                }

                if (hk.rewind_held && states.rewind_enabled()) {
                    rewinding = true;
                    audio.set_muted(true);
                    if (states.rewind_pop()) {
                        if (hw) video.begin_hw_core_frame();
                        core.set_av_enable_mask(1); // video only
                        core.run_frame();
                        core.set_av_enable_mask(1 | 2);
                        if (hw) video.end_hw_core_frame();
                    }
                } else {
                    audio.set_muted(false);
                    // A load runs as fast as the CPU can, with one picture in about 14 ms.
                    const int steps = loading ? 60 : fast ? std::max(2, cfg.fast_forward_rate ? cfg.fast_forward_rate : 6) : 1;
                    const int64_t load_end_ns = monotonic_ns() + 12000000LL;
                    bool last_step = false;
                    for (int s = 0; s < steps && !last_step; ++s) {
                        last_step = (s == steps - 1) ||
                                    (loading && (monotonic_ns() >= load_end_ns || !core.wants_fast_forward()));
                        if (hw) video.begin_hw_core_frame();

                        if (!fast && cfg.runahead > 0 && !hw) {
                            if (states.runahead_begin_frame(cfg.runahead)) {
                                states.runahead_end_frame();
                            } else {
                                core.run_frame();
                            }
                        } else {
                            // Skip video on skipped intermediate fast-forward frames for max speed!
                            core.set_av_enable_mask(last_step ? (1 | 2) : 2);
                            core.run_frame();
                            core.set_av_enable_mask(1 | 2);
                        }

                        if (hw) video.end_hw_core_frame();

                        if (last_step && states.rewind_enabled()) {
                            states.rewind_capture();
                        }
                    }
                }

                states.tick_periodic_save(now_sec);
                ++frame_count;
                ++fps_window_frames;
            }

            // Present game + HUD
            const bool hud_wanted = pause_menu.anim() > 0.005f || (!toast_text.empty() && now_sec < toast_until) ||
                                    fast_forward || volume_osd.visible(now_sec) || cfg.show_fps;
            // A message stays in the last picture. It only needs a swap of its own if the game stops drawing.
            repeats = new_picture ? 0 : repeats + 1;
            const bool repeat = skip_repeats && !new_picture && !paused && pause_menu.anim() <= 0.005f && !fast && !rewinding && !hk.window_resized &&
                                (repeats < 4 || (!hud_shown && !hud_wanted));
            if (repeat) {
                clock_frames = 60;
            } else {
                present_game(dw, dh);
                render_hud(dw, dh, rewinding);
                swap();
                if (clock_frames > 0) --clock_frames;
            }

            // Automated test exit & capture hooks
            if (max_frames > 0 && static_cast<int>(frame_count) >= max_frames) {
                if (!auto_shot.empty()) {
                    render_clean_frame_for_capture(dw, dh);
                    video.save_screenshot(auto_shot, dw, dh);
                }
                if (!auto_menu_shot.empty() && ensure_ui()) {
                    pause_menu.open(active_slot);
                    std::istringstream buttons(auto_menu_press);
                    for (std::string name; std::getline(buttons, name, ',');) {
                        PauseMenuResult r{};
                        pause_menu.update(0.03, {action_named(name)}, r);
                        active_slot = pause_menu.active_slot();
                        if (r.save_state) do_save_state(dw, dh);
                    }
                    for (int i = 0; i < 30; ++i) {
                        PauseMenuResult r{};
                        pause_menu.update(0.03, {}, r);
                    }
                    present_game(dw, dh);
                    ui_renderer.begin_overlay(dw, dh);
                    fonts.set_dpi_scale(ui_renderer.dpi_scale());
                    for (int i = 0; i < 6; ++i) pause_menu.render(now_sec); // each frame loads the picture of one slot
                    ui_renderer.end_frame();
                    video.save_screenshot(auto_menu_shot, dw, dh);
                }
                running = false;
                break;
            }

            // FPS rolling average
            int64_t after_ns = monotonic_ns();
            if (after_ns - fps_window_start >= 500000000LL) {
                double elapsed = static_cast<double>(after_ns - fps_window_start) / 1e9;
                if (elapsed > 0.05) {
                    fps_smooth = static_cast<double>(fps_window_frames) / elapsed;
                }
                fps_window_start = after_ns;
                fps_window_frames = 0;
            }

            // Adaptive frame pacing
            if (paused) {
                const bool pause_idle = (pause_menu.anim() <= 0.005f) &&
                                        (toast_text.empty() || now_sec >= toast_until) &&
                                        !volume_osd.visible(now_sec);
                if (pause_idle) {
                    SDL_WaitEventTimeout(nullptr, 64);
                } else {
                    SDL_Delay(16);
                }
                next_frame_ns = monotonic_ns();
            } else if (!fast && (!use_vsync || clock_frames > 0) && !skip_audio) {
                int64_t frame_ns = static_cast<int64_t>(1e9 / std::max(10.0, use_vsync ? display_hz : core_fps));
                next_frame_ns += frame_ns;
                int64_t cur = monotonic_ns();
                // Resync deadline if we fell more than 3 frames behind (e.g. pause or suspend).
                if (cur > next_frame_ns + frame_ns * 3) {
                    next_frame_ns = cur;
                } else {
                    sleep_until_ns(next_frame_ns, spin_ns);
                }
            }
        }

        // Clean shutdown while GL context is still current!
        states.save_battery_saves(true);
        if (cfg.autosave && max_frames == 0) {
            if (hw) video.begin_hw_core_frame();
            // Without a new state, the old one would bring back a game that the player left.
            if (!states.save_auto() && computer && !auto_pending) states.remove_auto();
            if (hw) video.end_hw_core_frame();
        }

        if (max_frames > 0) {
            double total_sec = std::max(0.001, static_cast<double>(monotonic_ns() - t_start_ns) / 1e9);
            std::printf("romakase-play: ok system=%s core=%s frames=%llu avg_fps=%.1f size=%ux%u hw=%d underruns=%llu\n",
                        cfg.system_id.c_str(), cfg.core_name.c_str(),
                        static_cast<unsigned long long>(frame_count),
                        static_cast<double>(frame_count) / total_sec,
                        video.frame_width(), video.frame_height(),
                        core.hw_render_enabled() ? 1 : 0,
                        static_cast<unsigned long long>(audio.underrun_count()));
        }

        audio.shutdown();
        input.shutdown();
        if (hw) core.hw_context_destroy();
        video.shutdown();
        core.unload();
    }

cleanup_sdl:
    if (gl_ctx) SDL_GL_DeleteContext(gl_ctx);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return exit_code;
}

} // namespace rk
