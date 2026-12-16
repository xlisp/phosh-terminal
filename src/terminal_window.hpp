#pragma once

#include "config.hpp"
#include "split_container.hpp"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <adwaita.h>
#include <gtk/gtk.h>

namespace phoshterm {

class TerminalWindow {
public:
    TerminalWindow(AdwApplication* app,
                   AppConfig config,
                   std::function<void(const std::string&)> on_new_window,
                   const std::string& working_directory = "",
                   const std::vector<std::string>& custom_command = {});
    ~TerminalWindow();

    TerminalWindow(const TerminalWindow&) = delete;
    TerminalWindow& operator=(const TerminalWindow&) = delete;

    GtkWindow* gtk_window() const { return GTK_WINDOW(window_); }
    void present();

    AdwTabPage* add_tab(const std::string& working_directory = "",
                        const std::vector<std::string>& custom_command = {});

private:
    void build_ui();
    void build_header_bar();
    void build_search_bar();
    void build_extra_keys_bar();
    void setup_actions();
    void setup_key_controller();

    SplitContainer* current_split() const;
    TerminalPane* current_pane() const;
    AdwTabPage* page_for_container(SplitContainer* container) const;

    void split_current(GtkOrientation orientation);
    void close_current_pane();
    void close_page(AdwTabPage* page);
    void select_tab_index(int index);
    void select_tab_relative(int delta);
    void update_page_title(AdwTabPage* page, SplitContainer* split);
    void update_window_title();

    void toggle_search_bar();
    void hide_search_bar();
    void apply_search_query(bool jump_previous);

    void set_extra_keys_visible(bool visible);
    void clear_sticky_modifiers();
    void apply_config_to_all();
    void apply_theme_chrome();
    void set_theme(const std::string& theme_id);
    void change_font_size(int delta);
    void reset_font_size();
    void update_font_size_label();
    void show_shortcuts_dialog();

    gboolean on_key_pressed(guint keyval, guint keycode, GdkModifierType state);

    AdwApplication* app_ = nullptr;
    AppConfig config_;
    std::function<void(const std::string&)> on_new_window_;

    AdwApplicationWindow* window_ = nullptr;
    AdwTabOverview* tab_overview_ = nullptr;
    AdwToolbarView* toolbar_view_ = nullptr;
    AdwHeaderBar* header_bar_ = nullptr;
    AdwWindowTitle* window_title_ = nullptr;
    AdwTabBar* tab_bar_ = nullptr;
    AdwTabView* tab_view_ = nullptr;
    AdwTabButton* tab_button_ = nullptr;

    // Search bar
    GtkRevealer* search_revealer_ = nullptr;
    GtkSearchEntry* search_entry_ = nullptr;
    GtkToggleButton* search_case_btn_ = nullptr;

    // Phosh touch extra-keys bar
    GtkRevealer* extra_keys_revealer_ = nullptr;
    GtkToggleButton* sticky_ctrl_btn_ = nullptr;
    GtkToggleButton* sticky_alt_btn_ = nullptr;
    bool sticky_ctrl_ = false;
    bool sticky_alt_ = false;

    GSimpleAction* extra_keys_action_ = nullptr;
    GSimpleAction* theme_action_ = nullptr;
    GtkButton* font_size_reset_btn_ = nullptr;

    std::unordered_map<AdwTabPage*, std::unique_ptr<SplitContainer>> tabs_;
    bool closing_window_ = false;
};

} // namespace phoshterm
