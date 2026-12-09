cmake_minimum_required(VERSION 3.27)

project(goldengate
    DESCRIPTION "macOS Golden Gate 27 native Hyprland shell plugin"
    VERSION 1.0.0
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(deps REQUIRED IMPORTED_TARGET
    hyprland
    libdrm
    libinput
    libudev
    pixman-1
    wayland-server
    xkbcommon
    pangocairo
    cairo
    librsvg-2.0
    libpng
    libjpeg
    pam
    glesv2
    egl
    libsystemd
)

add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/liquid_glass_shader.hpp
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/gen_shader.py ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_glass.frag ${CMAKE_CURRENT_BINARY_DIR}/liquid_glass_shader.hpp
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/gen_shader.py
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_glass.frag
    COMMENT "Generating GLES 3.0 header from untouched liquid_glass.frag"
)

add_library(goldengate SHARED
    src/main.cpp
    src/LiquidGlassEngine.cpp
    src/CairoTex.cpp
    src/SystemState.cpp
    src/ShellOverlay.cpp
    src/SettingsPanel.cpp
    src/NotifDaemon.cpp
    src/AppMenuDaemon.cpp
    src/NotifPanel.cpp
    src/DesktopWidgets.cpp
    src/WindowDeco.cpp
    src/WindowGlassDeco.cpp
    src/LockScreen.cpp
    src/PowerMenu.cpp
    src/CaptureOverlay.cpp
    src/OsdOverlay.cpp
    src/MainLoopDispatch.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/liquid_glass_shader.hpp
)

target_include_directories(goldengate PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_compile_options(goldengate PRIVATE
    $<$<CXX_COMPILER_ID:GNU>:-fno-gnu-unique>
)

target_link_libraries(goldengate PRIVATE
    rt
    pthread
    PkgConfig::deps
)

add_library(goldengate-xrecord SHARED
    src/xrecord_shim.c
)
set_target_properties(goldengate-xrecord PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_include_directories(goldengate-xrecord PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(goldengate-xrecord PRIVATE dl pthread)
