#include "terminal_pane.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <signal.h>
#include <unistd.h>

namespace phoshterm {

namespace {

constexpr guint32 kPcre2Caseless = 0x00000008u;
constexpr guint32 kPcre2Multiline = 0x00000400u;

GdkRGBA parse_rgba(const std::string& hex, const char* fallback = "#ffffff") {
    GdkRGBA color{};
    if (!gdk_rgba_parse(&color, hex.c_str())) {
        gdk_rgba_parse(&color, fallback);
    }
    return color;
}

std::string resolve_user_shell() {
    const char* env_shell = std::getenv("SHELL");
    if (env_shell && env_shell[0] != '\0' && ::access(env_shell, X_OK) == 0) {
        return env_shell;
    }
    if (::access("/bin/bash", X_OK) == 0) return "/bin/bash";
    return "/bin/sh";
}

std::string resolve_home_dir() {
    const char* home = std::getenv("HOME");
    if (home && home[0] != '\0') return home;
    return "/";
}

std::string read_proc_cwd(pid_t pid) {
    if (pid <= 0) return "";
    std::error_code ec;
    auto link = std::filesystem::read_symlink("/proc/" + std::to_string(pid) + "/cwd", ec);
    if (ec || link.empty()) return "";
    return link.string();
}

} // namespace

TerminalPane::TerminalPane(const AppConfig& config, Callbacks callbacks)
    : callbacks_(std::move(callbacks)) {
    root_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    g_object_ref_sink(root_);
    gtk_widget_add_css_class(root_, "terminal-pane");
    gtk_widget_set_hexpand(root_, TRUE);
    gtk_widget_set_vexpand(root_, TRUE);
    gtk_widget_set_size_request(root_, 64, 48);

    vte_ = VTE_TERMINAL(vte_terminal_new());
    gtk_widget_set_hexpand(GTK_WIDGET(vte_), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(vte_), TRUE);
    gtk_widget_set_focusable(GTK_WIDGET(vte_), TRUE);
    vte_terminal_set_allow_hyperlink(vte_, TRUE);
    vte_terminal_set_scroll_on_output(vte_, FALSE);
    vte_terminal_set_scroll_on_keystroke(vte_, TRUE);
    vte_terminal_set_bold_is_bright(vte_, TRUE);
    vte_terminal_set_mouse_autohide(vte_, TRUE);
    vte_terminal_set_cursor_shape(vte_, VTE_CURSOR_SHAPE_BLOCK);

    scrollbar_ = gtk_scrollbar_new(
        GTK_ORIENTATION_VERTICAL,
        gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(vte_)));
    gtk_widget_add_css_class(scrollbar_, "terminal-scrollbar");

    gtk_box_append(GTK_BOX(root_), GTK_WIDGET(vte_));
    gtk_box_append(GTK_BOX(root_), scrollbar_);

    apply_config(config);
    setup_context_menu();

    // Focus tracking
    GtkEventController* focus_ctrl = gtk_event_controller_focus_new();
    g_signal_connect(
        focus_ctrl, "enter",
        G_CALLBACK(+[](GtkEventControllerFocus*, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            if (self->callbacks_.on_focus) {
                self->callbacks_.on_focus(self);
            }
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(vte_), focus_ctrl);

    // Left click focuses pane; right click opens context menu
    GtkGesture* left_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(left_click), GDK_BUTTON_PRIMARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(left_click), GTK_PHASE_CAPTURE);
    g_signal_connect(
        left_click, "pressed",
        G_CALLBACK(+[](GtkGestureClick*, int, double, double, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            if (!gtk_widget_has_focus(GTK_WIDGET(self->vte_))) {
                self->focus();
            }
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(vte_), GTK_EVENT_CONTROLLER(left_click));

    // Ctrl + Mouse Wheel font zoom
    GtkEventController* scroll_ctrl = gtk_event_controller_scroll_new(
        GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    gtk_event_controller_set_propagation_phase(scroll_ctrl, GTK_PHASE_CAPTURE);
    g_signal_connect(
        scroll_ctrl, "scroll",
        G_CALLBACK(+[](GtkEventControllerScroll* ctrl, double, double dy, gpointer data) -> gboolean {
            GdkModifierType state = gtk_event_controller_get_current_event_state(
                GTK_EVENT_CONTROLLER(ctrl));
            if ((state & GDK_CONTROL_MASK) == 0) {
                return GDK_EVENT_PROPAGATE;
            }
            auto* self = static_cast<TerminalPane*>(data);
            if (self->callbacks_.on_font_size_delta && dy != 0.0) {
                self->callbacks_.on_font_size_delta(dy < 0.0 ? 1 : -1);
                return GDK_EVENT_STOP;
            }
            return GDK_EVENT_PROPAGATE;
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(vte_), scroll_ctrl);

    // Two-finger pinch-to-zoom for Phosh touchscreen
    GtkGesture* zoom_gesture = gtk_gesture_zoom_new();
    g_signal_connect(
        zoom_gesture, "begin",
        G_CALLBACK(+[](GtkGesture*, GdkEventSequence*, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            self->pinch_ref_scale_ = 1.0;
        }),
        this);
    g_signal_connect(
        zoom_gesture, "scale-changed",
        G_CALLBACK(+[](GtkGestureZoom*, double scale, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            if (!self->callbacks_.on_font_size_delta || self->pinch_ref_scale_ <= 0.0) return;
            double ratio = scale / self->pinch_ref_scale_;
            if (ratio >= 1.15) {
                self->callbacks_.on_font_size_delta(1);
                self->pinch_ref_scale_ = scale;
            } else if (ratio <= 0.87) {
                self->callbacks_.on_font_size_delta(-1);
                self->pinch_ref_scale_ = scale;
            }
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(vte_), GTK_EVENT_CONTROLLER(zoom_gesture));

    GtkGesture* right_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right_click), GDK_BUTTON_SECONDARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(right_click), GTK_PHASE_CAPTURE);
    g_signal_connect(
        right_click, "pressed",
        G_CALLBACK(+[](GtkGestureClick* gesture, int, double x, double y, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            self->focus();
            self->popup_context_menu(x, y);
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(vte_), GTK_EVENT_CONTROLLER(right_click));

    // Touch long-press context menu for Phosh touchscreens
    GtkGesture* long_press = gtk_gesture_long_press_new();
    gtk_gesture_single_set_touch_only(GTK_GESTURE_SINGLE(long_press), TRUE);
    g_signal_connect(
        long_press, "pressed",
        G_CALLBACK(+[](GtkGestureLongPress* gesture, double x, double y, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            self->focus();
            self->popup_context_menu(x, y);
            gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(vte_), GTK_EVENT_CONTROLLER(long_press));

    // Terminal signals
    vte_handlers_.push_back(g_signal_connect(
        vte_, "child-exited",
        G_CALLBACK(+[](VteTerminal*, int, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            self->child_exited_ = true;
            self->child_pid_ = -1;
            if (self->callbacks_.on_exited) {
                self->callbacks_.on_exited(self);
            }
        }),
        this));

    vte_handlers_.push_back(g_signal_connect(
        vte_, "window-title-changed",
        G_CALLBACK(+[](VteTerminal*, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            if (self->callbacks_.on_title_changed) {
                self->callbacks_.on_title_changed(self);
            }
        }),
        this));

    vte_handlers_.push_back(g_signal_connect(
        vte_, "termprop-changed::vte.cwd",
        G_CALLBACK(+[](VteTerminal*, const char*, gpointer data) {
            auto* self = static_cast<TerminalPane*>(data);
            if (self->callbacks_.on_title_changed) {
                self->callbacks_.on_title_changed(self);
            }
        }),
        this));
}

TerminalPane::~TerminalPane() {
    *alive_ = false;

    if (spawn_cancellable_) {
        g_cancellable_cancel(spawn_cancellable_);
        g_object_unref(spawn_cancellable_);
        spawn_cancellable_ = nullptr;
    }

    if (vte_) {
        for (gulong id : vte_handlers_) {
            if (g_signal_handler_is_connected(vte_, id)) {
                g_signal_handler_disconnect(vte_, id);
            }
        }
        vte_handlers_.clear();
    }

    if (context_menu_) {
        gtk_widget_unparent(GTK_WIDGET(context_menu_));
        context_menu_ = nullptr;
    }

    if (action_group_) {
        g_object_unref(action_group_);
        action_group_ = nullptr;
    }

    if (root_) {
        g_object_unref(root_);
        root_ = nullptr;
    }
}

void TerminalPane::setup_context_menu() {
    action_group_ = g_simple_action_group_new();

    auto add_action = [this](const char* name, std::function<void()> fn) {
        GSimpleAction* act = g_simple_action_new(name, nullptr);
        auto* heap_fn = new std::function<void()>(std::move(fn));
        g_signal_connect_data(
            act, "activate",
            G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer data) {
                (*static_cast<std::function<void()>*>(data))();
            }),
            heap_fn,
            +[](gpointer data, GClosure*) {
                delete static_cast<std::function<void()>*>(data);
            },
            G_CONNECT_DEFAULT);
        g_action_map_add_action(G_ACTION_MAP(action_group_), G_ACTION(act));
        g_object_unref(act);
    };

    add_action("copy", [this]() { copy_clipboard(); });
    add_action("paste", [this]() { paste_clipboard(); });
    add_action("split-vertical", [this]() {
        if (callbacks_.on_split_requested) {
            callbacks_.on_split_requested(this, GTK_ORIENTATION_VERTICAL);
        }
    });
    add_action("split-horizontal", [this]() {
        if (callbacks_.on_split_requested) {
            callbacks_.on_split_requested(this, GTK_ORIENTATION_HORIZONTAL);
        }
    });
    add_action("zoom", [this]() {
        if (callbacks_.on_zoom_requested) {
            callbacks_.on_zoom_requested(this);
        }
    });
    add_action("clear", [this]() { clear_terminal(); });
    add_action("close", [this]() {
        if (callbacks_.on_close_requested) {
            callbacks_.on_close_requested(this);
        }
    });

    gtk_widget_insert_action_group(root_, "pane", G_ACTION_GROUP(action_group_));

    GMenu* menu = g_menu_new();

    GMenu* clip_sec = g_menu_new();
    g_menu_append(clip_sec, "Copy", "pane.copy");
    g_menu_append(clip_sec, "Paste", "pane.paste");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(clip_sec));

    GMenu* split_sec = g_menu_new();
    g_menu_append(split_sec, "Split Up / Down (上下分屏)", "pane.split-vertical");
    g_menu_append(split_sec, "Split Left / Right (左右分屏)", "pane.split-horizontal");
    g_menu_append(split_sec, "Toggle Zoom Pane", "pane.zoom");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(split_sec));

    GMenu* misc_sec = g_menu_new();
    g_menu_append(misc_sec, "Clear Terminal", "pane.clear");
    g_menu_append(misc_sec, "Close Pane", "pane.close");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(misc_sec));

    context_menu_ = GTK_POPOVER_MENU(gtk_popover_menu_new_from_model(G_MENU_MODEL(menu)));
    gtk_widget_set_parent(GTK_WIDGET(context_menu_), root_);
    gtk_popover_set_has_arrow(GTK_POPOVER(context_menu_), FALSE);
    gtk_widget_set_halign(GTK_WIDGET(context_menu_), GTK_ALIGN_START);

    g_object_unref(clip_sec);
    g_object_unref(split_sec);
    g_object_unref(misc_sec);
    g_object_unref(menu);
}

void TerminalPane::popup_context_menu(double x, double y) {
    if (!context_menu_) return;
    if (GAction* copy_act = g_action_map_lookup_action(G_ACTION_MAP(action_group_), "copy")) {
        g_simple_action_set_enabled(G_SIMPLE_ACTION(copy_act),
                                    vte_terminal_get_has_selection(vte_));
    }
    GdkRectangle rect{static_cast<int>(x), static_cast<int>(y), 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(context_menu_), &rect);
    gtk_popover_popup(GTK_POPOVER(context_menu_));
}

struct SpawnCallbackCtx {
    TerminalPane* pane;
    std::weak_ptr<bool> alive;
};

void TerminalPane::on_spawn_finished(VteTerminal*, GPid pid, GError* error, gpointer user_data) {
    std::unique_ptr<SpawnCallbackCtx> ctx(static_cast<SpawnCallbackCtx*>(user_data));
    auto lock = ctx->alive.lock();
    if (!lock || !(*lock)) {
        return;
    }

    if (error) {
        if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            std::string msg = "\r\n[phosh-terminal] Failed to spawn shell: ";
            msg += error->message;
            msg += "\r\n";
            vte_terminal_feed(ctx->pane->vte_, msg.c_str(), static_cast<gssize>(msg.size()));
        }
        return;
    }

    ctx->pane->child_pid_ = pid;
    if (ctx->pane->callbacks_.on_title_changed) {
        ctx->pane->callbacks_.on_title_changed(ctx->pane);
    }
}

void TerminalPane::spawn_shell(const std::string& working_directory,
                               const std::vector<std::string>& custom_command) {
    std::string cwd = working_directory;
    if (cwd.empty() || !std::filesystem::is_directory(cwd)) {
        cwd = resolve_home_dir();
    }
    initial_working_dir_ = cwd;

    std::vector<std::string> args;
    if (!custom_command.empty()) {
        args = custom_command;
    } else {
        args.push_back(resolve_user_shell());
    }

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& a : args) {
        argv.push_back(const_cast<char*>(a.c_str()));
    }
    argv.push_back(nullptr);

    char** envv = g_get_environ();
    envv = g_environ_setenv(envv, "TERM", "xterm-256color", TRUE);
    envv = g_environ_setenv(envv, "COLORTERM", "truecolor", TRUE);
    envv = g_environ_setenv(envv, "TERM_PROGRAM", "phosh-terminal", TRUE);

    if (spawn_cancellable_) {
        g_cancellable_cancel(spawn_cancellable_);
        g_object_unref(spawn_cancellable_);
    }
    spawn_cancellable_ = g_cancellable_new();

    auto* ctx = new SpawnCallbackCtx{this, alive_};

    vte_terminal_spawn_async(
        vte_,
        VTE_PTY_DEFAULT,
        cwd.c_str(),
        argv.data(),
        envv,
        G_SPAWN_SEARCH_PATH,
        nullptr,
        nullptr,
        nullptr,
        -1,
        spawn_cancellable_,
        &TerminalPane::on_spawn_finished,
        ctx);

    g_strfreev(envv);
}

void TerminalPane::apply_config(const AppConfig& config) {
    apply_theme(find_theme(config.theme_id));
    set_font(config.font_family, config.font_size);
    vte_terminal_set_scrollback_lines(vte_, config.scrollback_lines);
    vte_terminal_set_audible_bell(vte_, config.audible_bell ? TRUE : FALSE);
    vte_terminal_set_cursor_blink_mode(
        vte_,
        config.cursor_blink ? VTE_CURSOR_BLINK_ON : VTE_CURSOR_BLINK_OFF);
}

void TerminalPane::apply_theme(const ColorTheme& theme) {
    GdkRGBA bg = parse_rgba(theme.background, "#1a1b26");
    GdkRGBA fg = parse_rgba(theme.foreground, "#c0caf5");
    GdkRGBA cursor = parse_rgba(theme.cursor, "#c0caf5");

    std::array<GdkRGBA, 16> palette{};
    for (size_t i = 0; i < 16; ++i) {
        palette[i] = parse_rgba(theme.palette[i]);
    }

    vte_terminal_set_colors(vte_, &fg, &bg, palette.data(), palette.size());
    vte_terminal_set_color_cursor(vte_, &cursor);
    vte_terminal_set_color_cursor_foreground(vte_, &bg);
}

void TerminalPane::set_font(const std::string& family, int size) {
    PangoFontDescription* desc = pango_font_description_new();
    pango_font_description_set_family(desc, family.c_str());
    pango_font_description_set_size(desc, std::clamp(size, 6, 36) * PANGO_SCALE);
    vte_terminal_set_font(vte_, desc);
    pango_font_description_free(desc);
}

void TerminalPane::adjust_font_scale(double delta) {
    double scale = vte_terminal_get_font_scale(vte_);
    scale = std::clamp(scale + delta, 0.5, 3.0);
    vte_terminal_set_font_scale(vte_, scale);
}

void TerminalPane::reset_font_scale() {
    vte_terminal_set_font_scale(vte_, 1.0);
}

void TerminalPane::focus() {
    if (vte_) {
        gtk_widget_grab_focus(GTK_WIDGET(vte_));
    }
}

void TerminalPane::set_active_visual(bool active, bool multi_pane) {
    if (!root_) return;
    if (has_visual_state_ && last_active_visual_ == active && last_multi_visual_ == multi_pane) {
        return;
    }
    has_visual_state_ = true;
    last_active_visual_ = active;
    last_multi_visual_ = multi_pane;

    if (multi_pane) {
        gtk_widget_add_css_class(root_, "in-split");
    } else {
        gtk_widget_remove_css_class(root_, "in-split");
    }

    if (active && multi_pane) {
        gtk_widget_add_css_class(root_, "active-pane");
        gtk_widget_remove_css_class(root_, "inactive-pane");
    } else if (multi_pane) {
        gtk_widget_remove_css_class(root_, "active-pane");
        gtk_widget_add_css_class(root_, "inactive-pane");
    } else {
        gtk_widget_remove_css_class(root_, "active-pane");
        gtk_widget_remove_css_class(root_, "inactive-pane");
    }
}

void TerminalPane::copy_clipboard() {
    if (vte_ && vte_terminal_get_has_selection(vte_)) {
        vte_terminal_copy_clipboard_format(vte_, VTE_FORMAT_TEXT);
    }
}

void TerminalPane::paste_clipboard() {
    if (vte_) {
        vte_terminal_paste_clipboard(vte_);
    }
}

void TerminalPane::clear_terminal() {
    if (vte_) {
        vte_terminal_reset(vte_, TRUE, TRUE);
        // Trigger a fresh prompt redraw via Ctrl+L
        const char ctrl_l = 0x0c;
        vte_terminal_feed_child(vte_, &ctrl_l, 1);
    }
}

void TerminalPane::feed_input(const std::string& data) {
    if (vte_ && !data.empty()) {
        vte_terminal_feed_child(vte_, data.data(), static_cast<gssize>(data.size()));
    }
}

void TerminalPane::terminate_child() {
    if (child_pid_ > 0 && !child_exited_) {
        ::kill(child_pid_, SIGHUP);
    }
}

bool TerminalPane::search_set_query(const std::string& query, bool case_sensitive, bool use_regex) {
    if (!vte_) return false;
    if (query.empty()) {
        vte_terminal_search_set_regex(vte_, nullptr, 0);
        return false;
    }

    std::string pattern = query;
    if (!use_regex) {
        char* escaped = g_regex_escape_string(query.c_str(), static_cast<int>(query.size()));
        pattern = escaped ? escaped : query;
        g_free(escaped);
    }

    guint32 flags = VTE_REGEX_FLAGS_DEFAULT | kPcre2Multiline;
    if (!case_sensitive) {
        flags |= kPcre2Caseless;
    }

    GError* err = nullptr;
    VteRegex* regex = vte_regex_new_for_search(
        pattern.c_str(), static_cast<gssize>(pattern.size()), flags, &err);
    if (!regex) {
        if (err) g_error_free(err);
        vte_terminal_search_set_regex(vte_, nullptr, 0);
        return false;
    }

    vte_terminal_search_set_regex(vte_, regex, 0);
    vte_terminal_search_set_wrap_around(vte_, TRUE);
    vte_regex_unref(regex);
    return true;
}

bool TerminalPane::search_next() {
    return vte_ ? (vte_terminal_search_find_next(vte_) == TRUE) : false;
}

bool TerminalPane::search_previous() {
    return vte_ ? (vte_terminal_search_find_previous(vte_) == TRUE) : false;
}

void TerminalPane::search_clear() {
    if (vte_) {
        vte_terminal_search_set_regex(vte_, nullptr, 0);
    }
}

std::string TerminalPane::current_working_directory() const {
    if (vte_) {
        // 1. Try foreground process group CWD via PTY fd
        if (VtePty* pty = vte_terminal_get_pty(vte_)) {
            int fd = vte_pty_get_fd(pty);
            if (fd >= 0) {
                pid_t fg = ::tcgetpgrp(fd);
                std::string fg_cwd = read_proc_cwd(fg);
                if (!fg_cwd.empty()) return fg_cwd;
            }
        }

        // 2. Try shell child PID CWD
        std::string child_cwd = read_proc_cwd(child_pid_);
        if (!child_cwd.empty()) return child_cwd;

        // 3. Fallback to OSC 7 termprop URI
        if (GUri* uri = vte_terminal_ref_termprop_uri(
                vte_, VTE_TERMPROP_CURRENT_DIRECTORY_URI)) {
            const char* path = g_uri_get_path(uri);
            std::string result = (path && path[0] != '\0') ? path : "";
            g_uri_unref(uri);
            if (!result.empty()) return result;
        }
    }

    if (!initial_working_dir_.empty()) return initial_working_dir_;
    return resolve_home_dir();
}

std::string TerminalPane::title() const {
    if (vte_) {
        if (const char* xterm_title = vte_terminal_get_termprop_string(
                vte_, VTE_TERMPROP_XTERM_TITLE, nullptr)) {
            if (xterm_title[0] != '\0') {
                return xterm_title;
            }
        }
    }

    std::string cwd = current_working_directory();
    if (!cwd.empty()) {
        std::string home = resolve_home_dir();
        if (cwd == home) return "~";
        std::filesystem::path p(cwd);
        std::string base = p.filename().string();
        if (!base.empty()) return base;
        return cwd;
    }
    return "Terminal";
}

} // namespace phoshterm
