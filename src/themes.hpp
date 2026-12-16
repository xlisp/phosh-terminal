#pragma once

#include <array>
#include <string>
#include <vector>

namespace phoshterm {

struct ColorTheme {
    std::string id;
    std::string name;
    bool is_light;
    std::string background;
    std::string foreground;
    std::string cursor;
    std::string accent;
    std::array<std::string, 16> palette;
};

inline const std::vector<ColorTheme>& get_builtin_themes() {
    static const std::vector<ColorTheme> themes = {
        {
            "white",
            "Pure White (纯白)",
            true,
            "#ffffff",
            "#1f2328",
            "#0969da",
            "#0969da",
            {
                "#24292f", "#cf222e", "#116329", "#9a6700",
                "#0969da", "#8250df", "#1b7c83", "#6e7781",
                "#57606a", "#a40e26", "#1a7f37", "#7d4e00",
                "#218bff", "#a475f9", "#3192aa", "#8c959f"
            }
        },
        {
            "solarized-light",
            "Solarized Light",
            true,
            "#fdf6e3",
            "#586e75",
            "#586e75",
            "#268bd2",
            {
                "#073642", "#dc322f", "#859900", "#b58900",
                "#268bd2", "#d33682", "#2aa198", "#eee8d5",
                "#002b36", "#cb4b16", "#586e75", "#657b83",
                "#839496", "#6c71c4", "#93a1a1", "#fdf6e3"
            }
        },
        {
            "tokyo-night",
            "Tokyo Night",
            false,
            "#1a1b26",
            "#c0caf5",
            "#c0caf5",
            "#7aa2f7",
            {
                "#15161e", "#f7768e", "#9ece6a", "#e0af68",
                "#7aa2f7", "#bb9af7", "#7dcfff", "#a9b1d6",
                "#414868", "#f7768e", "#9ece6a", "#e0af68",
                "#7aa2f7", "#bb9af7", "#7dcfff", "#c0caf5"
            }
        },
        {
            "catppuccin-mocha",
            "Catppuccin Mocha",
            false,
            "#1e1e2e",
            "#cdd6f4",
            "#f5e0dc",
            "#89b4fa",
            {
                "#45475a", "#f38ba8", "#a6e3a1", "#f9e2af",
                "#89b4fa", "#f5c2e7", "#94e2d5", "#bac2de",
                "#585b70", "#f38ba8", "#a6e3a1", "#f9e2af",
                "#89b4fa", "#f5c2e7", "#94e2d5", "#a6adc8"
            }
        },
        {
            "dracula",
            "Dracula",
            false,
            "#282a36",
            "#f8f8f2",
            "#f8f8f2",
            "#bd93f9",
            {
                "#21222c", "#ff5555", "#50fa7b", "#f1fa8c",
                "#bd93f9", "#ff79c6", "#8be9fd", "#f8f8f2",
                "#6272a4", "#ff6e6e", "#69ff94", "#ffffa5",
                "#d6acff", "#ff92df", "#a4ffff", "#ffffff"
            }
        },
        {
            "one-dark",
            "One Dark",
            false,
            "#282c34",
            "#abb2bf",
            "#528bff",
            "#61afef",
            {
                "#282c34", "#e06c75", "#98c379", "#e5c07b",
                "#61afef", "#c678dd", "#56b6c2", "#abb2bf",
                "#5c6370", "#e06c75", "#98c379", "#e5c07b",
                "#61afef", "#c678dd", "#56b6c2", "#ffffff"
            }
        },
        {
            "solarized-dark",
            "Solarized Dark",
            false,
            "#002b36",
            "#839496",
            "#93a1a1",
            "#268bd2",
            {
                "#073642", "#dc322f", "#859900", "#b58900",
                "#268bd2", "#d33682", "#2aa198", "#eee8d5",
                "#002b36", "#cb4b16", "#586e75", "#657b83",
                "#839496", "#6c71c4", "#93a1a1", "#fdf6e3"
            }
        }
    };
    return themes;
}

inline const ColorTheme& find_theme(const std::string& id) {
    const auto& themes = get_builtin_themes();
    for (const auto& t : themes) {
        if (t.id == id) {
            return t;
        }
    }
    return themes.front();
}

} // namespace phoshterm
