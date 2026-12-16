#pragma once

#include <string>

namespace phoshterm {

struct AppConfig {
    std::string font_family = "DejaVu Sans Mono";
    int font_size = 11;
    std::string theme_id = "tokyo-night";
    long scrollback_lines = 10000;
    bool show_extra_keys = false;
    bool audible_bell = false;
    bool cursor_blink = true;

    static std::string config_file_path();
    static AppConfig load();
    void save() const;
};

} // namespace phoshterm
