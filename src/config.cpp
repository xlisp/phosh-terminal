#include "config.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace phoshterm {

namespace {

std::string trim(const std::string& s) {
    const auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    const auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

bool parse_bool(const std::string& val, bool fallback) {
    if (val == "true" || val == "1" || val == "yes") return true;
    if (val == "false" || val == "0" || val == "no") return false;
    return fallback;
}

} // namespace

std::string AppConfig::config_file_path() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0] != '\0') {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        base = (home && home[0] != '\0') ? std::filesystem::path(home) / ".config"
                                         : std::filesystem::path("/tmp");
    }
    return (base / "phosh-terminal" / "config.ini").string();
}

AppConfig AppConfig::load() {
    AppConfig cfg;
    std::ifstream in(config_file_path());
    if (!in.is_open()) {
        return cfg;
    }

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') {
            continue;
        }
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        try {
            if (key == "font_family" && !val.empty()) {
                cfg.font_family = val;
            } else if (key == "font_size") {
                cfg.font_size = std::clamp(std::stoi(val), 6, 36);
            } else if (key == "theme_id" && !val.empty()) {
                cfg.theme_id = val;
            } else if (key == "scrollback_lines") {
                cfg.scrollback_lines = std::clamp(std::stol(val), 100L, 1000000L);
            } else if (key == "show_extra_keys") {
                cfg.show_extra_keys = parse_bool(val, cfg.show_extra_keys);
            } else if (key == "audible_bell") {
                cfg.audible_bell = parse_bool(val, cfg.audible_bell);
            } else if (key == "cursor_blink") {
                cfg.cursor_blink = parse_bool(val, cfg.cursor_blink);
            }
        } catch (...) {
            // Ignore malformed numeric entries
        }
    }

    return cfg;
}

void AppConfig::save() const {
    const std::filesystem::path path(config_file_path());
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) return;

    out << "# Phosh Terminal configuration\n";
    out << "font_family=" << font_family << "\n";
    out << "font_size=" << font_size << "\n";
    out << "theme_id=" << theme_id << "\n";
    out << "scrollback_lines=" << scrollback_lines << "\n";
    out << "show_extra_keys=" << (show_extra_keys ? "true" : "false") << "\n";
    out << "audible_bell=" << (audible_bell ? "true" : "false") << "\n";
    out << "cursor_blink=" << (cursor_blink ? "true" : "false") << "\n";
}

} // namespace phoshterm
