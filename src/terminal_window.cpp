#include "terminal_window.hpp"

#include "themes.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace phoshterm {

namespace {

// Draws a crisp HiDPI symbolic icon representing a vertical (top/bottom)
// or horizontal (left/right) split pane using the widget's foreground color.
GtkWidget* make_split_icon(GtkOrientation orientation) {
    GtkWidget* area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), 16);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), 16);
    gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(area, GTK_ALIGN_CENTER);

    auto draw_fn = +[](GtkDrawingArea* da, cairo_t* cr, int w, int h, gpointer user_data) {
        auto orient = static_cast<GtkOrientation>(GPOINTER_TO_INT(user_data));
        GdkRGBA fg{};
        gtk_widget_get_color(GTK_WIDGET(da), &fg);
        gdk_cairo_set_source_rgba(cr, &fg);

        double pad = 1.5;
        double rw = w - 2.0 * pad;
        double rh = h - 2.0 * pad;
        double r = 2.0;

        // Outer rounded rectangle
        cairo_new_sub_path(cr);
        cairo_arc(cr, pad + rw - r, pad + r, r, -M_PI / 2.0, 0.0);
        cairo_arc(cr, pad + rw - r, pad + rh - r, r, 0.0, M_PI / 2.0);
        cairo_arc(cr, pad + r, pad + rh - r, r, M_PI / 2.0, M_PI);
        cairo_arc(cr, pad + r, pad + r, r, M_PI, 3.0 * M_PI / 2.0);
        cairo_close_path(cr);
        cairo_set_line_width(cr, 1.5);
        cairo_stroke(cr);

        // Divider line
        cairo_set_line_width(cr, 1.5);
        if (orient == GTK_ORIENTATION_VERTICAL) {
            // Top / Bottom split (horizontal divider)
            double mid_y = std::floor(h / 2.0) + 0.5;
            cairo_move_to(cr, pad, mid_y);
            cairo_line_to(cr, w - pad, mid_y);
            cairo_stroke(cr);
        } else {
            // Left / Right split (vertical divider)
            double mid_x = std::floor(w / 2.0) + 0.5;
            cairo_move_to(cr, mid_x, pad);
            cairo_line_to(cr, mid_x, h - pad);
            cairo_stroke(cr);
        }
    };

    gtk_drawing_area_set_draw_func(
        GTK_DRAWING_AREA(area), draw_fn, GINT_TO_POINTER(orientation), nullptr);
    return area;
}

bool widget_is_descendant_of(GtkWidget* widget, GtkWidget* ancestor) {
    while (widget) {
        if (widget == ancestor) return true;
        widget = gtk_widget_get_parent(widget);
    }
    return false;
}

} // namespace

TerminalWindow::TerminalWindow(AdwApplication* app,
                               AppConfig config,
                               std::function<void(const std::string&)> on_new_window,
                               const std::string& working_directory,
                               const std::vector<std::string>& custom_command)
    : app_(app),
      config_(std::move(config)),
      on_new_window_(std::move(on_new_window)) {
    build_ui();
    setup_actions();
    setup_key_controller();

    add_tab(working_directory, custom_command);
    apply_theme_chrome();
    set_extra_keys_visible(config_.show_extra_keys);
}

TerminalWindow::~TerminalWindow() {
    closing_window_ = true;
    tabs_.clear();
}

void TerminalWindow::present() {
    gtk_window_present(GTK_WINDOW(window_));
    if (auto* split = current_split()) {
        split->focus_active();
    }
}

void TerminalWindow::build_ui() {
    window_ = ADW_APPLICATION_WINDOW(adw_application_window_new(GTK_APPLICATION(app_)));
    gtk_window_set_title(GTK_WINDOW(window_), "Phosh Terminal");
    gtk_window_set_default_size(GTK_WINDOW(window_), 820, 560);
    gtk_widget_set_size_request(GTK_WIDGET(window_), 320, 280);
    gtk_widget_add_css_class(GTK_WIDGET(window_), "phosh-terminal-window");

    // Self-delete when GTK destroys the window
    g_signal_connect(
        window_, "destroy",
        G_CALLBACK(+[](GtkWidget*, gpointer data) {
            delete static_cast<TerminalWindow*>(data);
        }),
        this);

    tab_view_ = adw_tab_view_new();
    gtk_widget_set_hexpand(GTK_WIDGET(tab_view_), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(tab_view_), TRUE);

    g_signal_connect(
        tab_view_, "close-page",
        G_CALLBACK(+[](AdwTabView*, AdwTabPage* page, gpointer data) -> gboolean {
            auto* self = static_cast<TerminalWindow*>(data);
            self->close_page(page);
            return GDK_EVENT_STOP;
        }),
        this);

    g_signal_connect(
        tab_view_, "notify::selected-page",
        G_CALLBACK(+[](GObject*, GParamSpec*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->update_window_title();
            if (auto* split = self->current_split()) {
                split->focus_active();
            }
        }),
        this);

    toolbar_view_ = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    adw_toolbar_view_set_content(toolbar_view_, GTK_WIDGET(tab_view_));

    build_header_bar();

    tab_bar_ = adw_tab_bar_new();
    adw_tab_bar_set_view(tab_bar_, tab_view_);
    adw_tab_bar_set_autohide(tab_bar_, FALSE);
    adw_tab_bar_set_expand_tabs(tab_bar_, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(tab_bar_), "inline");
    adw_toolbar_view_add_top_bar(toolbar_view_, GTK_WIDGET(tab_bar_));

    build_search_bar();
    build_extra_keys_bar();

    tab_overview_ = ADW_TAB_OVERVIEW(adw_tab_overview_new());
    adw_tab_overview_set_view(tab_overview_, tab_view_);
    adw_tab_overview_set_enable_new_tab(tab_overview_, TRUE);
    adw_tab_overview_set_child(tab_overview_, GTK_WIDGET(toolbar_view_));

    g_signal_connect(
        tab_overview_, "create-tab",
        G_CALLBACK(+[](AdwTabOverview*, gpointer data) -> AdwTabPage* {
            auto* self = static_cast<TerminalWindow*>(data);
            std::string cwd;
            if (auto* split = self->current_split()) {
                cwd = split->active_working_directory();
            }
            return self->add_tab(cwd);
        }),
        this);

    adw_application_window_set_content(window_, GTK_WIDGET(tab_overview_));
}

void TerminalWindow::build_header_bar() {
    header_bar_ = ADW_HEADER_BAR(adw_header_bar_new());
    gtk_widget_add_css_class(GTK_WIDGET(header_bar_), "flat");

    window_title_ = ADW_WINDOW_TITLE(adw_window_title_new("Terminal", ""));
    adw_header_bar_set_title_widget(header_bar_, GTK_WIDGET(window_title_));

    // New Tab button
    GtkWidget* new_tab_btn = gtk_button_new_from_icon_name("tab-new-symbolic");
    gtk_widget_set_tooltip_text(new_tab_btn, "New Tab (Ctrl+Shift+T)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(new_tab_btn), "win.new-tab");
    gtk_widget_set_focusable(new_tab_btn, FALSE);
    adw_header_bar_pack_start(header_bar_, new_tab_btn);

    // Split Up/Down (上下分屏) button
    GtkWidget* split_v_btn = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(split_v_btn), make_split_icon(GTK_ORIENTATION_VERTICAL));
    gtk_widget_set_tooltip_text(split_v_btn, "Split Up / Down 上下分屏 (Ctrl+Shift+D)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(split_v_btn), "win.split-vertical");
    gtk_widget_set_focusable(split_v_btn, FALSE);
    adw_header_bar_pack_start(header_bar_, split_v_btn);

    // Split Left/Right (左右分屏) button
    GtkWidget* split_h_btn = gtk_button_new();
    gtk_button_set_child(GTK_BUTTON(split_h_btn), make_split_icon(GTK_ORIENTATION_HORIZONTAL));
    gtk_widget_set_tooltip_text(split_h_btn, "Split Left / Right 左右分屏 (Ctrl+Shift+E)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(split_h_btn), "win.split-horizontal");
    gtk_widget_set_focusable(split_h_btn, FALSE);
    adw_header_bar_pack_start(header_bar_, split_h_btn);

    // Primary Menu button
    GMenu* menu = g_menu_new();

    // Inline font size stepper right at the top of the menu
    GMenu* sec_zoom = g_menu_new();
    GMenuItem* zoom_item = g_menu_item_new(nullptr, nullptr);
    g_menu_item_set_attribute(zoom_item, "custom", "s", "font-zoom");
    g_menu_append_item(sec_zoom, zoom_item);
    g_object_unref(zoom_item);
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(sec_zoom));

    GMenu* sec_win = g_menu_new();
    g_menu_append(sec_win, "New Tab", "win.new-tab");
    g_menu_append(sec_win, "New Window", "win.new-window");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(sec_win));

    GMenu* sec_split = g_menu_new();
    g_menu_append(sec_split, "Split Up / Down (上下分屏)", "win.split-vertical");
    g_menu_append(sec_split, "Split Left / Right (左右分屏)", "win.split-horizontal");
    g_menu_append(sec_split, "Zoom / Unzoom Pane", "win.toggle-zoom");
    g_menu_append(sec_split, "Equalize Split Sizes", "win.equalize-splits");
    g_menu_append(sec_split, "Close Active Pane", "win.close-pane");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(sec_split));

    GMenu* sec_tools = g_menu_new();
    g_menu_append(sec_tools, "Find in Terminal", "win.find");
    g_menu_append(sec_tools, "Touch Extra Keys Bar", "win.toggle-extra-keys");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(sec_tools));

    GMenu* theme_sub = g_menu_new();
    for (const auto& t : get_builtin_themes()) {
        std::string target = "win.theme::" + t.id;
        g_menu_append(theme_sub, t.name.c_str(), target.c_str());
    }
    GMenu* sec_prefs = g_menu_new();
    g_menu_append_submenu(sec_prefs, "Color Scheme", G_MENU_MODEL(theme_sub));
    g_menu_append(sec_prefs, "Keyboard Shortcuts", "win.shortcuts");
    g_menu_append_section(menu, nullptr, G_MENU_MODEL(sec_prefs));

    GtkWidget* menu_btn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_btn), "open-menu-symbolic");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_btn), G_MENU_MODEL(menu));
    gtk_widget_set_tooltip_text(menu_btn, "Main Menu");
    gtk_widget_set_focusable(menu_btn, FALSE);

    // Build the inline [ - ]  11 pt  [ + ] font stepper widget inside the popover
    GtkWidget* zoom_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(zoom_box, "font-zoom-box");
    gtk_widget_set_halign(zoom_box, GTK_ALIGN_CENTER);

    GtkWidget* zoom_out_btn = gtk_button_new_from_icon_name("zoom-out-symbolic");
    gtk_widget_add_css_class(zoom_out_btn, "circular");
    gtk_widget_set_tooltip_text(zoom_out_btn, "Decrease Font Size (Ctrl+-)");
    g_signal_connect(
        zoom_out_btn, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            static_cast<TerminalWindow*>(data)->change_font_size(-1);
        }),
        this);

    font_size_reset_btn_ = GTK_BUTTON(gtk_button_new_with_label("11 pt"));
    gtk_widget_add_css_class(GTK_WIDGET(font_size_reset_btn_), "flat");
    gtk_widget_add_css_class(GTK_WIDGET(font_size_reset_btn_), "font-zoom-value");
    gtk_widget_set_tooltip_text(GTK_WIDGET(font_size_reset_btn_), "Reset Font Size (Ctrl+0)");
    g_signal_connect(
        font_size_reset_btn_, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            static_cast<TerminalWindow*>(data)->reset_font_size();
        }),
        this);

    GtkWidget* zoom_in_btn = gtk_button_new_from_icon_name("zoom-in-symbolic");
    gtk_widget_add_css_class(zoom_in_btn, "circular");
    gtk_widget_set_tooltip_text(zoom_in_btn, "Increase Font Size (Ctrl++)");
    g_signal_connect(
        zoom_in_btn, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            static_cast<TerminalWindow*>(data)->change_font_size(1);
        }),
        this);

    gtk_box_append(GTK_BOX(zoom_box), zoom_out_btn);
    gtk_box_append(GTK_BOX(zoom_box), GTK_WIDGET(font_size_reset_btn_));
    gtk_box_append(GTK_BOX(zoom_box), zoom_in_btn);
    update_font_size_label();

    if (GtkPopover* popover = gtk_menu_button_get_popover(GTK_MENU_BUTTON(menu_btn))) {
        gtk_popover_menu_add_child(GTK_POPOVER_MENU(popover), zoom_box, "font-zoom");
    }

    adw_header_bar_pack_end(header_bar_, menu_btn);

    g_object_unref(sec_zoom);
    g_object_unref(sec_win);
    g_object_unref(sec_split);
    g_object_unref(sec_tools);
    g_object_unref(theme_sub);
    g_object_unref(sec_prefs);
    g_object_unref(menu);

    // Tab Overview button (great for Phosh mobile/tablet)
    tab_button_ = ADW_TAB_BUTTON(adw_tab_button_new());
    adw_tab_button_set_view(tab_button_, tab_view_);
    gtk_widget_set_tooltip_text(GTK_WIDGET(tab_button_), "View Open Tabs");
    gtk_widget_set_focusable(GTK_WIDGET(tab_button_), FALSE);
    g_signal_connect(
        tab_button_, "clicked",
        G_CALLBACK(+[](AdwTabButton*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            adw_tab_overview_set_open(self->tab_overview_, TRUE);
        }),
        this);
    adw_header_bar_pack_end(header_bar_, GTK_WIDGET(tab_button_));

    // Quick Extra-Keys toggle icon in headerbar for one-tap Phosh touch convenience
    GtkWidget* keys_btn = gtk_button_new_from_icon_name("input-keyboard-symbolic");
    gtk_widget_set_tooltip_text(keys_btn, "Toggle Touch Extra Keys Bar (Ctrl+Shift+K)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(keys_btn), "win.toggle-extra-keys");
    gtk_widget_set_focusable(keys_btn, FALSE);
    adw_header_bar_pack_end(header_bar_, keys_btn);

    adw_toolbar_view_add_top_bar(toolbar_view_, GTK_WIDGET(header_bar_));
}

void TerminalWindow::build_search_bar() {
    search_revealer_ = GTK_REVEALER(gtk_revealer_new());
    gtk_revealer_set_transition_type(search_revealer_, GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_reveal_child(search_revealer_, FALSE);

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(box, "search-bar-box");
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 4);
    gtk_widget_set_margin_bottom(box, 4);

    search_entry_ = GTK_SEARCH_ENTRY(gtk_search_entry_new());
    gtk_widget_set_hexpand(GTK_WIDGET(search_entry_), TRUE);
    gtk_search_entry_set_placeholder_text(search_entry_, "Find in terminal...");

    g_signal_connect(
        search_entry_, "search-changed",
        G_CALLBACK(+[](GtkSearchEntry*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->apply_search_query(true);
        }),
        this);

    g_signal_connect(
        search_entry_, "activate",
        G_CALLBACK(+[](GtkSearchEntry*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            if (auto* pane = self->current_pane()) {
                pane->search_next();
            }
        }),
        this);

    g_signal_connect(
        search_entry_, "stop-search",
        G_CALLBACK(+[](GtkSearchEntry*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->hide_search_bar();
        }),
        this);

    GtkWidget* prev_btn = gtk_button_new_from_icon_name("go-up-symbolic");
    gtk_widget_set_tooltip_text(prev_btn, "Previous Match");
    g_signal_connect(
        prev_btn, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            if (auto* pane = self->current_pane()) {
                pane->search_previous();
            }
        }),
        this);

    GtkWidget* next_btn = gtk_button_new_from_icon_name("go-down-symbolic");
    gtk_widget_set_tooltip_text(next_btn, "Next Match");
    g_signal_connect(
        next_btn, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            if (auto* pane = self->current_pane()) {
                pane->search_next();
            }
        }),
        this);

    search_case_btn_ = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("Aa"));
    gtk_widget_set_tooltip_text(GTK_WIDGET(search_case_btn_), "Match Case");
    g_signal_connect(
        search_case_btn_, "toggled",
        G_CALLBACK(+[](GtkToggleButton*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->apply_search_query(true);
        }),
        this);

    GtkWidget* close_btn = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_set_tooltip_text(close_btn, "Close Search");
    g_signal_connect(
        close_btn, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->hide_search_bar();
        }),
        this);

    gtk_box_append(GTK_BOX(box), GTK_WIDGET(search_entry_));
    gtk_box_append(GTK_BOX(box), prev_btn);
    gtk_box_append(GTK_BOX(box), next_btn);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(search_case_btn_));
    gtk_box_append(GTK_BOX(box), close_btn);

    gtk_revealer_set_child(search_revealer_, box);
    adw_toolbar_view_add_top_bar(toolbar_view_, GTK_WIDGET(search_revealer_));
}

void TerminalWindow::build_extra_keys_bar() {
    extra_keys_revealer_ = GTK_REVEALER(gtk_revealer_new());
    gtk_revealer_set_transition_type(extra_keys_revealer_, GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);

    GtkWidget* scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_NEVER);
    gtk_widget_add_css_class(scroller, "extra-keys-bar");

    GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_margin_start(row, 6);
    gtk_widget_set_margin_end(row, 6);
    gtk_widget_set_margin_top(row, 4);
    gtk_widget_set_margin_bottom(row, 4);

    auto add_seq_key = [this, row](const char* label, const char* seq) {
        GtkWidget* btn = gtk_button_new_with_label(label);
        gtk_widget_add_css_class(btn, "extra-key-btn");
        gtk_widget_set_focusable(btn, FALSE);
        struct KeyData {
            TerminalWindow* win;
            std::string seq;
        };
        auto* kd = new KeyData{this, seq};
        g_signal_connect_data(
            btn, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer data) {
                auto* k = static_cast<KeyData*>(data);
                if (auto* pane = k->win->current_pane()) {
                    std::string out = k->seq;
                    if (k->win->sticky_ctrl_ && out.size() == 1) {
                        unsigned char ch = static_cast<unsigned char>(std::toupper(out[0]));
                        if (ch >= '@' && ch <= '_') {
                            out = std::string(1, static_cast<char>(ch - '@'));
                        }
                    } else if (k->win->sticky_alt_) {
                        out = "\x1b" + out;
                    }
                    pane->feed_input(out);
                    k->win->clear_sticky_modifiers();
                }
            }),
            kd,
            +[](gpointer data, GClosure*) { delete static_cast<KeyData*>(data); },
            G_CONNECT_DEFAULT);
        gtk_box_append(GTK_BOX(row), btn);
    };

    add_seq_key("Esc", "\x1b");
    add_seq_key("Tab", "\t");

    // Sticky Ctrl toggle
    sticky_ctrl_btn_ = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("Ctrl"));
    gtk_widget_add_css_class(GTK_WIDGET(sticky_ctrl_btn_), "extra-key-btn");
    gtk_widget_set_focusable(GTK_WIDGET(sticky_ctrl_btn_), FALSE);
    g_signal_connect(
        sticky_ctrl_btn_, "toggled",
        G_CALLBACK(+[](GtkToggleButton* btn, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->sticky_ctrl_ = (gtk_toggle_button_get_active(btn) == TRUE);
        }),
        this);
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(sticky_ctrl_btn_));

    // Sticky Alt toggle
    sticky_alt_btn_ = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("Alt"));
    gtk_widget_add_css_class(GTK_WIDGET(sticky_alt_btn_), "extra-key-btn");
    gtk_widget_set_focusable(GTK_WIDGET(sticky_alt_btn_), FALSE);
    g_signal_connect(
        sticky_alt_btn_, "toggled",
        G_CALLBACK(+[](GtkToggleButton* btn, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            self->sticky_alt_ = (gtk_toggle_button_get_active(btn) == TRUE);
        }),
        this);
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(sticky_alt_btn_));

    add_seq_key("↑", "\x1b[A");
    add_seq_key("↓", "\x1b[B");
    add_seq_key("←", "\x1b[D");
    add_seq_key("→", "\x1b[C");
    add_seq_key("Home", "\x1b[H");
    add_seq_key("End", "\x1b[F");
    add_seq_key("PgUp", "\x1b[5~");
    add_seq_key("PgDn", "\x1b[6~");
    add_seq_key("Ctrl+C", "\x03");
    add_seq_key("Ctrl+D", "\x04");
    add_seq_key("|", "|");
    add_seq_key("/", "/");
    add_seq_key("~", "~");
    add_seq_key("-", "-");

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), row);
    gtk_revealer_set_child(extra_keys_revealer_, scroller);
    adw_toolbar_view_add_bottom_bar(toolbar_view_, GTK_WIDGET(extra_keys_revealer_));
}

void TerminalWindow::setup_actions() {
    auto add_simple = [this](const char* name, std::function<void()> fn) {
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
        g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(act));
        g_object_unref(act);
    };

    add_simple("new-tab", [this]() {
        std::string cwd;
        if (auto* split = current_split()) {
            cwd = split->active_working_directory();
        }
        add_tab(cwd);
    });

    add_simple("new-window", [this]() {
        if (on_new_window_) {
            std::string cwd;
            if (auto* split = current_split()) {
                cwd = split->active_working_directory();
            }
            on_new_window_(cwd);
        }
    });

    add_simple("split-vertical", [this]() {
        split_current(GTK_ORIENTATION_VERTICAL);
    });

    add_simple("split-horizontal", [this]() {
        split_current(GTK_ORIENTATION_HORIZONTAL);
    });

    add_simple("toggle-zoom", [this]() {
        if (auto* split = current_split()) {
            split->toggle_zoom();
        }
    });

    add_simple("equalize-splits", [this]() {
        if (auto* split = current_split()) {
            split->equalize_splits();
        }
    });

    add_simple("close-pane", [this]() {
        close_current_pane();
    });

    add_simple("find", [this]() {
        toggle_search_bar();
    });

    add_simple("font-increase", [this]() {
        change_font_size(1);
    });

    add_simple("font-decrease", [this]() {
        change_font_size(-1);
    });

    add_simple("font-reset", [this]() {
        reset_font_size();
    });

    add_simple("shortcuts", [this]() {
        show_shortcuts_dialog();
    });

    // Stateful toggle action for touch extra-keys bar
    extra_keys_action_ = g_simple_action_new_stateful(
        "toggle-extra-keys", nullptr, g_variant_new_boolean(config_.show_extra_keys));
    g_signal_connect(
        extra_keys_action_, "activate",
        G_CALLBACK(+[](GSimpleAction* act, GVariant*, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            GVariant* st = g_action_get_state(G_ACTION(act));
            bool next = !g_variant_get_boolean(st);
            g_variant_unref(st);
            self->set_extra_keys_visible(next);
        }),
        this);
    g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(extra_keys_action_));
    g_object_unref(extra_keys_action_);

    // Stateful radio action for color themes
    theme_action_ = g_simple_action_new_stateful(
        "theme", G_VARIANT_TYPE_STRING, g_variant_new_string(config_.theme_id.c_str()));
    g_signal_connect(
        theme_action_, "activate",
        G_CALLBACK(+[](GSimpleAction*, GVariant* param, gpointer data) {
            auto* self = static_cast<TerminalWindow*>(data);
            const char* id = g_variant_get_string(param, nullptr);
            if (id) {
                self->set_theme(id);
            }
        }),
        this);
    g_action_map_add_action(G_ACTION_MAP(window_), G_ACTION(theme_action_));
    g_object_unref(theme_action_);
}

void TerminalWindow::setup_key_controller() {
    GtkEventController* key_ctrl = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(key_ctrl, GTK_PHASE_CAPTURE);
    g_signal_connect(
        key_ctrl, "key-pressed",
        G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint keycode,
                       GdkModifierType state, gpointer data) -> gboolean {
            return static_cast<TerminalWindow*>(data)->on_key_pressed(keyval, keycode, state);
        }),
        this);
    gtk_widget_add_controller(GTK_WIDGET(window_), key_ctrl);
}

gboolean TerminalWindow::on_key_pressed(guint keyval, guint /*keycode*/, GdkModifierType state) {
    const guint mods = state & gtk_accelerator_get_default_mod_mask();
    const bool ctrl = (mods & GDK_CONTROL_MASK) != 0;
    const bool shift = (mods & GDK_SHIFT_MASK) != 0;
    const bool alt = (mods & GDK_ALT_MASK) != 0;

    GtkWidget* focused = gtk_window_get_focus(GTK_WINDOW(window_));
    const bool in_search =
        search_revealer_ &&
        gtk_revealer_get_reveal_child(search_revealer_) &&
        widget_is_descendant_of(focused, GTK_WIDGET(search_revealer_));

    if (in_search) {
        if (keyval == GDK_KEY_Escape) {
            hide_search_bar();
            return GDK_EVENT_STOP;
        }
        if (shift && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
            if (auto* pane = current_pane()) pane->search_previous();
            return GDK_EVENT_STOP;
        }
        return GDK_EVENT_PROPAGATE;
    }

    // Handle sticky touch modifiers (Ctrl / Alt) from the Phosh Extra-Keys bar
    if ((sticky_ctrl_ || sticky_alt_) && !ctrl && !alt) {
        guint32 ch = gdk_keyval_to_unicode(keyval);
        if (ch >= 0x20 && ch < 0x7f) {
            if (auto* pane = current_pane()) {
                std::string out;
                if (sticky_ctrl_) {
                    char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                    if (upper >= '@' && upper <= '_') {
                        out.push_back(static_cast<char>(upper - '@'));
                    } else {
                        out.push_back(static_cast<char>(ch));
                    }
                } else if (sticky_alt_) {
                    out.push_back('\x1b');
                    out.push_back(static_cast<char>(ch));
                }
                pane->feed_input(out);
                clear_sticky_modifiers();
                return GDK_EVENT_STOP;
            }
        }
    }

    // Ctrl+Shift shortcuts (iTerm2 / Linux Terminal conventions)
    if (ctrl && shift && !alt) {
        switch (keyval) {
            case GDK_KEY_T:
            case GDK_KEY_t: {
                std::string cwd;
                if (auto* split = current_split()) cwd = split->active_working_directory();
                add_tab(cwd);
                return GDK_EVENT_STOP;
            }
            case GDK_KEY_N:
            case GDK_KEY_n: {
                if (on_new_window_) {
                    std::string cwd;
                    if (auto* split = current_split()) cwd = split->active_working_directory();
                    on_new_window_(cwd);
                }
                return GDK_EVENT_STOP;
            }
            case GDK_KEY_D:
            case GDK_KEY_d:
                // 上下分屏 (Top / Bottom split, like iTerm2 Cmd+Shift+D)
                split_current(GTK_ORIENTATION_VERTICAL);
                return GDK_EVENT_STOP;
            case GDK_KEY_E:
            case GDK_KEY_e:
                // 左右分屏 (Left / Right split)
                split_current(GTK_ORIENTATION_HORIZONTAL);
                return GDK_EVENT_STOP;
            case GDK_KEY_W:
            case GDK_KEY_w:
                close_current_pane();
                return GDK_EVENT_STOP;
            case GDK_KEY_C:
            case GDK_KEY_c:
                if (auto* pane = current_pane()) pane->copy_clipboard();
                return GDK_EVENT_STOP;
            case GDK_KEY_V:
            case GDK_KEY_v:
                if (auto* pane = current_pane()) pane->paste_clipboard();
                return GDK_EVENT_STOP;
            case GDK_KEY_F:
            case GDK_KEY_f:
                toggle_search_bar();
                return GDK_EVENT_STOP;
            case GDK_KEY_Z:
            case GDK_KEY_z:
                if (auto* split = current_split()) split->toggle_zoom();
                return GDK_EVENT_STOP;
            case GDK_KEY_B:
            case GDK_KEY_b:
                if (auto* split = current_split()) split->equalize_splits();
                return GDK_EVENT_STOP;
            case GDK_KEY_K:
            case GDK_KEY_k:
                set_extra_keys_visible(!config_.show_extra_keys);
                return GDK_EVENT_STOP;
            case GDK_KEY_Up:
                if (auto* split = current_split()) split->focus_direction(FocusDirection::Up);
                return GDK_EVENT_STOP;
            case GDK_KEY_Down:
                if (auto* split = current_split()) split->focus_direction(FocusDirection::Down);
                return GDK_EVENT_STOP;
            case GDK_KEY_Left:
                if (auto* split = current_split()) split->focus_direction(FocusDirection::Left);
                return GDK_EVENT_STOP;
            case GDK_KEY_Right:
                if (auto* split = current_split()) split->focus_direction(FocusDirection::Right);
                return GDK_EVENT_STOP;
            case GDK_KEY_ISO_Left_Tab:
            case GDK_KEY_Tab:
                select_tab_relative(-1);
                return GDK_EVENT_STOP;
            case GDK_KEY_plus:
            case GDK_KEY_equal:
                change_font_size(1);
                return GDK_EVENT_STOP;
            case GDK_KEY_minus:
            case GDK_KEY_underscore:
                change_font_size(-1);
                return GDK_EVENT_STOP;
            default:
                break;
        }
    }

    // Ctrl+Alt+D also splits Left/Right
    if (ctrl && alt && !shift && (keyval == GDK_KEY_D || keyval == GDK_KEY_d)) {
        split_current(GTK_ORIENTATION_HORIZONTAL);
        return GDK_EVENT_STOP;
    }

    // Ctrl-only shortcuts
    if (ctrl && !shift && !alt) {
        switch (keyval) {
            case GDK_KEY_Page_Up:
                select_tab_relative(-1);
                return GDK_EVENT_STOP;
            case GDK_KEY_Page_Down:
                select_tab_relative(1);
                return GDK_EVENT_STOP;
            case GDK_KEY_Tab:
                select_tab_relative(1);
                return GDK_EVENT_STOP;
            case GDK_KEY_bracketright:
                if (auto* split = current_split()) split->cycle_focus(1);
                return GDK_EVENT_STOP;
            case GDK_KEY_bracketleft:
                if (auto* split = current_split()) split->cycle_focus(-1);
                return GDK_EVENT_STOP;
            case GDK_KEY_plus:
            case GDK_KEY_equal:
            case GDK_KEY_KP_Add:
                change_font_size(1);
                return GDK_EVENT_STOP;
            case GDK_KEY_minus:
            case GDK_KEY_KP_Subtract:
                change_font_size(-1);
                return GDK_EVENT_STOP;
            case GDK_KEY_0:
            case GDK_KEY_KP_0:
                reset_font_size();
                return GDK_EVENT_STOP;
            default:
                break;
        }
    }

    // Alt-only shortcuts: Alt+Arrows move pane focus, Alt+1..9 switch tabs
    if (alt && !ctrl && !shift) {
        if (keyval >= GDK_KEY_1 && keyval <= GDK_KEY_9) {
            select_tab_index(static_cast<int>(keyval - GDK_KEY_1));
            return GDK_EVENT_STOP;
        }
        switch (keyval) {
            case GDK_KEY_Up:
                if (auto* split = current_split(); split && split->pane_count() > 1) {
                    split->focus_direction(FocusDirection::Up);
                    return GDK_EVENT_STOP;
                }
                break;
            case GDK_KEY_Down:
                if (auto* split = current_split(); split && split->pane_count() > 1) {
                    split->focus_direction(FocusDirection::Down);
                    return GDK_EVENT_STOP;
                }
                break;
            case GDK_KEY_Left:
                if (auto* split = current_split(); split && split->pane_count() > 1) {
                    split->focus_direction(FocusDirection::Left);
                    return GDK_EVENT_STOP;
                }
                break;
            case GDK_KEY_Right:
                if (auto* split = current_split(); split && split->pane_count() > 1) {
                    split->focus_direction(FocusDirection::Right);
                    return GDK_EVENT_STOP;
                }
                break;
            default:
                break;
        }
    }

    return GDK_EVENT_PROPAGATE;
}

AdwTabPage* TerminalWindow::add_tab(const std::string& working_directory,
                                    const std::vector<std::string>& custom_command) {
    SplitContainer::Callbacks cbs;
    cbs.on_empty = [this](SplitContainer* container) {
        if (closing_window_) return;
        if (AdwTabPage* page = page_for_container(container)) {
            adw_tab_view_close_page(tab_view_, page);
        }
    };
    cbs.on_state_changed = [this](SplitContainer* container) {
        if (closing_window_) return;
        if (AdwTabPage* page = page_for_container(container)) {
            update_page_title(page, container);
        }
    };
    cbs.on_font_size_delta = [this](int delta) {
        change_font_size(delta);
    };

    auto split = std::make_unique<SplitContainer>(
        config_, std::move(cbs), working_directory, custom_command);
    SplitContainer* raw = split.get();

    AdwTabPage* page = adw_tab_view_append(tab_view_, raw->widget());
    tabs_.emplace(page, std::move(split));

    update_page_title(page, raw);
    adw_tab_view_set_selected_page(tab_view_, page);
    raw->focus_active();
    update_window_title();
    return page;
}

SplitContainer* TerminalWindow::current_split() const {
    if (!tab_view_) return nullptr;
    AdwTabPage* page = adw_tab_view_get_selected_page(tab_view_);
    if (!page) return nullptr;
    auto it = tabs_.find(page);
    return (it != tabs_.end()) ? it->second.get() : nullptr;
}

TerminalPane* TerminalWindow::current_pane() const {
    auto* split = current_split();
    return split ? split->active_pane() : nullptr;
}

AdwTabPage* TerminalWindow::page_for_container(SplitContainer* container) const {
    for (const auto& [page, ptr] : tabs_) {
        if (ptr.get() == container) return page;
    }
    return nullptr;
}

void TerminalWindow::split_current(GtkOrientation orientation) {
    if (auto* split = current_split()) {
        split->split_active(orientation);
    }
}

void TerminalWindow::close_current_pane() {
    if (auto* split = current_split()) {
        split->close_active_pane();
    }
}

void TerminalWindow::close_page(AdwTabPage* page) {
    if (!page) return;
    auto it = tabs_.find(page);
    if (it != tabs_.end()) {
        tabs_.erase(it);
    }
    adw_tab_view_close_page_finish(tab_view_, page, TRUE);

    if (adw_tab_view_get_n_pages(tab_view_) == 0) {
        closing_window_ = true;
        gtk_window_close(GTK_WINDOW(window_));
    } else {
        update_window_title();
        if (auto* split = current_split()) {
            split->focus_active();
        }
    }
}

void TerminalWindow::select_tab_index(int index) {
    int count = adw_tab_view_get_n_pages(tab_view_);
    if (count <= 0 || index < 0 || index >= count) return;
    AdwTabPage* page = adw_tab_view_get_nth_page(tab_view_, index);
    if (page) {
        adw_tab_view_set_selected_page(tab_view_, page);
    }
}

void TerminalWindow::select_tab_relative(int delta) {
    int count = adw_tab_view_get_n_pages(tab_view_);
    if (count <= 1) return;
    AdwTabPage* cur = adw_tab_view_get_selected_page(tab_view_);
    int pos = cur ? adw_tab_view_get_page_position(tab_view_, cur) : 0;
    int next = (pos + delta) % count;
    if (next < 0) next += count;
    select_tab_index(next);
}

void TerminalWindow::update_page_title(AdwTabPage* page, SplitContainer* split) {
    if (!page || !split) return;
    std::string title = split->tab_title();
    adw_tab_page_set_title(page, title.c_str());

    if (adw_tab_view_get_selected_page(tab_view_) == page) {
        update_window_title();
    }
}

void TerminalWindow::update_window_title() {
    if (auto* split = current_split()) {
        std::string title = split->tab_title();
        adw_window_title_set_title(window_title_, title.c_str());
        std::string subtitle;
        if (split->pane_count() > 1) {
            subtitle = std::to_string(split->pane_count()) + " panes";
            if (split->is_zoomed()) subtitle += " (zoomed)";
        }
        adw_window_title_set_subtitle(window_title_, subtitle.c_str());
        gtk_window_set_title(GTK_WINDOW(window_), title.c_str());
    }
}

void TerminalWindow::toggle_search_bar() {
    bool currently_open = gtk_revealer_get_reveal_child(search_revealer_) == TRUE;
    if (currently_open) {
        hide_search_bar();
    } else {
        gtk_revealer_set_reveal_child(search_revealer_, TRUE);
        gtk_widget_grab_focus(GTK_WIDGET(search_entry_));
    }
}

void TerminalWindow::hide_search_bar() {
    gtk_revealer_set_reveal_child(search_revealer_, FALSE);
    if (auto* pane = current_pane()) {
        pane->search_clear();
        pane->focus();
    }
}

void TerminalWindow::apply_search_query(bool jump_previous) {
    auto* pane = current_pane();
    if (!pane) return;
    const char* text = gtk_editable_get_text(GTK_EDITABLE(search_entry_));
    bool case_sensitive = gtk_toggle_button_get_active(search_case_btn_) == TRUE;
    if (text && text[0] != '\0') {
        if (pane->search_set_query(text, case_sensitive, false) && jump_previous) {
            pane->search_previous();
        }
    } else {
        pane->search_clear();
    }
}

void TerminalWindow::set_extra_keys_visible(bool visible) {
    config_.show_extra_keys = visible;
    config_.save();
    gtk_revealer_set_reveal_child(extra_keys_revealer_, visible ? TRUE : FALSE);
    if (extra_keys_action_) {
        g_simple_action_set_state(extra_keys_action_, g_variant_new_boolean(visible));
    }
    if (!visible) {
        clear_sticky_modifiers();
    }
}

void TerminalWindow::clear_sticky_modifiers() {
    sticky_ctrl_ = false;
    sticky_alt_ = false;
    if (sticky_ctrl_btn_ && gtk_toggle_button_get_active(sticky_ctrl_btn_)) {
        gtk_toggle_button_set_active(sticky_ctrl_btn_, FALSE);
    }
    if (sticky_alt_btn_ && gtk_toggle_button_get_active(sticky_alt_btn_)) {
        gtk_toggle_button_set_active(sticky_alt_btn_, FALSE);
    }
}

void TerminalWindow::apply_config_to_all() {
    for (auto& [page, split] : tabs_) {
        split->apply_config(config_);
    }
}

void TerminalWindow::apply_theme_chrome() {
    const ColorTheme& theme = find_theme(config_.theme_id);
    adw_style_manager_set_color_scheme(
        adw_style_manager_get_default(),
        theme.is_light ? ADW_COLOR_SCHEME_FORCE_LIGHT : ADW_COLOR_SCHEME_FORCE_DARK);
    if (theme.is_light) {
        gtk_widget_add_css_class(GTK_WIDGET(window_), "light-theme");
    } else {
        gtk_widget_remove_css_class(GTK_WIDGET(window_), "light-theme");
    }
}

void TerminalWindow::set_theme(const std::string& theme_id) {
    config_.theme_id = theme_id;
    config_.save();
    if (theme_action_) {
        g_simple_action_set_state(theme_action_, g_variant_new_string(theme_id.c_str()));
    }
    apply_theme_chrome();
    apply_config_to_all();
}

void TerminalWindow::change_font_size(int delta) {
    config_.font_size = std::clamp(config_.font_size + delta, 6, 36);
    config_.save();
    update_font_size_label();
    apply_config_to_all();
}

void TerminalWindow::reset_font_size() {
    config_.font_size = 11;
    config_.save();
    update_font_size_label();
    for (auto& [page, split] : tabs_) {
        split->reset_font_scale();
        split->apply_config(config_);
    }
}

void TerminalWindow::update_font_size_label() {
    if (!font_size_reset_btn_) return;
    std::string label = std::to_string(config_.font_size) + " pt";
    gtk_button_set_label(font_size_reset_btn_, label.c_str());
}

void TerminalWindow::show_shortcuts_dialog() {
    static const char* kShortcutsText =
        "Tabs:\n"
        "  Ctrl+Shift+T        New Tab (inherits CWD)\n"
        "  Ctrl+Shift+N        New Window\n"
        "  Ctrl+PageUp / Down  Previous / Next Tab\n"
        "  Ctrl+Tab / Sh+Tab   Next / Previous Tab\n"
        "  Alt+1 .. Alt+9      Jump to Tab 1..9\n\n"
        "Split Panes (iTerm2 style):\n"
        "  Ctrl+Shift+D        Split Up / Down (上下分屏)\n"
        "  Ctrl+Shift+E        Split Left / Right (左右分屏)\n"
        "  Ctrl+Shift+W        Close Active Pane / Tab\n"
        "  Ctrl+Shift+Z        Zoom / Unzoom Active Pane\n"
        "  Ctrl+Shift+B        Equalize Split Sizes\n"
        "  Alt+Arrows          Move Focus Between Panes\n"
        "  Ctrl+Shift+Arrows   Move Focus Between Panes\n"
        "  Ctrl+] / Ctrl+[     Next / Previous Pane\n\n"
        "Terminal & Phosh:\n"
        "  Ctrl+Shift+C / V    Copy / Paste\n"
        "  Ctrl+Shift+F        Find in Scrollback\n"
        "  Ctrl+Plus / Minus   Font Size Larger / Smaller\n"
        "  Ctrl+0              Reset Font Size\n"
        "  Ctrl+Shift+K        Toggle Touch Extra Keys Bar\n"
        "  Right-Click / Hold  Pane Context Menu";

    AdwAlertDialog* dialog = ADW_ALERT_DIALOG(
        adw_alert_dialog_new("Keyboard Shortcuts", kShortcutsText));
    adw_alert_dialog_add_response(dialog, "close", "Close");
    adw_alert_dialog_set_default_response(dialog, "close");
    adw_alert_dialog_set_close_response(dialog, "close");
    adw_dialog_present(ADW_DIALOG(dialog), GTK_WIDGET(window_));
}

} // namespace phoshterm
