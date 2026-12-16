cmake_minimum_required(VERSION 3.20)
project(phosh-terminal VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
pkg_check_modules(ADWAITA REQUIRED IMPORTED_TARGET libadwaita-1)
pkg_check_modules(VTE4 REQUIRED IMPORTED_TARGET vte-2.91-gtk4)

add_executable(phosh-terminal
    src/main.cpp
    src/config.cpp
    src/terminal_pane.cpp
    src/split_container.cpp
    src/terminal_window.cpp
)

target_include_directories(phosh-terminal PRIVATE src)

target_link_libraries(phosh-terminal PRIVATE
    PkgConfig::GTK4
    PkgConfig::ADWAITA
    PkgConfig::VTE4
)

target_compile_options(phosh-terminal PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Wno-unused-parameter
)

install(TARGETS phosh-terminal RUNTIME DESTINATION bin)
install(FILES data/phosh-terminal.desktop DESTINATION share/applications)
install(FILES data/phosh-terminal.svg DESTINATION share/icons/hicolor/scalable/apps)
