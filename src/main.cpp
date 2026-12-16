#include "config.hpp"
#include "terminal_window.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include <adwaita.h>
#include <gtk/gtk.h>

namespace {

constexpr const char* kAppCss = R"CSS(
.phosh-terminal-window {
    background-color: #16161e;
}

.split-container {
    background-color: #16161e;
}

.split-paned > separator {
    min-width: 5px;
    min-height: 5px;
    background-color: #292e42;
    transition: background-color 120ms ease;
}

.split-paned > separator:hover,
.split-paned > separator:active {
    background-color: #7aa2f7;
}

.terminal-pane {
    border: 2px solid transparent;
}

.terminal-pane.in-split.active-pane {
    border: 2px solid #7aa2f7;
}

.terminal-pane.in-split.inactive-pane {
    border: 2px solid #24283b;
}

.font-zoom-box {
    margin: 4px 8px;
}

.font-zoom-value {
    min-width: 58px;
    font-weight: 600;
}

.terminal-scrollbar {
    background-color: transparent;
    padding: 0;
}

.terminal-scrollbar slider {
    min-width: 4px;
    min-height: 24px;
    border-radius: 999px;
    background-color: alpha(#a9b1d6, 0.28);
}

.terminal-scrollbar slider:hover {
    background-color: alpha(#a9b1d6, 0.55);
}

.search-bar-box {
    background-color: #1f2335;
    border-radius: 8px;
    padding: 4px 6px;
}

.extra-keys-bar {
    background-color: #16161e;
    border-top: 1px solid #292e42;
}

.extra-key-btn {
    min-height: 30px;
    min-width: 34px;
    padding: 2px 8px;
    font-size: 12px;
    font-weight: 600;
    border-radius: 6px;
}

.extra-key-btn:checked {
    background-color: #7aa2f7;
    color: #16161e;
}

/* Light theme chrome overrides */
.phosh-terminal-window.light-theme {
    background-color: #ffffff;
}

.phosh-terminal-window.light-theme .split-container {
    background-color: #ffffff;
}

.phosh-terminal-window.light-theme .split-paned > separator {
    background-color: #d0d7de;
}

.phosh-terminal-window.light-theme .split-paned > separator:hover,
.phosh-terminal-window.light-theme .split-paned > separator:active {
    background-color: #0969da;
}

.phosh-terminal-window.light-theme .terminal-pane.in-split.active-pane {
    border: 2px solid #0969da;
}

.phosh-terminal-window.light-theme .terminal-pane.in-split.inactive-pane {
    border: 2px solid #d8dee4;
}

.phosh-terminal-window.light-theme .terminal-scrollbar slider {
    background-color: alpha(#24292f, 0.28);
}

.phosh-terminal-window.light-theme .terminal-scrollbar slider:hover {
    background-color: alpha(#24292f, 0.55);
}

.phosh-terminal-window.light-theme .search-bar-box {
    background-color: #f0f2f5;
}

.phosh-terminal-window.light-theme .extra-keys-bar {
    background-color: #f6f8fa;
    border-top: 1px solid #d0d7de;
}

.phosh-terminal-window.light-theme .extra-key-btn:checked {
    background-color: #0969da;
    color: #ffffff;
}
)CSS";

struct LaunchOptions {
    std::string working_directory;
    std::vector<std::string> command;
};

void install_css() {
    GtkCssProvider* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, kAppCss);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

void spawn_window(AdwApplication* app,
                  const std::string& working_directory,
                  const std::vector<std::string>& command) {
    phoshterm::AppConfig cfg = phoshterm::AppConfig::load();
    auto* win = new phoshterm::TerminalWindow(
        app,
        std::move(cfg),
        [app](const std::string& cwd) {
            spawn_window(app, cwd, {});
        },
        working_directory,
        command);
    win->present();
}

LaunchOptions parse_cli(int argc, char* argv[], std::vector<char*>& gtk_argv) {
    LaunchOptions opts;
    gtk_argv.push_back(argv[0]);

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "-d" || arg == "--working-directory") && i + 1 < argc) {
            opts.working_directory = argv[++i];
        } else if (arg == "-e" || arg == "--command" || arg == "--") {
            for (int j = i + 1; j < argc; ++j) {
                opts.command.emplace_back(argv[j]);
            }
            break;
        } else if (arg == "-h" || arg == "--help") {
            std::cout
                << "Usage: phosh-terminal [OPTIONS]\n"
                << "  -d, --working-directory DIR   Start shell in DIR\n"
                << "  -e, --command CMD [ARGS...]   Run CMD instead of default shell\n"
                << "  -h, --help                    Show this help message\n";
            std::exit(0);
        } else {
            gtk_argv.push_back(argv[i]);
        }
    }
    return opts;
}

} // namespace

int main(int argc, char* argv[]) {
    std::vector<char*> gtk_argv;
    LaunchOptions opts = parse_cli(argc, argv, gtk_argv);

    AdwApplication* app = adw_application_new(
        "io.local.PhoshTerminal",
        G_APPLICATION_NON_UNIQUE);

    g_signal_connect(
        app, "startup",
        G_CALLBACK(+[](GApplication*, gpointer) {
            adw_style_manager_set_color_scheme(
                adw_style_manager_get_default(),
                ADW_COLOR_SCHEME_PREFER_DARK);
            install_css();
        }),
        nullptr);

    g_signal_connect(
        app, "activate",
        G_CALLBACK(+[](GApplication* gapp, gpointer user_data) {
            auto* launch = static_cast<LaunchOptions*>(user_data);
            spawn_window(ADW_APPLICATION(gapp), launch->working_directory, launch->command);
        }),
        &opts);

    int gtk_argc = static_cast<int>(gtk_argv.size());
    int status = g_application_run(G_APPLICATION(app), gtk_argc, gtk_argv.data());
    g_object_unref(app);
    return status;
}
