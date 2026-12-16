# Phosh Terminal

一个用 C++20 + GTK4 + libadwaita + VTE4 编写的轻量级终端，专为 **Ubuntu + Phosh (Wayland)** 优化，体验贴近 **iTerm2**。

## 核心功能

- **多标签页 (Tabs)**：基于 `AdwTabView` + `AdwTabBar` + `AdwTabOverview`，支持新建标签页、拖拽重排、标签总览视图（适配 Phosh 触控）。
- **iTerm2 风格分屏 (Split Panes)**：
  - **上下分屏**（`Ctrl+Shift+D` 或顶栏按钮）
  - **左右分屏**（`Ctrl+Shift+E` 或顶栏按钮）
  - 支持无限嵌套分屏（如上下分屏后下半区再左右分屏）
  - 拖拽宽分割条调整大小（适配触控和鼠标）
  - 聚焦面板高亮边框，支持方向键/快捷键切换面板
  - 单面板全屏放大/还原（Zoom：`Ctrl+Shift+Z`）与一键均分尺寸（`Ctrl+Shift+B`）
- **自动继承工作目录 (CWD)**：新建标签或分屏自动进入当前终端所在目录。
- **Phosh 触控扩展键栏**：可一键展开/收起底部触控快捷键栏（`Esc`, `Tab`, 粘滞 `Ctrl`/`Alt`, 方向键, `Home/End/PgUp/PgDn`, `Ctrl+C`, `Ctrl+D`, `|`, `/`, `~`, `-`），且不会抢占终端焦点或收起屏幕键盘。
- **终端搜索**：`Ctrl+Shift+F` 在回滚缓冲中搜索文本（支持大小写敏感切换）。
- **内置 7 套配色主题**：Pure White (纯白)、Solarized Light、Tokyo Night、Catppuccin Mocha、Dracula、One Dark、Solarized Dark（浅色主题自动联动浅色标题栏/标签栏/分屏线），配置自动保存到 `~/.config/phosh-terminal/config.ini`。

## 快捷键一览

| 功能 | 快捷键 |
| --- | --- |
| 新建标签页 (New Tab) | `Ctrl+Shift+T` |
| 新建窗口 (New Window) | `Ctrl+Shift+N` |
| **上下分屏 (Split Up/Down)** | `Ctrl+Shift+D` |
| **左右分屏 (Split Left/Right)** | `Ctrl+Shift+E` 或 `Ctrl+Alt+D` |
| 关闭当前分屏 / 标签页 | `Ctrl+Shift+W` |
| 放大/还原当前分屏 (Zoom) | `Ctrl+Shift+Z` |
| 均分所有分屏尺寸 | `Ctrl+Shift+B` |
| 在分屏间切换焦点 | `Alt+方向键` 或 `Ctrl+Shift+方向键` |
| 循环切换分屏 | `Ctrl+]` / `Ctrl+[` |
| 切换标签页 | `Ctrl+PageUp/PageDown`、`Ctrl+Tab`、`Alt+1..9` |
| 复制 / 粘贴 | `Ctrl+Shift+C` / `Ctrl+Shift+V` |
| 搜索终端内容 | `Ctrl+Shift+F` |
| 放大 / 缩小 / 重置字体 | `Ctrl++` / `Ctrl+-` / `Ctrl+0`、双指捏合、`Ctrl+滚轮` 或右上角菜单 `[ - ] 11 pt [ + ]` |
| 切换触控扩展键栏 | `Ctrl+Shift+K` |
| 面板右键菜单 | 鼠标右键 或 触屏长按 |

## 编译与安装

```bash
# 依赖（Ubuntu 24.04 / 26.04）
sudo apt install build-essential cmake pkg-config libgtk-4-dev libadwaita-1-dev libvte-2.91-gtk4-dev

# 编译
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# 安装到本机（包含 Phosh 应用启动图标）
sudo cmake --install build --prefix /usr/local
```

## 运行

直接从 Phosh 应用列表点击 **Phosh 终端**，或在命令行运行：

```bash
phosh-terminal
phosh-terminal -d /path/to/dir
phosh-terminal -e htop
```
