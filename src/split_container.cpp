#include "split_container.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace phoshterm {

SplitContainer::SplitContainer(const AppConfig& config,
                               Callbacks callbacks,
                               const std::string& working_directory,
                               const std::vector<std::string>& custom_command)
    : config_(config), callbacks_(std::move(callbacks)) {
    container_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    g_object_ref_sink(container_);
    gtk_widget_set_hexpand(container_, TRUE);
    gtk_widget_set_vexpand(container_, TRUE);
    gtk_widget_add_css_class(container_, "split-container");

    TerminalPane* first = create_pane(working_directory, custom_command);
    tree_root_ = first->root_widget();
    gtk_box_append(GTK_BOX(container_), tree_root_);
    set_active_pane(first);
}

SplitContainer::~SplitContainer() {
    *alive_ = false;
    if (container_) {
        if (tree_root_ && gtk_widget_get_parent(tree_root_) == container_) {
            gtk_box_remove(GTK_BOX(container_), tree_root_);
        }
        tree_root_ = nullptr;
    }
    panes_.clear();
    active_pane_ = nullptr;

    if (container_) {
        g_object_unref(container_);
        container_ = nullptr;
    }
}

TerminalPane* SplitContainer::create_pane(const std::string& working_directory,
                                          const std::vector<std::string>& custom_command) {
    TerminalPane::Callbacks cbs;
    cbs.on_focus = [this](TerminalPane* pane) {
        set_active_pane(pane);
    };
    cbs.on_title_changed = [this](TerminalPane* pane) {
        if (pane == active_pane_ && callbacks_.on_state_changed) {
            callbacks_.on_state_changed(this);
        }
    };
    cbs.on_split_requested = [this](TerminalPane* pane, GtkOrientation orientation) {
        split_pane(pane, orientation);
    };
    cbs.on_close_requested = [this](TerminalPane* pane) {
        pane->terminate_child();
        close_pane(pane);
    };
    cbs.on_zoom_requested = [this](TerminalPane* pane) {
        toggle_zoom(pane);
    };
    cbs.on_font_size_delta = [this](int delta) {
        if (callbacks_.on_font_size_delta) {
            callbacks_.on_font_size_delta(delta);
        }
    };
    cbs.on_exited = [this](TerminalPane* pane) {
        struct DeferCtx {
            SplitContainer* self;
            TerminalPane* pane;
            std::weak_ptr<bool> alive;
        };
        auto* ctx = new DeferCtx{this, pane, alive_};
        g_idle_add(
            +[](gpointer data) -> gboolean {
                std::unique_ptr<DeferCtx> c(static_cast<DeferCtx*>(data));
                auto lock = c->alive.lock();
                if (lock && *lock) {
                    c->self->close_pane(c->pane);
                }
                return G_SOURCE_REMOVE;
            },
            ctx);
    };

    auto pane = std::make_unique<TerminalPane>(config_, std::move(cbs));
    TerminalPane* raw = pane.get();
    panes_.push_back(std::move(pane));
    raw->spawn_shell(working_directory, custom_command);
    return raw;
}

void SplitContainer::set_active_pane(TerminalPane* pane) {
    if (!pane) return;
    bool changed = (active_pane_ != pane);
    active_pane_ = pane;
    refresh_pane_visuals();
    if (changed && callbacks_.on_state_changed) {
        callbacks_.on_state_changed(this);
    }
}

void SplitContainer::refresh_pane_visuals() {
    bool multi = (panes_.size() > 1) && !zoomed_;
    for (auto& p : panes_) {
        p->set_active_visual(p.get() == active_pane_, multi);
    }
}

TerminalPane* SplitContainer::split_active(GtkOrientation orientation) {
    TerminalPane* target = active_pane_;
    if (!target && !panes_.empty()) {
        target = panes_.front().get();
    }
    if (!target) return nullptr;
    return split_pane(target, orientation);
}

TerminalPane* SplitContainer::split_pane(TerminalPane* target, GtkOrientation orientation) {
    if (!target) return nullptr;

    if (zoomed_) {
        unzoom();
    }

    GtkWidget* target_w = target->root_widget();
    GtkWidget* parent = gtk_widget_get_parent(target_w);
    if (!parent) return nullptr;

    if (GtkRoot* root = gtk_widget_get_root(container_)) {
        gtk_root_set_focus(root, nullptr);
    }

    int alloc_w = gtk_widget_get_width(target_w);
    int alloc_h = gtk_widget_get_height(target_w);

    std::string cwd = target->current_working_directory();
    TerminalPane* new_pane = create_pane(cwd);

    GtkWidget* paned = gtk_paned_new(orientation);
    gtk_paned_set_wide_handle(GTK_PANED(paned), TRUE);
    gtk_paned_set_resize_start_child(GTK_PANED(paned), TRUE);
    gtk_paned_set_resize_end_child(GTK_PANED(paned), TRUE);
    gtk_paned_set_shrink_start_child(GTK_PANED(paned), TRUE);
    gtk_paned_set_shrink_end_child(GTK_PANED(paned), TRUE);
    gtk_widget_set_hexpand(paned, TRUE);
    gtk_widget_set_vexpand(paned, TRUE);
    gtk_widget_add_css_class(paned, "split-paned");

    if (parent == container_) {
        gtk_box_remove(GTK_BOX(container_), target_w);
        gtk_paned_set_start_child(GTK_PANED(paned), target_w);
        gtk_paned_set_end_child(GTK_PANED(paned), new_pane->root_widget());
        gtk_box_append(GTK_BOX(container_), paned);
        tree_root_ = paned;
    } else if (GTK_IS_PANED(parent)) {
        GtkPaned* parent_paned = GTK_PANED(parent);
        bool is_start = (gtk_paned_get_start_child(parent_paned) == target_w);
        if (is_start) {
            gtk_paned_set_start_child(parent_paned, nullptr);
        } else {
            gtk_paned_set_end_child(parent_paned, nullptr);
        }

        gtk_paned_set_start_child(GTK_PANED(paned), target_w);
        gtk_paned_set_end_child(GTK_PANED(paned), new_pane->root_widget());

        if (is_start) {
            gtk_paned_set_start_child(parent_paned, paned);
        } else {
            gtk_paned_set_end_child(parent_paned, paned);
        }
    }

    int half = (orientation == GTK_ORIENTATION_VERTICAL) ? (alloc_h / 2) : (alloc_w / 2);
    if (half > 24) {
        gtk_paned_set_position(GTK_PANED(paned), half);
    }

    set_active_pane(new_pane);
    new_pane->focus();

    if (callbacks_.on_state_changed) {
        callbacks_.on_state_changed(this);
    }

    return new_pane;
}

void SplitContainer::close_active_pane() {
    if (!active_pane_) return;
    active_pane_->terminate_child();
    close_pane(active_pane_);
}

void SplitContainer::close_pane(TerminalPane* target) {
    if (!target) return;

    auto it = std::find_if(panes_.begin(), panes_.end(),
                           [target](const auto& p) { return p.get() == target; });
    if (it == panes_.end()) {
        return;
    }

    if (zoomed_) {
        unzoom();
    }

    if (GtkRoot* root = gtk_widget_get_root(container_)) {
        gtk_root_set_focus(root, nullptr);
    }

    if (panes_.size() <= 1) {
        GtkWidget* w = target->root_widget();
        if (w && gtk_widget_get_parent(w) == container_) {
            gtk_box_remove(GTK_BOX(container_), w);
        }
        tree_root_ = nullptr;
        active_pane_ = nullptr;
        panes_.erase(it);

        if (callbacks_.on_empty) {
            callbacks_.on_empty(this);
        }
        return;
    }

    GtkWidget* target_w = target->root_widget();
    GtkWidget* parent = gtk_widget_get_parent(target_w);
    GtkWidget* surviving_subtree = nullptr;

    if (parent && GTK_IS_PANED(parent)) {
        GtkPaned* parent_paned = GTK_PANED(parent);
        GtkWidget* start_w = gtk_paned_get_start_child(parent_paned);
        GtkWidget* end_w = gtk_paned_get_end_child(parent_paned);
        GtkWidget* sibling = (start_w == target_w) ? end_w : start_w;
        GtkWidget* grandparent = gtk_widget_get_parent(parent);

        if (sibling) {
            g_object_ref(sibling);
        }

        gtk_paned_set_start_child(parent_paned, nullptr);
        gtk_paned_set_end_child(parent_paned, nullptr);

        if (grandparent == container_) {
            gtk_box_remove(GTK_BOX(container_), parent);
            if (sibling) {
                gtk_box_append(GTK_BOX(container_), sibling);
            }
            tree_root_ = sibling;
        } else if (grandparent && GTK_IS_PANED(grandparent)) {
            GtkPaned* gp = GTK_PANED(grandparent);
            if (gtk_paned_get_start_child(gp) == parent) {
                gtk_paned_set_start_child(gp, sibling);
            } else {
                gtk_paned_set_end_child(gp, sibling);
            }
        }

        surviving_subtree = sibling;
        if (sibling) {
            g_object_unref(sibling);
        }
    }

    bool was_active = (active_pane_ == target);
    if (was_active) {
        active_pane_ = nullptr;
    }

    panes_.erase(it);

    if (was_active || !active_pane_) {
        TerminalPane* next = find_first_pane_in_subtree(surviving_subtree);
        if (!next && !panes_.empty()) {
            next = panes_.front().get();
        }
        if (next) {
            set_active_pane(next);
            next->focus();
        }
    } else {
        refresh_pane_visuals();
    }

    if (callbacks_.on_state_changed) {
        callbacks_.on_state_changed(this);
    }
}

void SplitContainer::focus_active() {
    if (active_pane_) {
        active_pane_->focus();
    } else if (!panes_.empty()) {
        set_active_pane(panes_.front().get());
        active_pane_->focus();
    }
}

void SplitContainer::focus_direction(FocusDirection dir) {
    if (panes_.size() <= 1 || !active_pane_ || zoomed_) return;

    graphene_rect_t cur_rect{};
    if (!gtk_widget_compute_bounds(active_pane_->root_widget(), container_, &cur_rect)) {
        return;
    }

    const float cur_cx = cur_rect.origin.x + cur_rect.size.width * 0.5f;
    const float cur_cy = cur_rect.origin.y + cur_rect.size.height * 0.5f;
    const float cur_left = cur_rect.origin.x;
    const float cur_right = cur_rect.origin.x + cur_rect.size.width;
    const float cur_top = cur_rect.origin.y;
    const float cur_bottom = cur_rect.origin.y + cur_rect.size.height;

    TerminalPane* best = nullptr;
    float best_score = std::numeric_limits<float>::max();

    for (const auto& candidate : panes_) {
        if (candidate.get() == active_pane_) continue;

        graphene_rect_t r{};
        if (!gtk_widget_compute_bounds(candidate->root_widget(), container_, &r)) {
            continue;
        }

        const float cx = r.origin.x + r.size.width * 0.5f;
        const float cy = r.origin.y + r.size.height * 0.5f;
        const float left = r.origin.x;
        const float right = r.origin.x + r.size.width;
        const float top = r.origin.y;
        const float bottom = r.origin.y + r.size.height;

        float primary_dist = 0.0f;
        float secondary_dist = 0.0f;
        float overlap = 0.0f;

        switch (dir) {
            case FocusDirection::Up:
                if (bottom > cur_top + 4.0f) continue;
                primary_dist = cur_top - bottom;
                secondary_dist = std::abs(cx - cur_cx);
                overlap = std::max(0.0f, std::min(cur_right, right) - std::max(cur_left, left));
                break;
            case FocusDirection::Down:
                if (top < cur_bottom - 4.0f) continue;
                primary_dist = top - cur_bottom;
                secondary_dist = std::abs(cx - cur_cx);
                overlap = std::max(0.0f, std::min(cur_right, right) - std::max(cur_left, left));
                break;
            case FocusDirection::Left:
                if (right > cur_left + 4.0f) continue;
                primary_dist = cur_left - right;
                secondary_dist = std::abs(cy - cur_cy);
                overlap = std::max(0.0f, std::min(cur_bottom, bottom) - std::max(cur_top, top));
                break;
            case FocusDirection::Right:
                if (left < cur_right - 4.0f) continue;
                primary_dist = left - cur_right;
                secondary_dist = std::abs(cy - cur_cy);
                overlap = std::max(0.0f, std::min(cur_bottom, bottom) - std::max(cur_top, top));
                break;
        }

        // Strongly prefer panes that overlap along the perpendicular axis
        float penalty = (overlap > 1.0f) ? 0.0f : 5000.0f;
        float score = penalty + primary_dist * 10.0f + secondary_dist;
        if (score < best_score) {
            best_score = score;
            best = candidate.get();
        }
    }

    if (best) {
        set_active_pane(best);
        best->focus();
    }
}

void SplitContainer::cycle_focus(int delta) {
    if (panes_.size() <= 1 || zoomed_) return;

    size_t idx = 0;
    for (size_t i = 0; i < panes_.size(); ++i) {
        if (panes_[i].get() == active_pane_) {
            idx = i;
            break;
        }
    }

    int next_idx = (static_cast<int>(idx) + delta) % static_cast<int>(panes_.size());
    if (next_idx < 0) next_idx += static_cast<int>(panes_.size());

    TerminalPane* next = panes_[static_cast<size_t>(next_idx)].get();
    set_active_pane(next);
    next->focus();
}

void SplitContainer::toggle_zoom(TerminalPane* target) {
    if (panes_.size() <= 1) {
        if (zoomed_) unzoom();
        return;
    }

    if (!target) target = active_pane_;
    if (!target) return;

    if (zoomed_) {
        bool same = (zoomed_pane_ == target);
        unzoom();
        if (same) return;
    }

    target->focus();

    // Hide all sibling subtrees along the path from target to tree_root_
    GtkWidget* cur = target->root_widget();
    while (cur && cur != tree_root_) {
        GtkWidget* parent = gtk_widget_get_parent(cur);
        if (parent && GTK_IS_PANED(parent)) {
            GtkPaned* paned = GTK_PANED(parent);
            GtkWidget* start_w = gtk_paned_get_start_child(paned);
            GtkWidget* end_w = gtk_paned_get_end_child(paned);
            GtkWidget* sibling = (start_w == cur) ? end_w : start_w;
            if (sibling) {
                gtk_widget_set_visible(sibling, FALSE);
            }
        }
        cur = parent;
    }

    zoomed_ = true;
    zoomed_pane_ = target;
    set_active_pane(target);
    target->focus();

    if (callbacks_.on_state_changed) {
        callbacks_.on_state_changed(this);
    }
}

void SplitContainer::unzoom() {
    if (!zoomed_) return;
    set_subtree_visible(tree_root_, true);
    zoomed_ = false;
    zoomed_pane_ = nullptr;
    refresh_pane_visuals();

    if (active_pane_) {
        active_pane_->focus();
    }
    if (callbacks_.on_state_changed) {
        callbacks_.on_state_changed(this);
    }
}

void SplitContainer::set_subtree_visible(GtkWidget* widget, bool visible) {
    if (!widget) return;
    gtk_widget_set_visible(widget, visible ? TRUE : FALSE);
    if (GTK_IS_PANED(widget)) {
        set_subtree_visible(gtk_paned_get_start_child(GTK_PANED(widget)), visible);
        set_subtree_visible(gtk_paned_get_end_child(GTK_PANED(widget)), visible);
    }
}

int SplitContainer::count_axis_leaves(GtkWidget* widget, GtkOrientation axis) const {
    if (!widget) return 0;
    if (GTK_IS_PANED(widget)) {
        GtkPaned* paned = GTK_PANED(widget);
        GtkOrientation orient = gtk_orientable_get_orientation(GTK_ORIENTABLE(paned));
        int left = count_axis_leaves(gtk_paned_get_start_child(paned), axis);
        int right = count_axis_leaves(gtk_paned_get_end_child(paned), axis);
        if (orient == axis) {
            return std::max(1, left) + std::max(1, right);
        }
        return std::max({1, left, right});
    }
    return 1;
}

void SplitContainer::equalize_widget(GtkWidget* widget) {
    if (!widget || !GTK_IS_PANED(widget)) return;

    GtkPaned* paned = GTK_PANED(widget);
    GtkOrientation orient = gtk_orientable_get_orientation(GTK_ORIENTABLE(paned));
    GtkWidget* start_w = gtk_paned_get_start_child(paned);
    GtkWidget* end_w = gtk_paned_get_end_child(paned);

    int total = (orient == GTK_ORIENTATION_VERTICAL)
                    ? gtk_widget_get_height(widget)
                    : gtk_widget_get_width(widget);
    int start_leaves = count_axis_leaves(start_w, orient);
    int end_leaves = count_axis_leaves(end_w, orient);
    int sum = start_leaves + end_leaves;

    if (total > 24 && sum > 0) {
        int pos = (total * start_leaves) / sum;
        gtk_paned_set_position(paned, pos);
    }

    equalize_widget(start_w);
    equalize_widget(end_w);
}

void SplitContainer::equalize_splits() {
    if (zoomed_) unzoom();
    equalize_widget(tree_root_);
}

void SplitContainer::apply_config(const AppConfig& config) {
    config_ = config;
    for (auto& p : panes_) {
        p->apply_config(config_);
    }
}

void SplitContainer::adjust_font_scale(double delta) {
    for (auto& p : panes_) {
        p->adjust_font_scale(delta);
    }
}

void SplitContainer::reset_font_scale() {
    for (auto& p : panes_) {
        p->reset_font_scale();
    }
}

TerminalPane* SplitContainer::find_first_pane_in_subtree(GtkWidget* widget) const {
    if (!widget) return nullptr;
    for (const auto& p : panes_) {
        if (p->root_widget() == widget) {
            return p.get();
        }
    }
    if (GTK_IS_PANED(widget)) {
        if (auto* found = find_first_pane_in_subtree(gtk_paned_get_start_child(GTK_PANED(widget)))) {
            return found;
        }
        return find_first_pane_in_subtree(gtk_paned_get_end_child(GTK_PANED(widget)));
    }
    return nullptr;
}

std::string SplitContainer::tab_title() const {
    std::string base = active_pane_ ? active_pane_->title() : "Terminal";
    if (zoomed_) {
        base += " [Z]";
    } else if (panes_.size() > 1) {
        base += " [" + std::to_string(panes_.size()) + "]";
    }
    return base;
}

std::string SplitContainer::active_working_directory() const {
    return active_pane_ ? active_pane_->current_working_directory() : "";
}

} // namespace phoshterm
