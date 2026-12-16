#pragma once

#include "config.hpp"
#include "terminal_pane.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <gtk/gtk.h>

namespace phoshterm {

enum class FocusDirection {
    Up,
    Down,
    Left,
    Right
};

class SplitContainer {
public:
    struct Callbacks {
        std::function<void(SplitContainer*)> on_empty;
        std::function<void(SplitContainer*)> on_state_changed;
        std::function<void(int)> on_font_size_delta;
    };

    SplitContainer(const AppConfig& config,
                   Callbacks callbacks,
                   const std::string& working_directory = "",
                   const std::vector<std::string>& custom_command = {});
    ~SplitContainer();

    SplitContainer(const SplitContainer&) = delete;
    SplitContainer& operator=(const SplitContainer&) = delete;

    GtkWidget* widget() const { return container_; }
    TerminalPane* active_pane() const { return active_pane_; }
    size_t pane_count() const { return panes_.size(); }
    bool is_zoomed() const { return zoomed_; }

    TerminalPane* split_active(GtkOrientation orientation);
    TerminalPane* split_pane(TerminalPane* target, GtkOrientation orientation);
    void close_active_pane();
    void close_pane(TerminalPane* target);

    void focus_active();
    void focus_direction(FocusDirection dir);
    void cycle_focus(int delta);

    void toggle_zoom(TerminalPane* target = nullptr);
    void unzoom();
    void equalize_splits();

    void apply_config(const AppConfig& config);
    void adjust_font_scale(double delta);
    void reset_font_scale();

    std::string tab_title() const;
    std::string active_working_directory() const;

private:
    TerminalPane* create_pane(const std::string& working_directory,
                              const std::vector<std::string>& custom_command = {});
    void set_active_pane(TerminalPane* pane);
    void refresh_pane_visuals();
    TerminalPane* find_first_pane_in_subtree(GtkWidget* widget) const;
    void set_subtree_visible(GtkWidget* widget, bool visible);
    int count_axis_leaves(GtkWidget* widget, GtkOrientation axis) const;
    void equalize_widget(GtkWidget* widget);

    AppConfig config_;
    Callbacks callbacks_;

    GtkWidget* container_ = nullptr;
    GtkWidget* tree_root_ = nullptr;
    std::vector<std::unique_ptr<TerminalPane>> panes_;
    TerminalPane* active_pane_ = nullptr;

    bool zoomed_ = false;
    TerminalPane* zoomed_pane_ = nullptr;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace phoshterm
