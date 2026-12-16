#pragma once

#include "config.hpp"
#include "themes.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <gtk/gtk.h>
#include <vte/vte.h>

namespace phoshterm {

class TerminalPane {
public:
    struct Callbacks {
        std::function<void(TerminalPane*)> on_focus;
        std::function<void(TerminalPane*)> on_exited;
        std::function<void(TerminalPane*)> on_title_changed;
        std::function<void(TerminalPane*, GtkOrientation)> on_split_requested;
        std::function<void(TerminalPane*)> on_close_requested;
        std::function<void(TerminalPane*)> on_zoom_requested;
        std::function<void(int)> on_font_size_delta;
    };

    TerminalPane(const AppConfig& config, Callbacks callbacks);
    ~TerminalPane();

    TerminalPane(const TerminalPane&) = delete;
    TerminalPane& operator=(const TerminalPane&) = delete;

    GtkWidget* root_widget() const { return root_; }
    VteTerminal* vte() const { return vte_; }

    void spawn_shell(const std::string& working_directory = "",
                     const std::vector<std::string>& custom_command = {});

    void apply_config(const AppConfig& config);
    void apply_theme(const ColorTheme& theme);
    void set_font(const std::string& family, int size);
    void adjust_font_scale(double delta);
    void reset_font_scale();

    void focus();
    void set_active_visual(bool active, bool multi_pane);

    void copy_clipboard();
    void paste_clipboard();
    void clear_terminal();
    void feed_input(const std::string& data);
    void terminate_child();

    bool search_set_query(const std::string& query, bool case_sensitive, bool use_regex);
    bool search_next();
    bool search_previous();
    void search_clear();

    std::string title() const;
    std::string current_working_directory() const;

private:
    void setup_context_menu();
    void popup_context_menu(double x, double y);
    static void on_spawn_finished(VteTerminal* terminal, GPid pid, GError* error, gpointer user_data);

    GtkWidget* root_ = nullptr;
    VteTerminal* vte_ = nullptr;
    GtkWidget* scrollbar_ = nullptr;
    GtkPopoverMenu* context_menu_ = nullptr;
    GSimpleActionGroup* action_group_ = nullptr;
    GCancellable* spawn_cancellable_ = nullptr;

    GPid child_pid_ = -1;
    bool child_exited_ = false;
    bool has_visual_state_ = false;
    bool last_active_visual_ = false;
    bool last_multi_visual_ = false;
    double pinch_ref_scale_ = 1.0;
    std::string initial_working_dir_;
    Callbacks callbacks_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    std::vector<gulong> vte_handlers_;
};

} // namespace phoshterm
