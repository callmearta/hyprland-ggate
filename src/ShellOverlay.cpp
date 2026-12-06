#include "ShellOverlay.hpp"

CShellOverlay g_shellOverlay;
#include "LiquidGlassEngine.hpp"
#include "CairoTex.hpp"
#include "SystemState.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowBackend.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;

std::vector<UP<IPassElement>> CShellPassElement::draw(Render::CRenderContext& ctx) {
    if (auto mon = ctx.m_data.pMonitor.lock()) {
        g_shellOverlay.render(ctx, mon);
    }
    return {};
}

static float damp(float cur, float target, float speed, float dt) {
    return cur + (target - cur) * (1.0f - std::exp(-speed * dt));
}

static float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

static std::string resolveIcon(const std::string& name, const std::string& sysFallback = "") {
    const std::string local = CSystemState::homeDir() + "/.local/share/hyprland-ggate/icons/" + name;
    std::error_code ec;
    if (std::filesystem::exists(local, ec)) return local;
    if (!sysFallback.empty() && std::filesystem::exists(sysFallback, ec)) return sysFallback;
    return local;
}

static bool cmdInPath(const char* bin) {
    const char* p = std::getenv("PATH");
    if (!p) return false;
    std::string pathStr(p);
    size_t start = 0;
    std::error_code ec;
    while (start <= pathStr.size()) {
        size_t end = pathStr.find(':', start);
        std::string dir = (end == std::string::npos) ? pathStr.substr(start) : pathStr.substr(start, end - start);
        if (!dir.empty() && std::filesystem::exists(dir + "/" + bin, ec)) return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
}

static SGLTex loadAppIcon(const std::string& path, int size) {
    if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".svg") == 0) {
        return g_texCache.getSvgColor(path, size);
    }
    return g_texCache.getPng(path, size);
}

void CShellOverlay::init() {
    setenv("ELECTRON_OZONE_PLATFORM_HINT", "auto", 1);
    setenv("QT_QPA_PLATFORM", "wayland;xcb", 1);
    setenv("GDK_BACKEND", "wayland,x11", 1);
    setenv("NO_AT_BRIDGE", "1", 1);
    setenv("GTK_A11Y", "none", 1);
    setenv("GTK_USE_PORTAL", "0", 1);
    setenv("__GL_THREADED_OPTIMIZATIONS", "1", 1);
    unsetenv("GTK_MODULES");

    m_cfg.load();
    m_notifs.setOptions(m_cfg.notifDnd, m_cfg.notifSound);
    m_notifs.start();
    m_appMenu.start();
    const std::string h = CSystemState::homeDir();
    std::ifstream df(h + "/.config/goldengate/dock.conf");
    if (df.is_open()) {
        std::string line;
        while (std::getline(df, line)) {
            if (line.empty() || line[0] == '#') continue;
            size_t p1 = line.find('|'), p2 = (p1 == std::string::npos) ? std::string::npos : line.find('|', p1 + 1);
            size_t p3 = (p2 == std::string::npos) ? std::string::npos : line.find('|', p2 + 1);
            if (p1 != std::string::npos && p2 != std::string::npos && p3 != std::string::npos) {
                m_pinned.push_back({line.substr(0, p1), line.substr(p1 + 1, p2 - p1 - 1),
                                    line.substr(p2 + 1, p3 - p2 - 1), line.substr(p3 + 1)});
            }
        }
    }
    if (m_pinned.empty()) {
        auto addIf = [&](const char* bin, const char* name, const std::string& icon, const char* cls, const char* cmd) {
            if (cmdInPath(bin)) m_pinned.push_back({name, icon, cls, cmd});
        };
        addIf("firefox", "Firefox", resolveIcon("firefox.svg", "/usr/share/icons/hicolor/scalable/apps/firefox.svg"), "firefox", "firefox");
        addIf("google-chrome-stable", "Google Chrome", resolveIcon("google-chrome.svg", "/usr/share/icons/hicolor/256x256/apps/google-chrome.png"), "google-chrome", "google-chrome-stable");
        addIf("chromium", "Chromium", resolveIcon("chromium.svg", "/usr/share/icons/hicolor/256x256/apps/chromium.png"), "chromium", "chromium");
        addIf("ghostty", "Ghostty", resolveIcon("com.mitchellh.ghostty.svg", "/usr/share/icons/hicolor/scalable/apps/com.mitchellh.ghostty.svg"), "ghostty", "ghostty");
        addIf("kitty", "Kitty", resolveIcon("kitty.svg", "/usr/share/icons/hicolor/scalable/apps/kitty.svg"), "kitty", "kitty");
        addIf("alacritty", "Alacritty", resolveIcon("Alacritty.svg", "/usr/share/icons/hicolor/scalable/apps/Alacritty.svg"), "alacritty", "alacritty");
        addIf("nautilus", "Files", resolveIcon("org.gnome.Nautilus.svg"), "nautilus", "nautilus");
        addIf("thunar", "Files", resolveIcon("org.gnome.Nautilus.svg"), "thunar", "thunar");
        addIf("code", "VS Code", resolveIcon("vscode.svg", "/usr/share/icons/hicolor/scalable/apps/visual-studio-code.svg"), "code", "code");
    }
    m_iconScale.assign(32, 1.0f);
    m_iconBounce.assign(32, SDockBounce{});
    m_dotWidth.assign(32, 0.0f);
    m_iconOffX.assign(32, 0.0f);
    m_hideTimer = makeShared<CEventLoopTimer>(std::nullopt, [](SP<CEventLoopTimer>, void*) {
        if (auto m = Desktop::focusState()->monitor()) g_pHyprRenderer->damageMonitor(m);
    }, nullptr);
    if (g_pEventLoopManager) g_pEventLoopManager->addTimer(m_hideTimer);

    std::vector<std::pair<std::string, int>> preItems;
    for (const auto& item : m_pinned) {
        if (!item.iconPath.empty()) preItems.emplace_back(item.iconPath, 88);
    }
    g_texCache.preloadIconsAsync(preItems);
}

void CShellOverlay::destroy() {
    m_appMenu.stop();
    m_notifs.stop();
    if (m_hideTimer) {
        m_hideTimer->cancel();
        if (g_pEventLoopManager) g_pEventLoopManager->removeTimer(m_hideTimer);
        m_hideTimer.reset();
    }
    m_barHits.clear();
    m_dockHits.clear();
    m_ccHits.clear();
    m_menuHits.clear();
    m_barFsBg.clear();
}

void CShellOverlay::closePopups() {
    m_controlCenterOpen = false;
    m_ccExpanded.clear();
    m_appleMenuOpen = false;
    m_notifPanel.close();
    m_activeAppMenu.clear();
    m_hoveredSubIdx = -1;
    m_submenuHits.clear();
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::toggleControlCenter() {
    bool next = !m_controlCenterOpen;
    closePopups();
    m_controlCenterOpen = next;
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::toggleAppleMenu() {
    bool next = !m_appleMenuOpen;
    closePopups();
    m_appleMenuOpen = next;
    m_menuPopupX = 14.0f;
    m_menuPopupY = 34.0f;
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::toggleSettings() {
    closePopups();
    m_settings.toggle();
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::toggleNotifPanel() {
    bool next = !m_notifPanel.isOpen();
    closePopups();
    if (next) m_notifPanel.open();
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::toggleWidgets() {
    m_cfg.showWidgets = !m_cfg.showWidgets;
    m_cfg.save();
}

void CShellOverlay::lockScreen() {
    closePopups();
    m_powerMenu.close();
    m_capture.close();
    m_settings.close();
    m_lockScreen.lock();
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::togglePowerMenu() {
    if (m_lockScreen.isLocked()) return;
    bool next = !m_powerMenu.isOpen();
    closePopups();
    if (next) m_powerMenu.open();
    else m_powerMenu.close();
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::openCapture(ECaptureStartMode mode) {
    if (m_lockScreen.isLocked()) return;
    if (m_capture.isOpen() && mode == ECaptureStartMode::Default) {
        m_capture.close();
        m_lastAnimTime = std::chrono::steady_clock::now();
        return;
    }
    closePopups();
    m_powerMenu.close();
    auto mon = Desktop::focusState()->monitor();
    int fbW = mon ? static_cast<int>(mon->m_pixelSize.x) : 1920;
    int fbH = mon ? static_cast<int>(mon->m_pixelSize.y) : 1080;
    float sc = mon ? mon->m_scale : 1.0f;
    std::string mn = mon ? mon->m_name : "";
    m_capture.open(mode, fbW, fbH, sc, mn);
    m_lastAnimTime = std::chrono::steady_clock::now();
}

void CShellOverlay::toggleRecord() {
    if (m_lockScreen.isLocked()) return;
    auto snap = g_sysState.snapshot();
    if (snap.isRecording) {
        CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-capture --stop-record");
        g_sysState.triggerPoll();
        return;
    }
    openCapture(ECaptureStartMode::Video);
}

std::vector<SDockApp> CShellOverlay::buildDockList() const {
    std::vector<SDockApp> list = m_pinned;

    // Append running unpinned apps
    const auto& wins = Desktop::windowState()->windows();
    std::vector<SDockApp> runningExtra;
    for (const auto& w : wins) {
        if (!validMapped(w)) continue;
        std::string cls = w->metadata().appID();
        std::string low = cls;
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (low.empty()) continue;

        bool isPinned = false;
        for (const auto& p : m_pinned) {
            if (!p.matchClass.empty() && low.find(p.matchClass) != std::string::npos) { isPinned = true; break; }
        }
        if (isPinned) continue;

        bool already = false;
        for (const auto& r : runningExtra) {
            if (r.matchClass == low) { already = true; break; }
        }
        if (!already) {
            runningExtra.push_back({CSystemState::cleanAppName(cls), CSystemState::resolveAppIconPath(cls), low, ""});
        }
    }

    if (!runningExtra.empty()) {
        list.push_back({"", "", "", "", true, false, false});
        for (auto& r : runningExtra) list.push_back(std::move(r));
    }

    list.push_back({"", "", "", "", true, false, false});
    list.push_back({"Downloads", resolveIcon("default-folder-download.svg", "/usr/share/icons/MacTahoe/status/16/default-folder-download.svg"), "", "nautilus ~/Downloads", false, false, true});
    list.push_back({"Trash", "", "", "nautilus trash:///", false, true, false});
    return list;
}

std::vector<SMenuItem> CShellOverlay::currentMenuItems() const {
    if (m_activeAppMenu == "dock") {
        return {
            {"New Window", m_dockContextCmd},
            {"Close Window", "hyprctl dispatch closewindow class:(?i).*" + m_dockContextClass + ".*"},
        };
    }
    if (m_appleMenuOpen) {
        return {
            {"About This System", "internal:about"},
            {"System Settings...", "internal:settings"},
            {"", "", true},
            {m_cfg.darkMode ? "Switch to Light Glass" : "Switch to Dark Glass", "internal:dark"},
            {"Mission Control", "hyprctl dispatch hyprexpo:expo toggle || hyprctl dispatch hymission:toggle"},
            {"Screenshot & Record...", "internal:capture"},
            {"", "", true},
            {"Sleep", "internal:power:suspend"},
            {"Restart...", "internal:power:reboot"},
            {"Shut Down...", "internal:power:shutdown"},
            {"", "", true},
            {"Lock Screen", "internal:lock"},
            {"Log Out...", "internal:power:logout"},
            {"", "", true},
            {"Reload GoldenGate", "ggate reload"},
            {"Switch to Serpantinum", "ggate off"},
        };
    }
    if (m_activeAppMenu == "file") {
        return {
            {"New Finder Window", "nautilus"},
            {"New Terminal", "ghostty"},
            {"", "", true},
            {"Close Window", "hyprctl dispatch killactive"},
        };
    }
    if (m_activeAppMenu == "edit") {
        return {
            {"Screenshot & Record...", "internal:capture"},
            {"Record Screen...", "internal:record"},
            {"Recordly Studio", "internal:recordly"},
            {"Color Picker", "internal:colorpicker"},
            {"", "", true},
            {"Clipboard", "vicinae toggle"},
        };
    }
    if (m_activeAppMenu == "view") {
        return {
            {m_cfg.darkMode ? "Light Appearance" : "Dark Appearance", "internal:dark"},
            {"Toggle Fullscreen", "hyprctl dispatch fullscreen 0"},
        };
    }
    if (m_activeAppMenu == "window") {
        return {
            {"Toggle Floating", "hyprctl dispatch togglefloating"},
            {"Minimize to Special", "hyprctl dispatch movetoworkspacesilent special:minimized"},
            {"Mission Control", "hyprctl dispatch hyprexpo:expo toggle || hyprctl dispatch hymission:toggle"},
        };
    }
    return {
        {"GoldenGate 27 on Hyprland", "ghostty -e sh -c 'hyprctl plugin list; read'"},
    };
}

namespace {

std::string sendKeyCmd(const std::string& wtypeArgs) {
    return "sh -c 'sleep 0.04; wtype " + wtypeArgs + "'";
}

SAppMenuEntry makeItem(const std::string& label, const std::string& shortcut, const std::string& cmd) {
    SAppMenuEntry e;
    e.label = label;
    e.shortcut = shortcut;
    e.shellCmd = cmd;
    e.enabled = !cmd.empty();
    return e;
}

SAppMenuEntry makeSep() {
    SAppMenuEntry e;
    e.isSep = true;
    return e;
}

SAppTopMenu makeWindowMenu() {
    return {0, "Window", {
        makeItem("Minimize", "", "hyprctl dispatch movetoworkspacesilent special:minimized"),
        makeItem("Zoom", "", "hyprctl dispatch fullscreen 1"),
        makeItem("Toggle Floating", "", "hyprctl dispatch togglefloating"),
        makeItem("Mission Control", "", "hyprctl dispatch hyprexpo:expo toggle || hyprctl dispatch hymission:toggle"),
        makeSep(),
        makeItem("Close Window", "", "hyprctl dispatch killactive"),
    }};
}

std::vector<SAppTopMenu> buildAppMenusForClass(const std::string& rawAppId) {
    std::string id = rawAppId;
    for (char& c : id) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    auto isAny = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) {
            if (id.find(k) != std::string::npos) return true;
        }
        return false;
    };

    if (isAny({"chrome", "chromium", "brave", "vivaldi", "firefox", "zen"})) {
        return {
            {0, "File", {
                makeItem("New Tab", "^T", sendKeyCmd("-M ctrl -k t -m ctrl")),
                makeItem("New Window", "^N", sendKeyCmd("-M ctrl -k n -m ctrl")),
                makeItem("New Private Window", "⇧^N", sendKeyCmd("-M ctrl -M shift -k n -m shift -m ctrl")),
                makeItem("Reopen Closed Tab", "⇧^T", sendKeyCmd("-M ctrl -M shift -k t -m shift -m ctrl")),
                makeSep(),
                makeItem("Close Tab", "^W", sendKeyCmd("-M ctrl -k w -m ctrl")),
                makeItem("Save Page...", "^S", sendKeyCmd("-M ctrl -k s -m ctrl")),
                makeItem("Print...", "^P", sendKeyCmd("-M ctrl -k p -m ctrl")),
            }},
            {0, "Edit", {
                makeItem("Undo", "^Z", sendKeyCmd("-M ctrl -k z -m ctrl")),
                makeItem("Redo", "⇧^Z", sendKeyCmd("-M ctrl -M shift -k z -m shift -m ctrl")),
                makeSep(),
                makeItem("Cut", "^X", sendKeyCmd("-M ctrl -k x -m ctrl")),
                makeItem("Copy", "^C", sendKeyCmd("-M ctrl -k c -m ctrl")),
                makeItem("Paste", "^V", sendKeyCmd("-M ctrl -k v -m ctrl")),
                makeItem("Select All", "^A", sendKeyCmd("-M ctrl -k a -m ctrl")),
                makeSep(),
                makeItem("Find in Page", "^F", sendKeyCmd("-M ctrl -k f -m ctrl")),
            }},
            {0, "View", {
                makeItem("Reload Page", "^R", sendKeyCmd("-M ctrl -k r -m ctrl")),
                makeItem("Hard Reload", "⇧^R", sendKeyCmd("-M ctrl -M shift -k r -m shift -m ctrl")),
                makeSep(),
                makeItem("Zoom In", "^+", sendKeyCmd("-M ctrl -k equal -m ctrl")),
                makeItem("Zoom Out", "^-", sendKeyCmd("-M ctrl -k minus -m ctrl")),
                makeItem("Actual Size", "^0", sendKeyCmd("-M ctrl -k 0 -m ctrl")),
                makeSep(),
                makeItem("Developer Tools", "⇧^I", sendKeyCmd("-M ctrl -M shift -k i -m shift -m ctrl")),
                makeItem("Toggle Fullscreen", "F11", "hyprctl dispatch fullscreen 0"),
            }},
            {0, "History", {
                makeItem("Back", "⌥←", sendKeyCmd("-M alt -k Left -m alt")),
                makeItem("Forward", "⌥→", sendKeyCmd("-M alt -k Right -m alt")),
                makeSep(),
                makeItem("Show Full History", "^H", sendKeyCmd("-M ctrl -k h -m ctrl")),
                makeItem("Downloads", "^J", sendKeyCmd("-M ctrl -k j -m ctrl")),
            }},
            {0, "Bookmarks", {
                makeItem("Bookmark This Tab", "^D", sendKeyCmd("-M ctrl -k d -m ctrl")),
                makeItem("Bookmark Manager", "⇧^O", sendKeyCmd("-M ctrl -M shift -k o -m shift -m ctrl")),
            }},
            makeWindowMenu(),
        };
    }

    if (isAny({"antigravity", "code", "cursor", "zed"})) {
        return {
            {0, "File", {
                makeItem("New File", "^N", sendKeyCmd("-M ctrl -k n -m ctrl")),
                makeItem("Open File...", "^O", sendKeyCmd("-M ctrl -k o -m ctrl")),
                makeSep(),
                makeItem("Save", "^S", sendKeyCmd("-M ctrl -k s -m ctrl")),
                makeItem("Save All", "^K S", sendKeyCmd("-M ctrl -k s -m ctrl")),
                makeSep(),
                makeItem("Close Editor", "^W", sendKeyCmd("-M ctrl -k w -m ctrl")),
                makeItem("Close Window", "", "hyprctl dispatch killactive"),
            }},
            {0, "Edit", {
                makeItem("Undo", "^Z", sendKeyCmd("-M ctrl -k z -m ctrl")),
                makeItem("Redo", "⇧^Z", sendKeyCmd("-M ctrl -M shift -k z -m shift -m ctrl")),
                makeSep(),
                makeItem("Cut", "^X", sendKeyCmd("-M ctrl -k x -m ctrl")),
                makeItem("Copy", "^C", sendKeyCmd("-M ctrl -k c -m ctrl")),
                makeItem("Paste", "^V", sendKeyCmd("-M ctrl -k v -m ctrl")),
                makeSep(),
                makeItem("Find", "^F", sendKeyCmd("-M ctrl -k f -m ctrl")),
                makeItem("Replace", "^H", sendKeyCmd("-M ctrl -k h -m ctrl")),
            }},
            {0, "Selection", {
                makeItem("Select All", "^A", sendKeyCmd("-M ctrl -k a -m ctrl")),
                makeItem("Add Next Occurrence", "^D", sendKeyCmd("-M ctrl -k d -m ctrl")),
                makeItem("Move Line Up", "⌥↑", sendKeyCmd("-M alt -k Up -m alt")),
                makeItem("Move Line Down", "⌥↓", sendKeyCmd("-M alt -k Down -m alt")),
            }},
            {0, "View", {
                makeItem("Command Palette...", "⇧^P", sendKeyCmd("-M ctrl -M shift -k p -m shift -m ctrl")),
                makeSep(),
                makeItem("Explorer", "⇧^E", sendKeyCmd("-M ctrl -M shift -k e -m shift -m ctrl")),
                makeItem("Search", "⇧^F", sendKeyCmd("-M ctrl -M shift -k f -m shift -m ctrl")),
                makeItem("Source Control", "⇧^G", sendKeyCmd("-M ctrl -M shift -k g -m shift -m ctrl")),
                makeSep(),
                makeItem("Toggle Sidebar", "^B", sendKeyCmd("-M ctrl -k b -m ctrl")),
                makeItem("Toggle Terminal", "^`", sendKeyCmd("-M ctrl -k grave -m ctrl")),
                makeItem("Zoom In", "^+", sendKeyCmd("-M ctrl -k equal -m ctrl")),
                makeItem("Zoom Out", "^-", sendKeyCmd("-M ctrl -k minus -m ctrl")),
            }},
            {0, "Go", {
                makeItem("Quick Open", "^P", sendKeyCmd("-M ctrl -k p -m ctrl")),
                makeItem("Go to Symbol", "⇧^O", sendKeyCmd("-M ctrl -M shift -k o -m shift -m ctrl")),
                makeItem("Go to Line", "^G", sendKeyCmd("-M ctrl -k g -m ctrl")),
                makeSep(),
                makeItem("Back", "⌥←", sendKeyCmd("-M alt -k Left -m alt")),
                makeItem("Forward", "⌥→", sendKeyCmd("-M alt -k Right -m alt")),
            }},
            {0, "Terminal", {
                makeItem("New Terminal", "⇧^`", sendKeyCmd("-M ctrl -M shift -k grave -m shift -m ctrl")),
                makeItem("Toggle Terminal", "^`", sendKeyCmd("-M ctrl -k grave -m ctrl")),
            }},
            makeWindowMenu(),
        };
    }

    if (isAny({"telegram"})) {
        return {
            {0, "File", {
                makeItem("Search", "^F", sendKeyCmd("-M ctrl -k f -m ctrl")),
                makeItem("Lock Telegram", "^L", sendKeyCmd("-M ctrl -k l -m ctrl")),
                makeSep(),
                makeItem("Close Window", "", "hyprctl dispatch killactive"),
            }},
            {0, "Edit", {
                makeItem("Undo", "^Z", sendKeyCmd("-M ctrl -k z -m ctrl")),
                makeItem("Cut", "^X", sendKeyCmd("-M ctrl -k x -m ctrl")),
                makeItem("Copy", "^C", sendKeyCmd("-M ctrl -k c -m ctrl")),
                makeItem("Paste", "^V", sendKeyCmd("-M ctrl -k v -m ctrl")),
                makeItem("Select All", "^A", sendKeyCmd("-M ctrl -k a -m ctrl")),
            }},
            {0, "Chat", {
                makeItem("Next Chat", "^Tab", sendKeyCmd("-M ctrl -k Tab -m ctrl")),
                makeItem("Previous Chat", "⇧^Tab", sendKeyCmd("-M ctrl -M shift -k Tab -m shift -m ctrl")),
                makeItem("Jump to Bottom", "Esc", sendKeyCmd("-k Escape")),
            }},
            {0, "View", {
                makeItem("Zoom In", "^+", sendKeyCmd("-M ctrl -k equal -m ctrl")),
                makeItem("Zoom Out", "^-", sendKeyCmd("-M ctrl -k minus -m ctrl")),
                makeItem("Reset Zoom", "^0", sendKeyCmd("-M ctrl -k 0 -m ctrl")),
                makeItem("Toggle Fullscreen", "", "hyprctl dispatch fullscreen 0"),
            }},
            makeWindowMenu(),
        };
    }

    if (id.empty() || isAny({"nautilus", "dolphin", "thunar"})) {
        return {
            {0, "File", {
                makeItem("New Finder Window", "", "nautilus"),
                makeItem("New Tab", "^T", sendKeyCmd("-M ctrl -k t -m ctrl")),
                makeItem("New Folder", "⇧^N", sendKeyCmd("-M ctrl -M shift -k n -m shift -m ctrl")),
                makeSep(),
                makeItem("Properties", "⌥⏎", sendKeyCmd("-M alt -k Return -m alt")),
                makeItem("Close Window", "", "hyprctl dispatch killactive"),
            }},
            {0, "Edit", {
                makeItem("Undo", "^Z", sendKeyCmd("-M ctrl -k z -m ctrl")),
                makeItem("Cut", "^X", sendKeyCmd("-M ctrl -k x -m ctrl")),
                makeItem("Copy", "^C", sendKeyCmd("-M ctrl -k c -m ctrl")),
                makeItem("Paste", "^V", sendKeyCmd("-M ctrl -k v -m ctrl")),
                makeItem("Rename", "F2", sendKeyCmd("-k F2")),
                makeItem("Move to Trash", "Del", sendKeyCmd("-k Delete")),
                makeItem("Select All", "^A", sendKeyCmd("-M ctrl -k a -m ctrl")),
            }},
            {0, "View", {
                makeItem("Show Hidden Files", "^H", sendKeyCmd("-M ctrl -k h -m ctrl")),
                makeItem("Reload", "F5", sendKeyCmd("-k F5")),
                makeSep(),
                makeItem("Zoom In", "^+", sendKeyCmd("-M ctrl -k equal -m ctrl")),
                makeItem("Zoom Out", "^-", sendKeyCmd("-M ctrl -k minus -m ctrl")),
            }},
            {0, "Go", {
                makeItem("Back", "⌥←", sendKeyCmd("-M alt -k Left -m alt")),
                makeItem("Forward", "⌥→", sendKeyCmd("-M alt -k Right -m alt")),
                makeItem("Parent Folder", "⌥↑", sendKeyCmd("-M alt -k Up -m alt")),
                makeItem("Home", "⌥Home", sendKeyCmd("-M alt -k Home -m alt")),
                makeItem("Location Bar", "^L", sendKeyCmd("-M ctrl -k l -m ctrl")),
            }},
            makeWindowMenu(),
        };
    }

    if (isAny({"ghostty", "kitty", "alacritty", "foot", "wezterm"})) {
        return {
            {0, "Shell", {
                makeItem("New Window", "⇧^N", sendKeyCmd("-M ctrl -M shift -k n -m shift -m ctrl")),
                makeItem("New Tab", "⇧^T", sendKeyCmd("-M ctrl -M shift -k t -m shift -m ctrl")),
                makeSep(),
                makeItem("Close Tab/Pane", "⇧^W", sendKeyCmd("-M ctrl -M shift -k w -m shift -m ctrl")),
                makeItem("Close Window", "", "hyprctl dispatch killactive"),
            }},
            {0, "Edit", {
                makeItem("Copy", "⇧^C", sendKeyCmd("-M ctrl -M shift -k c -m shift -m ctrl")),
                makeItem("Paste", "⇧^V", sendKeyCmd("-M ctrl -M shift -k v -m shift -m ctrl")),
                makeSep(),
                makeItem("Clear", "^L", sendKeyCmd("-M ctrl -k l -m ctrl")),
                makeItem("Find", "⇧^F", sendKeyCmd("-M ctrl -M shift -k f -m shift -m ctrl")),
            }},
            {0, "View", {
                makeItem("Increase Font", "^+", sendKeyCmd("-M ctrl -k equal -m ctrl")),
                makeItem("Decrease Font", "^-", sendKeyCmd("-M ctrl -k minus -m ctrl")),
                makeItem("Reset Font", "^0", sendKeyCmd("-M ctrl -k 0 -m ctrl")),
                makeItem("Toggle Fullscreen", "", "hyprctl dispatch fullscreen 0"),
            }},
            makeWindowMenu(),
        };
    }

    return {
        {0, "File", {
            makeItem("New", "^N", sendKeyCmd("-M ctrl -k n -m ctrl")),
            makeItem("Open...", "^O", sendKeyCmd("-M ctrl -k o -m ctrl")),
            makeItem("Save", "^S", sendKeyCmd("-M ctrl -k s -m ctrl")),
            makeItem("Print...", "^P", sendKeyCmd("-M ctrl -k p -m ctrl")),
            makeSep(),
            makeItem("Close Window", "", "hyprctl dispatch killactive"),
        }},
        {0, "Edit", {
            makeItem("Undo", "^Z", sendKeyCmd("-M ctrl -k z -m ctrl")),
            makeItem("Redo", "⇧^Z", sendKeyCmd("-M ctrl -M shift -k z -m shift -m ctrl")),
            makeSep(),
            makeItem("Cut", "^X", sendKeyCmd("-M ctrl -k x -m ctrl")),
            makeItem("Copy", "^C", sendKeyCmd("-M ctrl -k c -m ctrl")),
            makeItem("Paste", "^V", sendKeyCmd("-M ctrl -k v -m ctrl")),
            makeItem("Select All", "^A", sendKeyCmd("-M ctrl -k a -m ctrl")),
            makeItem("Find", "^F", sendKeyCmd("-M ctrl -k f -m ctrl")),
        }},
        {0, "View", {
            makeItem("Zoom In", "^+", sendKeyCmd("-M ctrl -k equal -m ctrl")),
            makeItem("Zoom Out", "^-", sendKeyCmd("-M ctrl -k minus -m ctrl")),
            makeItem("Actual Size", "^0", sendKeyCmd("-M ctrl -k 0 -m ctrl")),
            makeSep(),
            makeItem("Toggle Fullscreen", "", "hyprctl dispatch fullscreen 0"),
            makeItem("Toggle Appearance", "", "internal:dark"),
        }},
        makeWindowMenu(),
        {0, "Help", {
            makeItem("GoldenGate 27 Settings", "", "internal:settings"),
        }},
    };
}

} // namespace

static bool workspaceHasFullscreen(PHLMONITOR pMonitor) {
    if (!pMonitor) return false;
    auto checkWs = [&](const PHLWORKSPACE& ws) -> bool {
        if (!ws) return false;
        if (Fullscreen::controller() && Fullscreen::controller()->hasFullscreen(ws))
            return true;
        const double monW = pMonitor->m_size.x;
        const double monH = pMonitor->m_size.y;
        for (const auto& w : Desktop::windowState()->windows()) {
            if (!validMapped(w) || w->m_workspace != ws) continue;
            if (!w->isFloating()) return true;
            const CBox box = w->getWindowMainSurfaceBox();
            if (monW > 0.0 && monH > 0.0 && box.w >= monW * 0.90 && box.h >= monH * 0.85)
                return true;
        }
        return false;
    };
    return checkWs(pMonitor->m_activeSpecialWorkspace) || checkWs(pMonitor->m_activeWorkspace);
}

float CShellOverlay::barFsBgFor(PHLMONITOR pMonitor) const {
    if (!pMonitor) return 0.0f;
    auto it = m_barFsBg.find(static_cast<int64_t>(pMonitor->m_id));
    return (it != m_barFsBg.end()) ? it->second : 0.0f;
}

void CShellOverlay::tickAnimations(PHLMONITOR pMonitor) {
    if (!pMonitor) return;
    auto now = std::chrono::steady_clock::now();
    if (!m_animInitialized) {
        m_lastAnimTime = now;
        m_lastBarHoverTime = now;
        m_lastDockHoverTime = now;
        m_animInitialized = true;
    }
    float dt = std::chrono::duration<float>(now - m_lastAnimTime).count();
    m_lastAnimTime = now;
    const bool prevAnim = isAnimating();
    dt = prevAnim ? std::clamp(dt, 0.001f, 0.05f) : std::min(std::max(dt, 0.001f), 0.006f);
    m_lastDt = dt;

    // Check if active workspace has any mapped windows
    bool hasWindows = false;
    if (pMonitor->m_activeWorkspace) {
        for (const auto& w : Desktop::windowState()->windows()) {
            if (validMapped(w) && w->m_workspace == pMonitor->m_activeWorkspace) {
                hasWindows = true;
                break;
            }
        }
    }

    m_hasWindows = hasWindows;
    if (auto fw = Desktop::focusState() ? Desktop::focusState()->window() : nullptr) {
        const pid_t fpid = fw->backend().pid();
        const auto cid = fw->backend().clientID();
        const uint32_t fx11 = (cid.type == Desktop::View::eBackendType::WINDOW_BACKEND_X11) ? static_cast<uint32_t>(cid.id) : 0;
        const std::string& fapp = fw->metadata().appID();
        if (fpid != m_lastFocusPid || fx11 != m_lastFocusX11 || fapp != m_lastFocusAppId) {
            m_lastFocusPid = fpid;
            m_lastFocusX11 = fx11;
            m_lastFocusAppId = fapp;
            m_appMenu.setFocusedWindow(fpid, fx11, fapp);
            if (m_activeAppMenu.rfind("appmenu:", 0) == 0) closePopups();
        }
    } else if (m_lastFocusPid != 0 || m_lastFocusX11 != 0 || !m_lastFocusAppId.empty()) {
        m_lastFocusPid = 0;
        m_lastFocusX11 = 0;
        m_lastFocusAppId.clear();
        m_appMenu.setFocusedWindow(0, 0, "");
        if (m_activeAppMenu.rfind("appmenu:", 0) == 0) closePopups();
    }
    if (m_dockVis <= 0.5f && m_pointerCursor) {
        g_pHyprRenderer->setCursorFromName("left_ptr", true);
        m_pointerCursor = false;
    }
    const float ly = static_cast<float>(m_mousePos.y - pMonitor->m_position.y);
    const float monH = static_cast<float>(pMonitor->m_size.y);
    const bool popupOpen = m_controlCenterOpen || m_appleMenuOpen || m_notifPanel.isOpen() || !m_activeAppMenu.empty();

    const bool barZone = (m_barVis < 0.3f) ? (ly >= 0.0f && ly <= 6.0f) : (ly >= 0.0f && ly <= 34.0f);
    const bool dockZone = (m_dockVis < 0.3f) ? (ly >= monH - 6.0f && ly <= monH) : (ly >= monH - 96.0f && ly <= monH);

    if (barZone || popupOpen) m_lastBarHoverTime = now;
    if (dockZone || m_activeAppMenu == "dock" || m_dockDragging) m_lastDockHoverTime = now;

    const auto barElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastBarHoverTime).count();
    const auto dockElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastDockHoverTime).count();
    const int delayMs = m_cfg.autohideDelayMs;
    const bool keepDockForSettings = m_settings.isOpen() && m_settings.activeTab() == 6;

    bool barTarget = !m_cfg.barAutohide || !hasWindows || popupOpen || barZone || barElapsed < delayMs;
    bool dockTarget = !m_cfg.dockAutohide || keepDockForSettings || !hasWindows || m_activeAppMenu == "dock" || dockZone || dockElapsed < delayMs;

    if (hasWindows && m_hideTimer) {
        int waitMs = 999999;
        if (m_cfg.barAutohide && m_barVis > 0.01f && !barZone && !popupOpen && barElapsed < delayMs) {
            waitMs = std::min(waitMs, static_cast<int>(delayMs - barElapsed + 4));
        }
        if (m_cfg.dockAutohide && !keepDockForSettings && m_dockVis > 0.01f && !dockZone && m_activeAppMenu != "dock" && dockElapsed < delayMs) {
            waitMs = std::min(waitMs, static_cast<int>(delayMs - dockElapsed + 4));
        }
        if (waitMs < 999999) {
            m_hideTimer->updateTimeout(std::chrono::milliseconds(std::max(5, waitMs)));
        }
    }

    m_settings.tick(dt);
    m_notifPanel.tick(dt);
    m_powerMenu.tick(dt);
    m_lockScreen.tick(dt);
    m_capture.tick(dt);
    m_notifs.setOptions(m_cfg.notifDnd, m_cfg.notifSound);
    m_toastsAnim = m_notifs.tickToasts(dt);

    const bool wsHasFullscreen = workspaceHasFullscreen(pMonitor);
    float& fsBg = m_barFsBg[static_cast<int64_t>(pMonitor->m_id)];
    const float prevFsBg = fsBg;
    fsBg = damp(fsBg, wsHasFullscreen ? 1.0f : 0.0f, 16.0f, dt);
    if (fsBg < 0.003f && !wsHasFullscreen) fsBg = 0.0f;
    if (fsBg > 0.997f && wsHasFullscreen) fsBg = 1.0f;

    float prevBar = m_barVis, prevDock = m_dockVis, prevCcT = m_ccAnimT, prevMenu = m_menuVis, prevTip = m_tipAlpha, prevWid = m_widgetsVis;
    m_barVis = damp(m_barVis, barTarget ? 1.0f : 0.0f, 16.0f, dt);
    m_dockVis = damp(m_dockVis, dockTarget ? 1.0f : 0.0f, 16.0f, dt);
    m_widgetsVis = damp(m_widgetsVis, (m_cfg.showWidgets && !m_hasWindows) ? 1.0f : 0.0f, 12.0f, dt);
    if (m_widgetsVis < 0.003f && (m_hasWindows || !m_cfg.showWidgets)) m_widgetsVis = 0.0f;
    if (m_widgetsVis > 0.997f && m_cfg.showWidgets && !m_hasWindows) m_widgetsVis = 1.0f;
    if (m_barVis < 0.003f && !barTarget) m_barVis = 0.0f;
    if (m_barVis > 0.997f && barTarget) m_barVis = 1.0f;
    if (m_dockVis < 0.003f && !dockTarget) m_dockVis = 0.0f;
    if (m_dockVis > 0.997f && dockTarget) m_dockVis = 1.0f;
    if (m_controlCenterOpen) m_ccAnimT = std::min(1.0f, m_ccAnimT + dt / 0.24f);
    else m_ccAnimT = std::max(0.0f, m_ccAnimT - dt / 0.15f);
    float prevExp = m_ccExpAnimT;
    if (!m_ccExpanded.empty() && m_controlCenterOpen) {
        m_ccLastExpanded = m_ccExpanded;
        m_ccExpAnimT = std::min(1.0f, m_ccExpAnimT + dt / 0.18f);
    } else {
        m_ccExpAnimT = std::max(0.0f, m_ccExpAnimT - dt / 0.14f);
        if (m_ccExpAnimT <= 0.005f) m_ccLastExpanded.clear();
    }
    m_menuVis = damp(m_menuVis, (m_appleMenuOpen || !m_activeAppMenu.empty()) ? 1.0f : 0.0f, 18.0f, dt);
    m_tipAlpha = damp(m_tipAlpha, (!m_dockDragging && m_hoveredDockIdx >= 0 && m_dockVis > 0.5f) ? 1.0f : 0.0f, 16.0f, dt);

    bool animating = (std::abs(m_barVis - prevBar) > 0.001f) ||
                     (std::abs(fsBg - prevFsBg) > 0.001f) ||
                     (std::abs(m_dockVis - prevDock) > 0.001f) ||
                     (std::abs(m_widgetsVis - prevWid) > 0.001f) ||
                     (std::abs(m_ccAnimT - prevCcT) > 0.0005f) ||
                     (std::abs(m_ccExpAnimT - prevExp) > 0.0005f) ||
                     (std::abs(m_menuVis - prevMenu) > 0.001f) ||
                     (std::abs(m_tipAlpha - prevTip) > 0.001f);

    for (size_t i = 0; i < m_iconBounce.size(); ++i) {
        auto& b = m_iconBounce[i];
        if (!b.active) continue;
        b.t += dt;
        if (b.launching) {
            constexpr float kHopDur = 0.690f;
            if (b.t >= kHopDur) {
                b.hopsDone++;
                bool mapped = false;
                if (!b.matchClass.empty()) {
                    for (const auto& w : Desktop::windowState()->windows()) {
                        if (!validMapped(w)) continue;
                        std::string cls = w->metadata().appID();
                        for (char& c : cls) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (cls.find(b.matchClass) != std::string::npos) { mapped = true; break; }
                    }
                }
                if (mapped || b.hopsDone >= b.maxHops) b.active = false;
                else b.t = 0.055f;
            }
        } else {
            if (b.t >= 0.26f) b.active = false;
        }
        if (b.active) animating = true;
    }

    if ((m_dockVis > 0.01f && m_dockHoverAmt > 0.01f) || m_dockDragging) animating = true;
    m_wasAnimating = animating;
}

void CShellOverlay::warmUpTextures(float scale) {
    if (m_warmedUp) return;
    m_warmedUp = true;

    const float tile = 52.0f * scale;
    for (const auto& item : m_pinned) {
        loadAppIcon(item.iconPath, static_cast<int>(tile * 1.6f));
    }
    g_texCache.getSvgColor(resolveIcon("default-folder-download.svg", "/usr/share/icons/MacTahoe/status/16/default-folder-download.svg"), static_cast<int>(tile * 1.6f));
    g_texCache.getSvgColor(resolveIcon("user-trash.svg", "/usr/share/icons/MacTahoe/status/16/user-trash.svg"), static_cast<int>(tile * 1.6f));
    g_texCache.getSvgColor(resolveIcon("user-trash-full.svg", "/usr/share/icons/MacTahoe/status/16/user-trash-full.svg"), static_cast<int>(tile * 1.6f));

    g_texCache.getSolidPill(16, 4, 2.f, 1.f, 1.f, 1.f, 0.94f);
    g_texCache.getSolidPill(38, 38, 19.f, 1.f, 1.f, 1.f, 1.f);
    g_texCache.getSolidPill(38, 38, 19.f, 0.3f, 0.3f, 0.35f, 0.3f);
    const float trW = 336.0f * scale - 28.f * scale;
    g_texCache.getSolidPill(static_cast<int>(trW), 6, 3.f, 0, 0, 0, 0.35f);
    g_texCache.getSolidPill(64, 6, 3.f, 1, 1, 1, 0.95f);
    g_texCache.getSolidPill(20, 16, 8.f, 1, 1, 1, 1.f);

    g_texCache.getSvgTinted(resolveIcon("network-wireless-connected.svg", "/usr/share/icons/MacTahoe/status/16/network-wireless-connected.svg"), 18, 18, 0.04f, 0.52f, 1.f, 1.f);
    g_texCache.getSvgTinted(resolveIcon("network-wireless-connected.svg", "/usr/share/icons/MacTahoe/status/16/network-wireless-connected.svg"), 18, 18, 1.f, 1.f, 1.f, 1.f);
    g_texCache.getSvgTinted(resolveIcon("bluetooth-active.svg", "/usr/share/icons/MacTahoe/status/16/bluetooth-active.svg"), 18, 18, 0.04f, 0.52f, 1.f, 1.f);
    g_texCache.getSvgTinted(resolveIcon("bluetooth-active.svg", "/usr/share/icons/MacTahoe/status/16/bluetooth-active.svg"), 18, 18, 1.f, 1.f, 1.f, 1.f);
    g_texCache.getSvgTinted(resolveIcon("media-skip-backward.svg", "/usr/share/icons/MacTahoe/status/16/media-skip-backward.svg"), 16, 16, 1, 1, 1, 0.95f);
    g_texCache.getSvgTinted(resolveIcon("media-playback-pause.svg", "/usr/share/icons/MacTahoe/status/16/media-playback-pause.svg"), 18, 18, 1, 1, 1, 0.98f);
    g_texCache.getSvgTinted(resolveIcon("media-playback-start.svg", "/usr/share/icons/MacTahoe/status/16/media-playback-start.svg"), 18, 18, 1, 1, 1, 0.98f);
    g_texCache.getSvgTinted(resolveIcon("media-skip-forward.svg", "/usr/share/icons/MacTahoe/status/16/media-skip-forward.svg"), 16, 16, 1, 1, 1, 0.95f);

    g_texCache.getAppearanceIcon(18);
    g_texCache.getMissionIcon(20);
    g_texCache.getCameraIcon(20);

    g_texCache.getText("Wi-Fi", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
    g_texCache.getText("Bluetooth", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
    g_texCache.getText("Appearance", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
    g_texCache.getText("Display", "SF Pro Text Bold 9", 1, 1, 1, 0.95f, false);
    g_texCache.getText("Sound", "SF Pro Text Bold 9", 1, 1, 1, 0.95f, false);
    g_texCache.getText("On", "SF Pro Text 8", 1, 1, 1, 0.72f, false);
    g_texCache.getText("Off", "SF Pro Text 8", 1, 1, 1, 0.72f, false);
    g_texCache.getText("Dark", "SF Pro Text 8", 1, 1, 1, 0.72f, false);
    g_texCache.getText("Light", "SF Pro Text 8", 1, 1, 1, 0.72f, false);
    auto snap = g_sysState.snapshot();
    g_texCache.getText(snap.wifiSsid, "SF Pro Text 8", 1, 1, 1, 0.72f, false);
    g_texCache.getText(snap.mediaTitle, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
    if (!snap.mediaArtist.empty()) g_texCache.getText(snap.mediaArtist, "SF Pro Text 8", 1, 1, 1, 0.7f, false);
}

bool CShellOverlay::isAnimating() const {
    return m_wasAnimating || m_dockVisualAnim || m_settings.isAnimating() ||
           m_notifPanel.isAnimating() || m_toastsAnim || g_glassEngine.isAdaptiveAnimating() ||
           m_powerMenu.isAnimating() || m_lockScreen.isAnimating() || m_capture.isAnimating();
}

void CShellOverlay::render(Render::CRenderContext& ctx, PHLMONITOR pMonitor) {
    if (!pMonitor || !ctx.m_data.currentFB) return;
    auto curFB = Hyprutils::Memory::dc<Render::GL::CGLFramebuffer*>(ctx.m_data.currentFB.get());
    if (!curFB) return;

    const int fbW = static_cast<int>(pMonitor->m_pixelSize.x);
    const int fbH = static_cast<int>(pMonitor->m_pixelSize.y);
    const float scale = pMonitor->m_scale;

    g_texCache.flushPreloaded();

    if (m_capture.needsFreezeCapture()) {
        std::vector<uint8_t> rgba;
        if (g_glassEngine.captureFrozenFrame(curFB->getFBID(), fbW, fbH, &rgba)) {
            m_capture.onFreezeCaptured(g_glassEngine.frozenTex(), fbW, fbH, std::move(rgba));
        }
    }

    m_dockVisualAnim = false;
    g_glassEngine.beginAdaptiveFrame(m_lastDt);

    const bool showW = (m_widgetsVis > 0.005f);
    const bool barHasFsBg = (barFsBgFor(pMonitor) > 0.005f);
    const bool needsGlass = (m_dockVis > 0.005f || m_ccAnimT > 0.005f || m_menuVis > 0.005f ||
                             (m_barVis > 0.005f && barHasFsBg) ||
                             m_settings.isVisible() || m_notifPanel.isVisible() || m_toastsAnim || showW ||
                             m_powerMenu.isVisible() || m_capture.isVisible());
    if (m_barVis <= 0.005f && !needsGlass && !m_lockScreen.isVisible()) return;
    if (needsGlass) {
        if (!g_glassEngine.captureBackdrop(curFB->getFBID(), fbW, fbH)) return;
    } else if (!m_lockScreen.isVisible()) {
        g_glassEngine.captureLuma(curFB->getFBID(), fbW, fbH);
    }
    if (!g_glassEngine.beginFrame(fbW, fbH)) return;

    auto snap = g_sysState.snapshot();
    if (m_lockScreen.isVisible()) {
        m_lockScreen.draw(m_cfg, snap, fbW, fbH, scale);
        g_glassEngine.endFrame();
        return;
    }
    if (showW) m_widgets.draw(m_cfg, snap, fbW, fbH, scale, easeOutCubic(m_widgetsVis));
    if (m_barVis > 0.005f) drawTopBar(pMonitor, fbW, fbH, scale);
    if (m_dockVis > 0.005f) drawDock(pMonitor, fbW, fbH, scale);
    if (m_ccAnimT > 0.005f) drawControlCenter(pMonitor, fbW, fbH, scale);
    if (m_menuVis > 0.005f) drawDropdownMenu(pMonitor, fbW, fbH, scale);
    if (m_toastsAnim) m_notifPanel.drawToasts(m_cfg, m_notifs, fbW, fbH, scale);
    if (m_notifPanel.isVisible()) m_notifPanel.drawPanel(m_cfg, snap, m_notifs, fbW, fbH, scale);
    if (m_settings.isVisible()) m_settings.draw(m_cfg, snap, fbW, fbH, scale);
    if (m_capture.isVisible()) m_capture.draw(m_cfg, snap, fbW, fbH, scale);
    if (m_powerMenu.isVisible()) m_powerMenu.draw(m_cfg, fbW, fbH, scale);

    g_glassEngine.endFrame();
}

void CShellOverlay::drawTopBar(PHLMONITOR pMonitor, int fbW, int fbH, float scale) {
    m_barHits.clear();
    const float ease = m_barVis;
    const float barH = m_cfg.barHeight * scale;
    const float barY = -barH * (1.0f - ease);
    const float fsBg = barFsBgFor(pMonitor);
    const float bgAlpha = ease * fsBg;

    if (bgAlpha > 0.005f) {
        const bool dark = m_cfg.darkMode;
        SGlassParams bgp;
        bgp.x = 0.f; bgp.y = barY; bgp.w = static_cast<float>(fbW); bgp.h = barH;
        bgp.radii = {0.f, 0.f, 0.f, 0.f};
        bgp.tintColor = dark ? std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}
                             : std::array<float, 4>{1.0f, 1.0f, 1.0f, 1.0f};
        bgp.tintAmount = 0.35f;
        bgp.bezel = 1.0f; bgp.thickness = 0.0f; bgp.ior = 1.0f; bgp.dispersion = 0.0f;
        bgp.frost = 18.0f * scale;
        bgp.rim = 0.0f; bgp.saturation = 1.15f; bgp.glassPad = 0.0f; bgp.shadowAmt = 0.0f;
        bgp.opacity = bgAlpha;
        g_glassEngine.drawGlassCard(bgp, fbW, fbH);

        const float washRgb = dark ? 0.0f : 1.0f;
        const float washA = (dark ? 0.68f : 0.74f) * m_cfg.barOpacity * bgAlpha;
        g_glassEngine.drawSolidRect(0.f, barY, static_cast<float>(fbW), barH,
                                    washRgb, washRgb, washRgb, washA, fbW, fbH);
        const float lineRgb = dark ? 1.0f : 0.0f;
        const float lineA = (dark ? 0.10f : 0.12f) * bgAlpha;
        g_glassEngine.drawSolidRect(0.f, barY + barH - 1.f, static_cast<float>(fbW), 1.f,
                                    lineRgb, lineRgb, lineRgb, lineA, fbW, fbH);
    }

    const float fsInk = m_cfg.darkMode ? 0.0f : fsBg;
    auto barInk = [&](const std::string& id, float x, float w) -> float {
        if (fsBg >= 0.995f) return m_cfg.darkMode ? 0.0f : 1.0f;
        float baseInk = g_glassEngine.adaptiveInk(id, x, 0.0f, w, barH, fbW, fbH);
        if (fsBg > 0.005f) {
            const float targetInk = m_cfg.darkMode ? 0.0f : 1.0f;
            return baseInk + (targetInk - baseInk) * fsBg;
        }
        return baseInk;
    };

    const float pad = 16.0f * scale;
    float lx = pad;

    const int logoS = static_cast<int>(15 * scale);
    SGLTex appleTex = g_texCache.getSvgTinted(resolveIcon("start-here-symbolic.svg", "/usr/share/icons/MacTahoe/status/16/start-here-symbolic.svg"), logoS, logoS, 1.f, 1.f, 1.f, 0.96f);
    if (appleTex.id) {
        float ink = barInk("bar_apple", lx, static_cast<float>(logoS));
        g_glassEngine.drawTextureQuad(appleTex.id, lx, barY + (barH - logoS) * 0.5f, static_cast<float>(logoS), static_cast<float>(logoS), fbW, fbH, ease, ink);
    }
    m_barHits.push_back({lx - 6, 0, logoS + 14.f, barH, "apple"});
    lx += logoS + 16.0f * scale;

    auto focusWin = Desktop::focusState()->window();
    std::string appName = focusWin ? CSystemState::cleanAppName(focusWin->metadata().appID()) : "Finder";
    SGLTex appTex = g_texCache.getText(appName, "SF Pro Text Bold 10", 1.f, 1.f, 1.f, 0.98f, true);
    if (appTex.id) {
        g_glassEngine.drawTextureQuad(appTex.id, lx, barY + (barH - appTex.h) * 0.5f, static_cast<float>(appTex.w), static_cast<float>(appTex.h), fbW, fbH, ease, fsInk);
        lx += appTex.w + 14.0f * scale;
    }

    m_cachedAppMenu = m_appMenu.snapshot();
    m_activeMenus = (m_cachedAppMenu.isLive && !m_cachedAppMenu.menus.empty())
        ? m_cachedAppMenu.menus
        : buildAppMenusForClass(focusWin ? focusWin->metadata().appID() : "");
    const float maxMenuX = static_cast<float>(fbW) * 0.5f - 120.0f * scale;
    const size_t nMenus = std::min<size_t>(m_activeMenus.size(), 10);
    for (size_t i = 0; i < nMenus; ++i) {
        const auto& tm = m_activeMenus[i];
        SGLTex mt = g_texCache.getText(tm.label, "SF Pro Text Medium 10", 1.f, 1.f, 1.f, 0.92f, true);
        if (!mt.id) continue;
        if (lx + mt.w >= maxMenuX) break;
        const std::string id = "appmenu:" + std::to_string(i);
        if (m_activeAppMenu == id) {
            SGLTex hi = g_texCache.getSolidPill(static_cast<int>(mt.w + 12.f * scale), static_cast<int>(20.f * scale), 6.f * scale, 1.f, 1.f, 1.f, 0.22f);
            if (hi.id) g_glassEngine.drawTextureQuad(hi.id, lx - 6.f * scale, barY + (barH - 20.f * scale) * 0.5f, mt.w + 12.f * scale, 20.f * scale, fbW, fbH, ease, fsInk);
        }
        g_glassEngine.drawTextureQuad(mt.id, lx, barY + (barH - mt.h) * 0.5f, static_cast<float>(mt.w), static_cast<float>(mt.h), fbW, fbH, ease, fsInk);
        m_barHits.push_back({lx - 6.f * scale, 0, mt.w + 12.f * scale, barH, id});
        lx += mt.w + 12.0f * scale;
    }

    // Workspaces Pills
    if (m_cfg.showWorkspaces && pMonitor->m_activeWorkspace) {
        auto getWsNum = [](const PHLWORKSPACE& wsObj) -> int {
            if (!wsObj) return 0;
            const auto& wid = wsObj->id();
            if (auto* num = std::get_if<Workspace::SWorkspaceNumberedID>(&wid)) return static_cast<int>(num->value);
            return 0;
        };
        lx += 6.0f * scale;
        int activeWs = getWsNum(pMonitor->m_activeWorkspace);
        int maxWs = std::max(6, activeWs);
        for (const auto& w : Desktop::windowState()->windows()) {
            if (validMapped(w) && w->m_workspace) {
                maxWs = std::max(maxWs, getWsNum(w->m_workspace));
            }
        }
        maxWs = std::min(maxWs, 9);
        for (int ws = 1; ws <= maxWs; ++ws) {
            bool isAct = (ws == activeWs);
            bool hasWin = false;
            for (const auto& w : Desktop::windowState()->windows()) {
                if (validMapped(w) && w->m_workspace && getWsNum(w->m_workspace) == ws) { hasWin = true; break; }
            }
            float pw = isAct ? 22.f * scale : 18.f * scale;
            float ph = 18.f * scale;
            float py = barY + (barH - ph) * 0.5f;
            SGLTex pill = g_texCache.getSolidPill(static_cast<int>(pw), static_cast<int>(ph), 9.f * scale,
                isAct ? 0.04f : 1.f, isAct ? 0.52f : 1.f, 1.f, isAct ? 0.92f : (hasWin ? 0.24f : 0.10f));
            if (pill.id) g_glassEngine.drawTextureQuad(pill.id, lx, py, pw, ph, fbW, fbH, ease, isAct ? 0.0f : fsInk);
            SGLTex wt = g_texCache.getText(std::to_string(ws), isAct ? "SF Pro Text Bold 8" : "SF Pro Text 8", 1, 1, 1, isAct ? 1.f : (hasWin ? 0.92f : 0.55f), false);
            if (wt.id) g_glassEngine.drawTextureQuad(wt.id, lx + (pw - wt.w) * 0.5f, py + (ph - wt.h) * 0.5f, (float)wt.w, (float)wt.h, fbW, fbH, ease, isAct ? 0.0f : fsInk);
            m_barHits.push_back({lx, 0, pw, barH, "ws:" + std::to_string(ws)});
            lx += pw + 4.0f * scale;
        }
    }

    auto snap = g_sysState.snapshot();

    // Centered Clock, Date & Weather (click -> Notification Center & Calendar)
    {
        std::string centerStr = snap.clockStr + ((m_cfg.barShowWeather && snap.weatherTemp != "--°") ? ("   " + snap.weatherTemp) : "");
        SGLTex cTex = g_texCache.getText(centerStr, "SF Pro Text Medium 10", 1.f, 1.f, 1.f, 0.96f, true);
        if (cTex.id) {
            float cx = (fbW - cTex.w) * 0.5f;
            g_glassEngine.drawTextureQuad(cTex.id, cx, barY + (barH - cTex.h) * 0.5f, static_cast<float>(cTex.w), static_cast<float>(cTex.h), fbW, fbH, ease, fsInk);
            m_barHits.push_back({cx - 10.f, 0, cTex.w + 20.f, barH, "notif"});
        }
    }

    float rx = static_cast<float>(fbW) - pad;

    // Notification Bell + unread dot
    {
        const int bellS = static_cast<int>(15 * scale);
        SGLTex bellTex = g_texCache.getSvgTinted(resolveIcon("notification-active.svg", "/usr/share/icons/MacTahoe/status/16/notification-active.svg"), bellS, bellS, 1.f, 1.f, 1.f, m_cfg.notifDnd ? 0.45f : 0.96f);
        if (!bellTex.id) bellTex = g_texCache.getText("●", "SF Pro Text 9", 1.f, 1.f, 1.f, 0.92f, true);
        if (bellTex.id) {
            rx -= bellTex.w;
            g_glassEngine.drawTextureQuad(bellTex.id, rx, barY + (barH - bellTex.h) * 0.5f, static_cast<float>(bellTex.w), static_cast<float>(bellTex.h), fbW, fbH, ease, fsInk);
            if (m_notifs.unreadCount() > 0) {
                SGLTex dot = g_texCache.getSolidPill(6, 6, 3.f, 0.04f, 0.52f, 1.f, 1.f);
                if (dot.id) g_glassEngine.drawTextureQuad(dot.id, rx + bellTex.w - 4.f, barY + 6.f * scale, 6.f, 6.f, fbW, fbH, ease);
            }
            m_barHits.push_back({rx - 5, 0, bellTex.w + 10.f, barH, "notif"});
            rx -= 12.0f * scale;
        }
    }

    const int ccW = static_cast<int>(18 * scale), ccH = static_cast<int>(14 * scale);
    SGLTex ccTex = g_texCache.getControlCenterIcon(ccW, ccH);
    if (ccTex.id) {
        rx -= ccW;
        g_glassEngine.drawTextureQuad(ccTex.id, rx, barY + (barH - ccH) * 0.5f, static_cast<float>(ccW), static_cast<float>(ccH), fbW, fbH, ease, fsInk);
        m_barHits.push_back({rx - 5, 0, ccW + 10.f, barH, "cc"});
        rx -= 12.0f * scale;
    }

    const int spS = static_cast<int>(14 * scale);
    SGLTex spTex = g_texCache.getSvgTinted(resolveIcon("system-search.svg", "/usr/share/icons/MacTahoe/status/16/system-search.svg"), spS, spS, 1.f, 1.f, 1.f, 0.94f);
    if (spTex.id) {
        rx -= spS;
        g_glassEngine.drawTextureQuad(spTex.id, rx, barY + (barH - spS) * 0.5f, static_cast<float>(spS), static_cast<float>(spS), fbW, fbH, ease, fsInk);
        m_barHits.push_back({rx - 5, 0, spS + 10.f, barH, "spotlight"});
        rx -= 12.0f * scale;
    }

    SGLTex kbPill = g_texCache.getSolidPill(static_cast<int>(22 * scale), static_cast<int>(15 * scale), 4.f, 0.f, 0.f, 0.f, 0.05f, 0.88f);
    SGLTex kbTxt = g_texCache.getText(snap.kbLayout, "SF Pro Text Bold 7", 1.f, 1.f, 1.f, 0.96f, false);
    if (kbPill.id && kbTxt.id) {
        rx -= kbPill.w;
        float py = barY + (barH - kbPill.h) * 0.5f;
        g_glassEngine.drawTextureQuad(kbPill.id, rx, py, static_cast<float>(kbPill.w), static_cast<float>(kbPill.h), fbW, fbH, ease, fsInk);
        g_glassEngine.drawTextureQuad(kbTxt.id, rx + (kbPill.w - kbTxt.w) * 0.5f, py + (kbPill.h - kbTxt.h) * 0.5f, static_cast<float>(kbTxt.w), static_cast<float>(kbTxt.h), fbW, fbH, ease, fsInk);
        m_barHits.push_back({rx - 4, 0, kbPill.w + 8.f, barH, "kb"});
        rx -= 12.0f * scale;
    }

    const int wfS = static_cast<int>(15 * scale);
    SGLTex wfTex = g_texCache.getSvgTinted(resolveIcon("network-wireless-connected.svg", "/usr/share/icons/MacTahoe/status/16/network-wireless-connected.svg"), wfS, wfS, 1.f, 1.f, 1.f, snap.wifiEnabled ? 0.95f : 0.45f);
    if (wfTex.id) {
        rx -= wfS;
        g_glassEngine.drawTextureQuad(wfTex.id, rx, barY + (barH - wfS) * 0.5f, static_cast<float>(wfS), static_cast<float>(wfS), fbW, fbH, ease, fsInk);
        m_barHits.push_back({rx - 4, 0, wfS + 8.f, barH, "cc"});
        rx -= 10.0f * scale;
    }

    const int sndS = static_cast<int>(15 * scale);
    SGLTex sndTex = g_texCache.getSvgTinted(resolveIcon("audio-volume-high.svg", "/usr/share/icons/MacTahoe/status/16/audio-volume-high.svg"), sndS, sndS, 1.f, 1.f, 1.f, snap.muted ? 0.45f : 0.95f);
    if (sndTex.id) {
        rx -= sndS;
        g_glassEngine.drawTextureQuad(sndTex.id, rx, barY + (barH - sndS) * 0.5f, static_cast<float>(sndS), static_cast<float>(sndS), fbW, fbH, ease, fsInk);
        m_barHits.push_back({rx - 4, 0, sndS + 8.f, barH, "cc"});
        rx -= 12.0f * scale;
    }

    if (snap.isRecording) {
        char recBuf[32];
        std::snprintf(recBuf, sizeof(recBuf), "● REC %02d:%02d  ■", snap.recSeconds / 60, snap.recSeconds % 60);
        SGLTex recTxt = g_texCache.getText(recBuf, "SF Pro Text Bold 8", 1.f, 1.f, 1.f, 0.98f, false);
        if (recTxt.id) {
            float rw = recTxt.w + 16.f * scale, rh = 18.f * scale;
            rx -= rw;
            float ry = barY + (barH - rh) * 0.5f;
            SGLTex recPill = g_texCache.getSolidPill(static_cast<int>(rw), static_cast<int>(rh), rh * 0.5f, 0.92f, 0.22f, 0.26f, 0.92f);
            if (recPill.id) g_glassEngine.drawTextureQuad(recPill.id, rx, ry, rw, rh, fbW, fbH, ease);
            g_glassEngine.drawTextureQuad(recTxt.id, rx + 8.f * scale, ry + (rh - recTxt.h) * 0.5f, (float)recTxt.w, (float)recTxt.h, fbW, fbH, ease);
            m_barHits.push_back({rx, 0, rw, barH, "stop_rec"});
        }
    }
}

void CShellOverlay::drawDock(PHLMONITOR pMonitor, int fbW, int fbH, float scale) {
    m_dockHits.clear();
    auto snap = g_sysState.snapshot();
    auto items = buildDockList();
    if (m_iconScale.size() < items.size()) m_iconScale.resize(items.size(), 1.0f);
    if (m_iconBounce.size() < items.size()) m_iconBounce.resize(items.size(), SDockBounce{});
    if (m_dotWidth.size() < items.size()) m_dotWidth.resize(items.size(), 0.0f);
    if (m_iconOffX.size() < items.size()) m_iconOffX.resize(items.size(), 0.0f);
    for (size_t i = 0; i < items.size(); ++i) {
        if (std::abs(m_iconOffX[i]) > 0.3f) {
            m_iconOffX[i] = damp(m_iconOffX[i], 0.0f, 22.0f, m_lastDt);
            m_dockVisualAnim = true;
        } else {
            m_iconOffX[i] = 0.0f;
        }
    }

    const float ease = m_dockVis;
    const float tile = m_cfg.dockIconSize * scale;
    const float padX = 12.0f * scale;
    const float padTop = 8.0f * scale;
    const float padBot = 10.0f * scale;
    const float gap = m_cfg.dockGap * scale;
    const float bottomMargin = 8.0f * scale;
    const float dockH = tile + padTop + padBot;
    const float slideOffset = (dockH + 24.0f * scale) * (1.0f - ease);
    const float dockY = fbH - bottomMargin - dockH + slideOffset;

    const float localMX = static_cast<float>((m_mousePos.x - pMonitor->m_position.x) * scale);
    const float localMY = static_cast<float>((m_mousePos.y - pMonitor->m_position.y) * scale) - dockY;
    const bool inY = (localMY >= -16.0f * scale && localMY <= dockH + 16.0f * scale);

    // Smooth cascade magnification with dynamic slot widths
    float totalW = padX * 2.0f;
    for (size_t i = 0; i < items.size(); ++i) {
        totalW += items[i].isDivider ? (10.0f * scale) : (tile * m_iconScale[i]);
        if (i + 1 < items.size()) totalW += gap;
    }
    float dockX = (fbW - totalW) * 0.5f;
    const bool hovered = inY && (localMX >= dockX - 16.0f * scale && localMX <= dockX + totalW + 16.0f * scale);
    float prevHover = m_dockHoverAmt;
    m_dockHoverAmt = damp(m_dockHoverAmt, hovered ? 1.0f : 0.0f, 18.0f, m_lastDt);
    if (std::abs(m_dockHoverAmt - prevHover) > 0.002f) m_dockVisualAnim = true;

    float estX = dockX + padX;
    m_hoveredDockIdx = -1;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].isDivider) {
            estX += 10.0f * scale + gap;
            continue;
        }
        float slotW = tile * m_iconScale[i];
        float centerX = estX + slotW * 0.5f;
        float dist = std::abs(localMX - centerX);
        float targetScale = (hovered && dist < m_cfg.dockHoverRadius * scale)
            ? 1.0f + (m_cfg.dockHoverScale - 1.0f) * std::cos((dist / (m_cfg.dockHoverRadius * scale)) * 1.570796f)
            : 1.0f;
        float prevScale = m_iconScale[i];
        m_iconScale[i] = damp(m_iconScale[i], targetScale, 22.0f, m_lastDt);
        if (std::abs(m_iconScale[i] - prevScale) > 0.002f) m_dockVisualAnim = true;
        if (hovered && dist <= slotW * 0.52f) {
            m_hoveredDockIdx = static_cast<int>(i);
            m_hoveredDockName = items[i].name;
            m_tipX = damp(m_tipX, centerX, 24.0f, m_lastDt);
        }
        estX += slotW + gap;
    }

    // Recompute exact totalW after scale update
    totalW = padX * 2.0f;
    for (size_t i = 0; i < items.size(); ++i) {
        totalW += items[i].isDivider ? (10.0f * scale) : (tile * m_iconScale[i]);
        if (i + 1 < items.size()) totalW += gap;
    }
    dockX = (fbW - totalW) * 0.5f;

    // Luminous Golden Gate 27 Liquid Glass Dock
    if (m_cfg.dockBgMode == 0) {
        SGlassParams gp;
        gp.x = dockX; gp.y = dockY; gp.w = totalW; gp.h = dockH;
        gp.radii = {m_cfg.dockRadius * scale, m_cfg.dockRadius * scale, m_cfg.dockRadius * scale, m_cfg.dockRadius * scale};
        gp.tintColor = m_cfg.tintRgb();
        gp.tintAmount = m_cfg.darkMode ? m_cfg.dockTint : std::min(0.85f, m_cfg.dockTint + 0.14f);
        gp.bezel = m_cfg.glassBezel * scale; gp.thickness = m_cfg.glassThickness * scale;
        gp.ior = m_cfg.glassIor; gp.dispersion = m_cfg.glassDispersion; gp.frost = m_cfg.glassFrost * scale; gp.rim = m_cfg.glassRim; gp.saturation = m_cfg.glassSaturation;
        gp.glassPad = 10.0f * scale; gp.shadowAmt = m_cfg.glassShadow;
        gp.cursorX = localMX - dockX; gp.cursorY = localMY; gp.hover = m_dockHoverAmt;
        gp.opacity = ease * m_cfg.dockOpacity;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
    } else if (m_cfg.dockBgMode == 1) {
        SGLTex solid = g_texCache.getSolidPill(static_cast<int>(totalW), static_cast<int>(dockH), m_cfg.dockRadius * scale,
            m_cfg.darkMode ? 0.12f : 0.94f, m_cfg.darkMode ? 0.14f : 0.95f, m_cfg.darkMode ? 0.18f : 0.98f, m_cfg.dockOpacity * 0.86f, 0.18f);
        if (solid.id) g_glassEngine.drawTextureQuad(solid.id, dockX, dockY, totalW, dockH, fbW, fbH, ease);
    }

    const auto& wins = Desktop::windowState()->windows();
    auto focusWin = Desktop::focusState()->window();
    std::string focusLow = focusWin ? focusWin->metadata().appID() : "";
    for (char& c : focusLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    float cx = dockX + padX;
    float pinMinX = cx, pinMaxX = cx;
    std::string dragIconPath;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        if (item.isDivider) {
            SGLTex divTex = g_texCache.getSolidPill(1, static_cast<int>(tile * 0.68f), 0.f, 1.f, 1.f, 1.f, 0.30f);
            if (divTex.id) g_glassEngine.drawTextureQuad(divTex.id, cx + 4.5f * scale, dockY + padTop + tile * 0.16f, 1.f, tile * 0.68f, fbW, fbH, ease);
            cx += 10.0f * scale + gap;
            continue;
        }

        const float slotW = tile * m_iconScale[i];
        if (i < m_pinned.size()) pinMaxX = cx + slotW;
        float bounceY = 0.0f, scaleX = 1.0f, scaleY = 1.0f;
        const auto& b = m_iconBounce[i];
        if (b.active) {
            if (b.launching) {
                constexpr float kPre = 0.055f, kAir = 0.56f, kLand = 0.075f;
                if (b.t < kPre) {
                    const float s = std::sin((b.t / kPre) * 3.14159265f);
                    scaleY = 1.0f - 0.07f * s;
                    scaleX = 1.0f + 0.05f * s;
                } else if (b.t < kPre + kAir) {
                    const float u = (b.t - kPre) / kAir;
                    const float arc = 4.0f * u * (1.0f - u);
                    const float hopH = tile * 0.52f * std::pow(0.84f, static_cast<float>(b.hopsDone));
                    bounceY = -hopH * arc;
                    const float vel = std::abs(1.0f - 2.0f * u);
                    const float stretch = 0.045f * vel * std::sin(u * 3.14159265f);
                    scaleY = 1.0f + stretch;
                    scaleX = 1.0f - stretch * 0.65f;
                } else {
                    const float c = std::clamp((b.t - (kPre + kAir)) / kLand, 0.0f, 1.0f);
                    const float s = std::sin(c * 3.14159265f);
                    scaleY = 1.0f - 0.065f * s;
                    scaleX = 1.0f + 0.045f * s;
                }
            } else {
                const float u = std::clamp(b.t / 0.26f, 0.0f, 1.0f);
                const float arc = 4.0f * u * (1.0f - u);
                bounceY = -tile * 0.14f * arc;
                const float pulse = std::sin(u * 6.2831853f) * (1.0f - u);
                scaleY = 1.0f - 0.035f * pulse;
                scaleX = 1.0f + 0.025f * pulse;
            }
        }
        const float drawW = slotW * scaleX;
        const float drawH = slotW * scaleY;
        const float ix = cx + (slotW - drawW) * 0.5f + m_iconOffX[i];
        const float iy = dockY + padTop + (tile - drawH) + bounceY;

        std::string iconPath = item.isTrash
            ? (snap.trashFull ? resolveIcon("user-trash-full.svg", "/usr/share/icons/MacTahoe/status/16/user-trash-full.svg") : resolveIcon("user-trash.svg", "/usr/share/icons/MacTahoe/status/16/user-trash.svg"))
            : item.iconPath;
        if (m_dockDragging && static_cast<int>(i) == m_dockPressIdx) {
            dragIconPath = iconPath;
        } else {
            SGLTex iconTex = loadAppIcon(iconPath, static_cast<int>(tile * 1.6f));
            if (iconTex.id) {
                g_glassEngine.drawTextureQuad(iconTex.id, ix, iy, drawW, drawH, fbW, fbH, ease);
            }
        }

        bool open = false;
        if (!item.matchClass.empty()) {
            for (const auto& w : wins) {
                if (!validMapped(w)) continue;
                std::string cls = w->metadata().appID();
                for (char& c : cls) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (cls.find(item.matchClass) != std::string::npos) { open = true; break; }
            }
        }
        bool isFocused = !item.matchClass.empty() && !focusLow.empty() && focusLow.find(item.matchClass) != std::string::npos;
        float targetDot = m_cfg.dockShowDots ? (isFocused ? 14.0f * scale : (open ? 5.0f * scale : 0.0f)) : 0.0f;
        m_dotWidth[i] = damp(m_dotWidth[i], targetDot, 18.0f, m_lastDt);
        if (m_dotWidth[i] > 1.0f && !(m_dockDragging && static_cast<int>(i) == m_dockPressIdx)) {
            SGLTex dot = g_texCache.getSolidPill(16, 4, 2.f, 1.f, 1.f, 1.f, 0.94f);
            if (dot.id) g_glassEngine.drawTextureQuad(dot.id, cx + (slotW - m_dotWidth[i]) * 0.5f + m_iconOffX[i], dockY + dockH - 6.0f * scale, m_dotWidth[i], 4.f, fbW, fbH, ease);
        }

        m_dockHits.push_back({cx, dockY, slotW, dockH, std::to_string(i)});
        cx += slotW + gap;
    }

    if (m_dockDragging && m_dockPressIdx >= 0 && static_cast<size_t>(m_dockPressIdx) < m_pinned.size() && !dragIconPath.empty()) {
        const float dragDim = tile * std::max(1.12f, m_cfg.dockHoverScale * 0.92f);
        const float dragCenterX = std::clamp(m_dockDragCurX, pinMinX + tile * 0.3f, pinMaxX - tile * 0.3f);
        const float ix = dragCenterX - dragDim * 0.5f;
        const float iy = dockY + padTop + (tile - dragDim) - 10.0f * scale;
        SGLTex iconTex = loadAppIcon(dragIconPath, static_cast<int>(tile * 1.6f));
        if (iconTex.id) {
            g_glassEngine.drawTextureQuad(iconTex.id, ix, iy, dragDim, dragDim, fbW, fbH, ease * 0.95f);
        }
    }

    // Gliding Liquid Glass Tooltip
    if (m_tipAlpha > 0.02f && !m_hoveredDockName.empty()) {
        SGLTex tip = g_texCache.getText(m_hoveredDockName, "SF Pro Text Medium 10", 1.f, 1.f, 1.f, 0.96f, false);
        if (tip.id) {
            const float tw = tip.w + 20.0f * scale;
            const float th = 26.0f * scale;
            const float tx = m_tipX - tw * 0.5f;
            const float ty = dockY - th - 14.0f * scale;
            SGlassParams tp;
            tp.x = tx; tp.y = ty; tp.w = tw; tp.h = th;
            tp.radii = {9.f, 9.f, 9.f, 9.f};
            tp.bezel = 5.f; tp.thickness = 4.f; tp.frost = 10.0f * scale; tp.rim = 0.50f; tp.tintAmount = 0.22f; tp.glassPad = 6.f; tp.shadowAmt = 0.18f;
            tp.opacity = m_tipAlpha * ease;
            g_glassEngine.drawGlassCard(tp, fbW, fbH);
            g_glassEngine.drawTextureQuad(tip.id, tx + (tw - tip.w) * 0.5f, ty + (th - tip.h) * 0.5f, static_cast<float>(tip.w), static_cast<float>(tip.h), fbW, fbH, m_tipAlpha * ease);
        }
    }
}

void CShellOverlay::drawControlCenter(PHLMONITOR, int fbW, int fbH, float scale) {
    m_ccHits.clear();
    auto snap = g_sysState.snapshot();
    const float pw = 336.0f * scale;
    const float bx = fbW - pw - 14.0f * scale;
    const float by = 38.0f * scale;
    const float gap = 10.0f * scale;

    auto rowEase = [&](int row) -> float {
        float start = row * 0.085f;
        float u = std::clamp((m_ccAnimT - start) / 0.66f, 0.0f, 1.0f);
        return easeOutCubic(u);
    };

    auto drawGlass = [&](float x, float y, float w, float h, float rad, float re) {
        float sc = 0.94f + 0.06f * re;
        float sw = w * sc;
        float sh = h * sc;
        SGlassParams gp;
        gp.x = x + (w - sw) * 0.5f;
        gp.y = y + (h - sh) * 0.5f;
        gp.w = sw;
        gp.h = sh;
        gp.radii = {rad * sc, rad * sc, rad * sc, rad * sc};
        gp.tintColor = m_cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
        gp.tintAmount = m_cfg.glassTint; gp.bezel = m_cfg.glassBezel * scale; gp.thickness = m_cfg.glassThickness * scale;
        gp.ior = m_cfg.glassIor; gp.dispersion = m_cfg.glassDispersion; gp.frost = m_cfg.glassFrost * scale; gp.rim = m_cfg.glassRim;
        gp.saturation = m_cfg.glassSaturation; gp.glassPad = 8.f * scale; gp.shadowAmt = m_cfg.glassShadow; gp.opacity = re;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
    };

    const float colW = (pw - gap) * 0.5f;
    const float rx = bx + colW + gap;
    const float expEase = easeOutCubic(m_ccExpAnimT);
    float expH = 0.0f;
    if (expEase > 0.005f) {
        if (m_ccExpanded == "net") expH = (44.f + std::max<size_t>(1, std::min<size_t>(4, snap.wifiNets.size())) * 28.f + 30.f) * scale * expEase;
        else if (m_ccExpanded == "bt") expH = (44.f + std::max<size_t>(1, std::min<size_t>(4, snap.btDevices.size())) * 28.f + 30.f) * scale * expEase;
        else if (m_ccExpanded == "sound") expH = (56.f + std::min<size_t>(3, snap.audioSinks.size()) * 26.f + std::min<size_t>(2, snap.audioSources.size()) * 26.f + 28.f) * scale * expEase;
        else if (m_ccExpanded == "display") expH = 84.f * scale * expEase;
    }
    const bool expTop = (m_ccExpanded == "net" || m_ccExpanded == "bt");
    const float topShift = expTop ? expH + gap * expEase : 0.0f;

    const std::array<float, 4> ccTint = m_cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};

    // Row 0: Wi-Fi + Media
    if (float r0 = rowEase(0); r0 > 0.005f) {
        float dy = -14.0f * scale * (1.0f - r0);
        float y0 = by + dy;
        drawGlass(bx, y0, colW, 56.f * scale, 28.f * scale, r0);
        float netInk = g_glassEngine.adaptiveInk("cc_net", bx, y0, colW, 56.f * scale, fbW, fbH, ccTint, m_cfg.glassTint);
        m_ccHits.push_back({bx, y0, 48.f * scale, 56.f * scale, "wifi"});
        m_ccHits.push_back({bx + 48.f * scale, y0, colW - 48.f * scale, 56.f * scale, "exp_net"});
        bool netOn = (snap.wifiEnabled || snap.ethConnected);
        SGLTex wfCircle = g_texCache.getSolidPill(38, 38, 19.f, netOn ? 1.f : 0.3f, netOn ? 1.f : 0.3f, netOn ? 1.f : 0.35f, netOn ? 1.f : 0.3f);
        if (wfCircle.id) g_glassEngine.drawTextureQuad(wfCircle.id, bx + 9, y0 + 9, 38, 38, fbW, fbH, r0, netOn ? 0.0f : netInk);
        SGLTex wfIco = g_texCache.getSvgTinted(resolveIcon("network-wireless-connected.svg", "/usr/share/icons/MacTahoe/status/16/network-wireless-connected.svg"), 18, 18, netOn ? 0.04f : 1.f, netOn ? 0.52f : 1.f, 1.f, 1.f);
        if (wfIco.id) g_glassEngine.drawTextureQuad(wfIco.id, bx + 19, y0 + 19, 18, 18, fbW, fbH, r0, netOn ? 0.0f : netInk);
        SGLTex wfLbl = g_texCache.getText("Network", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
        std::string netSub = snap.wifiEnabled ? snap.wifiSsid : (snap.ethConnected ? "Wired" : "Off");
        SGLTex wfSub = g_texCache.getText(netSub, "SF Pro Text 8", 1, 1, 1, 0.72f, false);
        SGLTex chevN = g_texCache.getText(m_ccExpanded == "net" ? "⌄" : "›", "SF Pro Text Bold 11", 1, 1, 1, 0.65f, false);
        if (wfLbl.id) g_glassEngine.drawTextureQuad(wfLbl.id, bx + 54, y0 + 11, static_cast<float>(wfLbl.w), static_cast<float>(wfLbl.h), fbW, fbH, r0, netInk);
        if (wfSub.id) g_glassEngine.drawTextureQuad(wfSub.id, bx + 54, y0 + 30, std::min(78.f, (float)wfSub.w), static_cast<float>(wfSub.h), fbW, fbH, r0, netInk);
        if (chevN.id) g_glassEngine.drawTextureQuad(chevN.id, bx + colW - 18.f * scale, y0 + 18.f * scale, (float)chevN.w, (float)chevN.h, fbW, fbH, r0, netInk);

        drawGlass(rx, y0, colW, 122.f * scale, 24.f * scale, r0);
        float medInk = g_glassEngine.adaptiveInk("cc_media", rx, y0, colW, 122.f * scale, fbW, fbH, ccTint, m_cfg.glassTint);
        SGLTex mTitle = g_texCache.getText(snap.mediaTitle, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
        SGLTex mArt = g_texCache.getText(snap.mediaArtist, "SF Pro Text 8", 1, 1, 1, 0.7f, false);
        if (mTitle.id) g_glassEngine.drawTextureQuad(mTitle.id, rx + 14, y0 + 16, std::min(colW - 28, (float)mTitle.w), static_cast<float>(mTitle.h), fbW, fbH, r0, medInk);
        if (mArt.id && !snap.mediaArtist.empty()) g_glassEngine.drawTextureQuad(mArt.id, rx + 14, y0 + 36, std::min(colW - 28, (float)mArt.w), static_cast<float>(mArt.h), fbW, fbH, r0, medInk);
        SGLTex prevI = g_texCache.getSvgTinted(resolveIcon("media-skip-backward.svg", "/usr/share/icons/MacTahoe/status/16/media-skip-backward.svg"), 16, 16, 1, 1, 1, 0.95f);
        SGLTex playI = g_texCache.getSvgTinted(snap.mediaPlaying ? resolveIcon("media-playback-pause.svg", "/usr/share/icons/MacTahoe/status/16/media-playback-pause.svg") : resolveIcon("media-playback-start.svg", "/usr/share/icons/MacTahoe/status/16/media-playback-start.svg"), 18, 18, 1, 1, 1, 0.98f);
        SGLTex nextI = g_texCache.getSvgTinted(resolveIcon("media-skip-forward.svg", "/usr/share/icons/MacTahoe/status/16/media-skip-forward.svg"), 16, 16, 1, 1, 1, 0.95f);
        if (prevI.id) { g_glassEngine.drawTextureQuad(prevI.id, rx + 26, y0 + 84, 16, 16, fbW, fbH, r0); m_ccHits.push_back({rx + 20, y0 + 78, 28, 28, "prev"}); }
        if (playI.id) { g_glassEngine.drawTextureQuad(playI.id, rx + colW * 0.5f - 9, y0 + 83, 18, 18, fbW, fbH, r0); m_ccHits.push_back({rx + colW * 0.5f - 15, y0 + 78, 30, 28, "play"}); }
        if (nextI.id) { g_glassEngine.drawTextureQuad(nextI.id, rx + colW - 42, y0 + 84, 16, 16, fbW, fbH, r0); m_ccHits.push_back({rx + colW - 48, y0 + 78, 28, 28, "next"}); }
    }

    // Row 1: Bluetooth
    if (float r1 = rowEase(1); r1 > 0.005f) {
        float dy = -14.0f * scale * (1.0f - r1);
        const float btY = by + 66.f * scale + dy;
        drawGlass(bx, btY, colW, 56.f * scale, 28.f * scale, r1);
        m_ccHits.push_back({bx, btY, 48.f * scale, 56.f * scale, "bt"});
        m_ccHits.push_back({bx + 48.f * scale, btY, colW - 48.f * scale, 56.f * scale, "exp_bt"});
        SGLTex btCircle = g_texCache.getSolidPill(38, 38, 19.f, snap.btEnabled ? 1.f : 0.3f, snap.btEnabled ? 1.f : 0.3f, snap.btEnabled ? 1.f : 0.35f, snap.btEnabled ? 1.f : 0.3f);
        if (btCircle.id) g_glassEngine.drawTextureQuad(btCircle.id, bx + 9, btY + 9, 38, 38, fbW, fbH, r1);
        SGLTex btIco = g_texCache.getSvgTinted(resolveIcon("bluetooth-active.svg", "/usr/share/icons/MacTahoe/status/16/bluetooth-active.svg"), 18, 18, snap.btEnabled ? 0.04f : 1.f, snap.btEnabled ? 0.52f : 1.f, 1.f, 1.f);
        if (btIco.id) g_glassEngine.drawTextureQuad(btIco.id, bx + 19, btY + 19, 18, 18, fbW, fbH, r1);
        SGLTex btLbl = g_texCache.getText("Bluetooth", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
        SGLTex btSub = g_texCache.getText(snap.btEnabled ? "On" : "Off", "SF Pro Text 8", 1, 1, 1, 0.72f, false);
        SGLTex chevB = g_texCache.getText(m_ccExpanded == "bt" ? "⌄" : "›", "SF Pro Text Bold 11", 1, 1, 1, 0.65f, false);
        if (btLbl.id) g_glassEngine.drawTextureQuad(btLbl.id, bx + 54, btY + 11, static_cast<float>(btLbl.w), static_cast<float>(btLbl.h), fbW, fbH, r1);
        if (btSub.id) g_glassEngine.drawTextureQuad(btSub.id, bx + 54, btY + 30, static_cast<float>(btSub.w), static_cast<float>(btSub.h), fbW, fbH, r1);
        if (chevB.id) g_glassEngine.drawTextureQuad(chevB.id, bx + colW - 18.f * scale, btY + 18.f * scale, (float)chevB.w, (float)chevB.h, fbW, fbH, r1);
    }

    // Row 2: Appearance + Mission Control + Screenshot
    if (float r2 = rowEase(2); r2 > 0.005f) {
        float dy = -14.0f * scale * (1.0f - r2);
        const float apY = by + 132.f * scale + topShift + dy;
        drawGlass(bx, apY, colW, 56.f * scale, 28.f * scale, r2);
        m_ccHits.push_back({bx, apY, colW, 56.f * scale, "dark"});
        SGLTex apCircle = g_texCache.getSolidPill(38, 38, 19.f, 0.04f, 0.52f, 1.f, 1.f);
        if (apCircle.id) g_glassEngine.drawTextureQuad(apCircle.id, bx + 9, apY + 9, 38, 38, fbW, fbH, r2);
        SGLTex apIco = g_texCache.getAppearanceIcon(18);
        if (apIco.id) g_glassEngine.drawTextureQuad(apIco.id, bx + 19, apY + 19, 18, 18, fbW, fbH, r2);
        SGLTex apLbl = g_texCache.getText("Appearance", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
        SGLTex apSub = g_texCache.getText(m_cfg.darkMode ? "Dark" : "Light", "SF Pro Text 8", 1, 1, 1, 0.72f, false);
        if (apLbl.id) g_glassEngine.drawTextureQuad(apLbl.id, bx + 54, apY + 11, static_cast<float>(apLbl.w), static_cast<float>(apLbl.h), fbW, fbH, r2);
        if (apSub.id) g_glassEngine.drawTextureQuad(apSub.id, bx + 54, apY + 30, static_cast<float>(apSub.w), static_cast<float>(apSub.h), fbW, fbH, r2);

        const float btnW = (colW - gap) * 0.5f;
        drawGlass(rx, apY, btnW, 56.f * scale, 28.f * scale, r2);
        m_ccHits.push_back({rx, apY, btnW, 56.f * scale, "mission"});
        SGLTex mcI = g_texCache.getMissionIcon(20);
        if (mcI.id) g_glassEngine.drawTextureQuad(mcI.id, rx + (btnW - 20) * 0.5f, apY + 18, 20, 20, fbW, fbH, r2);

        drawGlass(rx + btnW + gap, apY, btnW, 56.f * scale, 28.f * scale, r2);
        m_ccHits.push_back({rx + btnW + gap, apY, btnW, 56.f * scale, "shot"});
        SGLTex shI = g_texCache.getCameraIcon(20);
        if (shI.id) g_glassEngine.drawTextureQuad(shI.id, rx + btnW + gap + (btnW - 20) * 0.5f, apY + 18, 20, 20, fbW, fbH, r2);
    }

    const float trW = pw - 28.f * scale;
    SGLTex trBg = g_texCache.getSolidPill(static_cast<int>(trW), 6, 3.f, 0, 0, 0, 0.35f);
    SGLTex trFg = g_texCache.getSolidPill(64, 6, 3.f, 1, 1, 1, 0.95f);
    SGLTex knob = g_texCache.getSolidPill(20, 16, 8.f, 1, 1, 1, 1.f);

    // Row 3: Display slider
    if (float r3 = rowEase(3); r3 > 0.005f) {
        float dy = -14.0f * scale * (1.0f - r3);
        const float slY1 = by + 198.f * scale + topShift + dy;
        drawGlass(bx, slY1, pw, 62.f * scale, 22.f * scale, r3);
        m_ccHits.push_back({bx, slY1 + 26.f * scale, pw, 36.f * scale, "bri_slider"});
        SGLTex dLbl = g_texCache.getText("Display", "SF Pro Text Bold 9", 1, 1, 1, 0.95f, false);
        SGLTex dChev = g_texCache.getText(m_ccExpanded == "display" ? "Scale ⌄" : "Scale ›", "SF Pro Text 8", 1, 1, 1, 0.70f, false);
        if (dLbl.id) g_glassEngine.drawTextureQuad(dLbl.id, bx + 14, slY1 + 10, static_cast<float>(dLbl.w), static_cast<float>(dLbl.h), fbW, fbH, r3);
        if (dChev.id) {
            g_glassEngine.drawTextureQuad(dChev.id, bx + pw - dChev.w - 14.f * scale, slY1 + 10, (float)dChev.w, (float)dChev.h, fbW, fbH, r3);
            m_ccHits.push_back({bx + pw - 80.f * scale, slY1, 80.f * scale, 26.f * scale, "exp_display"});
        }
        if (trBg.id) g_glassEngine.drawTextureQuad(trBg.id, bx + 14, slY1 + 38, trW, 6, fbW, fbH, r3);
        if (trFg.id) g_glassEngine.drawTextureQuad(trFg.id, bx + 14, slY1 + 38, std::max(8.f, trW * snap.brightnessPct / 100.f), 6, fbW, fbH, r3);
        if (knob.id) g_glassEngine.drawTextureQuad(knob.id, bx + 14 + (trW - 20) * (snap.brightnessPct / 100.f), slY1 + 33, 20, 16, fbW, fbH, r3);
    }

    // Row 4: Sound slider
    const float dispShift = (m_ccExpanded == "display" ? expH + gap * expEase : 0.0f);
    if (float r4 = rowEase(4); r4 > 0.005f) {
        float dy = -14.0f * scale * (1.0f - r4);
        const float slY2 = by + 270.f * scale + topShift + dispShift + dy;
        drawGlass(bx, slY2, pw, 62.f * scale, 22.f * scale, r4);
        m_ccHits.push_back({bx, slY2 + 26.f * scale, pw, 36.f * scale, "vol_slider"});
        SGLTex sLbl = g_texCache.getText("Sound", "SF Pro Text Bold 9", 1, 1, 1, 0.95f, false);
        SGLTex sDev = g_texCache.getText(m_ccExpanded == "sound" ? "Devices ⌄" : "Devices ›", "SF Pro Text 8", 1, 1, 1, 0.70f, false);
        if (sLbl.id) g_glassEngine.drawTextureQuad(sLbl.id, bx + 14, slY2 + 10, static_cast<float>(sLbl.w), static_cast<float>(sLbl.h), fbW, fbH, r4);
        if (sDev.id) {
            g_glassEngine.drawTextureQuad(sDev.id, bx + pw - sDev.w - 14.f * scale, slY2 + 10, (float)sDev.w, (float)sDev.h, fbW, fbH, r4);
            m_ccHits.push_back({bx + pw - 86.f * scale, slY2, 86.f * scale, 26.f * scale, "exp_sound"});
        }
        if (trBg.id) g_glassEngine.drawTextureQuad(trBg.id, bx + 14, slY2 + 38, trW, 6, fbW, fbH, r4);
        if (trFg.id) g_glassEngine.drawTextureQuad(trFg.id, bx + 14, slY2 + 38, std::max(8.f, trW * snap.volumePct / 100.f), 6, fbW, fbH, r4);
        if (knob.id) g_glassEngine.drawTextureQuad(knob.id, bx + 14 + (trW - 20) * (snap.volumePct / 100.f), slY2 + 33, 20, 16, fbW, fbH, r4);

        // Row 5: Power Strip (Lock | Sleep | Log Out | Restart | Shut Down)
        const float pwY = slY2 + 72.f * scale;
        drawGlass(bx, pwY, pw, 48.f * scale, 20.f * scale, r4);
        const float pTileW = (pw - 24.f * scale) / 5.f;
        const char* pHits[5] = {"pwr_lock", "pwr_sleep", "pwr_logout", "pwr_reboot", "pwr_shutdown"};
        for (int i = 0; i < 5; ++i) {
            float tx = bx + 12.f * scale + i * pTileW;
            SGLTex pIco = g_texCache.getPowerIcon(i, static_cast<int>(18.f * scale));
            if (pIco.id) g_glassEngine.drawTextureQuad(pIco.id, tx + (pTileW - 18.f * scale) * 0.5f, pwY + 15.f * scale, 18.f * scale, 18.f * scale, fbW, fbH, r4);
            m_ccHits.push_back({tx, pwY, pTileW, 48.f * scale, pHits[i]});
        }
    }

    // GNOME-style Inline Expandable Drawer
    const std::string& expKey = !m_ccExpanded.empty() ? m_ccExpanded : m_ccLastExpanded;
    if (expEase > 0.01f && !expKey.empty() && expH > 10.f) {
        float exY = by + (expTop ? 132.f * scale : (expKey == "display" ? 270.f * scale : 342.f * scale));
        drawGlass(bx, exY, pw, expH, 20.f * scale, expEase);
        float iy = exY + 12.f * scale;
        auto drawExpItem = [&](const std::string& label, const std::string& hitId, bool active) {
            if (active) {
                SGLTex hi = g_texCache.getSolidPill(static_cast<int>(pw - 20.f * scale), static_cast<int>(24.f * scale), 8.f * scale, 0.04f, 0.52f, 1.f, 0.85f);
                if (hi.id) g_glassEngine.drawTextureQuad(hi.id, bx + 10.f * scale, iy, pw - 20.f * scale, 24.f * scale, fbW, fbH, expEase);
            }
            SGLTex t = g_texCache.getText((active ? "✓ " : "   ") + label, "SF Pro Text Medium 9", 1, 1, 1, 0.95f, false);
            if (t.id) g_glassEngine.drawTextureQuad(t.id, bx + 14.f * scale, iy + (24.f * scale - t.h) * 0.5f, std::min(pw - 28.f * scale, (float)t.w), (float)t.h, fbW, fbH, expEase);
            m_ccHits.push_back({bx + 10.f * scale, iy, pw - 20.f * scale, 24.f * scale, hitId});
            iy += 26.f * scale;
        };
        if (expKey == "net") {
            SGLTex h = g_texCache.getText("WI-FI NETWORKS", "SF Pro Text Bold 8", 1, 1, 1, 0.58f, false);
            if (h.id) g_glassEngine.drawTextureQuad(h.id, bx + 14.f * scale, iy, (float)h.w, (float)h.h, fbW, fbH, expEase);
            iy += 18.f * scale;
            for (size_t i = 0; i < snap.wifiNets.size() && i < 4; ++i) {
                drawExpItem(snap.wifiNets[i].ssid + " (" + std::to_string(snap.wifiNets[i].signal) + "%)", "cc_wifi:" + std::to_string(i), snap.wifiNets[i].active);
            }
            drawExpItem("Network Settings ›", "open_net", false);
        } else if (expKey == "bt") {
            SGLTex h = g_texCache.getText("BLUETOOTH DEVICES", "SF Pro Text Bold 8", 1, 1, 1, 0.58f, false);
            if (h.id) g_glassEngine.drawTextureQuad(h.id, bx + 14.f * scale, iy, (float)h.w, (float)h.h, fbW, fbH, expEase);
            iy += 18.f * scale;
            for (size_t i = 0; i < snap.btDevices.size() && i < 4; ++i) {
                drawExpItem(snap.btDevices[i].name, "cc_bt:" + std::to_string(i), snap.btDevices[i].connected);
            }
            drawExpItem("Bluetooth Settings ›", "open_bt", false);
        } else if (expKey == "sound") {
            SGLTex h1 = g_texCache.getText("OUTPUT", "SF Pro Text Bold 8", 1, 1, 1, 0.58f, false);
            if (h1.id) g_glassEngine.drawTextureQuad(h1.id, bx + 14.f * scale, iy, (float)h1.w, (float)h1.h, fbW, fbH, expEase);
            iy += 18.f * scale;
            for (size_t i = 0; i < snap.audioSinks.size() && i < 3; ++i) {
                drawExpItem(snap.audioSinks[i].desc, "cc_sink:" + std::to_string(i), snap.audioSinks[i].isDefault);
            }
            SGLTex h2 = g_texCache.getText("INPUT", "SF Pro Text Bold 8", 1, 1, 1, 0.58f, false);
            if (h2.id) g_glassEngine.drawTextureQuad(h2.id, bx + 14.f * scale, iy + 4.f * scale, (float)h2.w, (float)h2.h, fbW, fbH, expEase);
            iy += 22.f * scale;
            for (size_t i = 0; i < snap.audioSources.size() && i < 2; ++i) {
                drawExpItem(snap.audioSources[i].desc, "cc_src:" + std::to_string(i), snap.audioSources[i].isDefault);
            }
            drawExpItem("Sound Settings ›", "open_sound", false);
        } else if (expKey == "display") {
            drawExpItem("Scale 1.0x (Native)", "cc_scale:1.0", false);
            drawExpItem("Scale 1.25x", "cc_scale:1.25", false);
            drawExpItem("Display Settings ›", "open_disp", false);
        }
    }
}

void CShellOverlay::drawDropdownMenu(PHLMONITOR pMonitor, int fbW, int fbH, float scale) {
    m_menuHits.clear();
    m_submenuHits.clear();
    const float ease = easeOutCubic(m_menuVis);

    if (m_activeAppMenu.rfind("appmenu:", 0) == 0) {
        size_t menuIdx = 0;
        try { menuIdx = std::stoul(m_activeAppMenu.substr(8)); } catch (...) { return; }
        if (menuIdx >= m_activeMenus.size()) return;
        const auto& items = m_activeMenus[menuIdx].items;
        if (items.empty()) return;

        float maxTW = 140.0f * scale;
        for (const auto& it : items) {
            if (it.isSep) continue;
            SGLTex t = g_texCache.getText(it.label, "SF Pro Text Medium 10", 1, 1, 1, 0.96f, false);
            float rw = static_cast<float>(t.w);
            if (!it.shortcut.empty()) {
                SGLTex st = g_texCache.getText(it.shortcut, "SF Pro Text 9", 1, 1, 1, 0.6f, false);
                rw += static_cast<float>(st.w) + 20.0f * scale;
            } else if (it.hasSubmenu) {
                rw += 16.0f * scale;
            }
            maxTW = std::max(maxTW, rw);
        }
        const float mw = std::clamp(maxTW + 52.0f * scale, 210.0f * scale, 340.0f * scale);
        float mh = 12.0f * scale;
        for (const auto& it : items) mh += it.isSep ? (9.0f * scale) : (26.0f * scale);

        const float mx = std::clamp(m_menuPopupX * scale, 8.0f * scale, static_cast<float>(fbW) - mw - 8.0f * scale);
        const float my = m_menuPopupY * scale - 6.0f * scale * (1.0f - ease);

        SGlassParams gp;
        gp.x = mx; gp.y = my; gp.w = mw; gp.h = mh;
        gp.radii = {14.f * scale, 14.f * scale, 14.f * scale, 14.f * scale};
        gp.tintColor = m_cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
        gp.tintAmount = m_cfg.glassTint; gp.bezel = m_cfg.glassBezel * scale; gp.thickness = m_cfg.glassThickness * scale;
        gp.ior = m_cfg.glassIor; gp.dispersion = m_cfg.glassDispersion; gp.frost = m_cfg.glassFrost * scale; gp.rim = m_cfg.glassRim;
        gp.saturation = m_cfg.glassSaturation; gp.glassPad = 10.f * scale; gp.shadowAmt = m_cfg.glassShadow; gp.opacity = ease;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);

        const float localMX = static_cast<float>((m_mousePos.x - pMonitor->m_position.x) * scale);
        const float localMY = static_cast<float>((m_mousePos.y - pMonitor->m_position.y) * scale);

        float cy = my + 6.0f * scale;
        float subY = cy;
        for (size_t i = 0; i < items.size(); ++i) {
            const auto& it = items[i];
            if (it.isSep) {
                SGLTex sep = g_texCache.getSolidPill(static_cast<int>(mw - 20), 1, 0.f, 1, 1, 1, 0.16f);
                if (sep.id) g_glassEngine.drawTextureQuad(sep.id, mx + 10, cy + 4.f * scale, mw - 20, 1, fbW, fbH, ease);
                cy += 9.0f * scale;
                continue;
            }
            bool hov = it.enabled && (localMX >= mx && localMX <= mx + mw && localMY >= cy && localMY <= cy + 26.f * scale);
            if (hov) {
                SGLTex hi = g_texCache.getSolidPill(static_cast<int>(mw - 12), static_cast<int>(24.f * scale), 7.f, 0.04f, 0.52f, 1.f, 0.85f);
                if (hi.id) g_glassEngine.drawTextureQuad(hi.id, mx + 6, cy + 1.f * scale, mw - 12, 24.f * scale, fbW, fbH, ease);
                if (it.hasSubmenu && !it.children.empty()) {
                    m_hoveredSubIdx = static_cast<int>(i);
                    subY = cy;
                }
            }
            const float ta = it.enabled ? 0.96f : 0.38f;
            SGLTex txt = g_texCache.getText(it.label, "SF Pro Text Medium 10", 1, 1, 1, ta, false);
            if (txt.id) {
                g_glassEngine.drawTextureQuad(txt.id, mx + 14, cy + (26.f * scale - txt.h) * 0.5f, static_cast<float>(txt.w), static_cast<float>(txt.h), fbW, fbH, ease);
            }
            if (it.hasSubmenu) {
                SGLTex arr = g_texCache.getText("›", "SF Pro Text Bold 11", 1, 1, 1, ta * 0.85f, false);
                if (arr.id) g_glassEngine.drawTextureQuad(arr.id, mx + mw - 16.f * scale - arr.w, cy + (26.f * scale - arr.h) * 0.5f, static_cast<float>(arr.w), static_cast<float>(arr.h), fbW, fbH, ease);
            } else if (!it.shortcut.empty()) {
                SGLTex st = g_texCache.getText(it.shortcut, "SF Pro Text 9", 1, 1, 1, ta * 0.62f, false);
                if (st.id) g_glassEngine.drawTextureQuad(st.id, mx + mw - 14.f * scale - st.w, cy + (26.f * scale - st.h) * 0.5f, static_cast<float>(st.w), static_cast<float>(st.h), fbW, fbH, ease);
            }
            if (it.enabled) {
                m_menuHits.push_back({mx, cy, mw, 26.f * scale, "live:" + std::to_string(menuIdx) + ":" + std::to_string(i)});
            }
            cy += 26.0f * scale;
        }

        if (m_hoveredSubIdx >= 0 && static_cast<size_t>(m_hoveredSubIdx) < items.size() &&
            items[m_hoveredSubIdx].hasSubmenu && !items[m_hoveredSubIdx].children.empty()) {
            const auto& subs = items[m_hoveredSubIdx].children;
            const float smw = 220.0f * scale;
            float smh = 12.0f * scale;
            for (const auto& sit : subs) smh += sit.isSep ? (9.0f * scale) : (26.0f * scale);
            float smx = mx + mw + 4.0f * scale;
            if (smx + smw > static_cast<float>(fbW) - 8.0f * scale) smx = mx - smw - 4.0f * scale;
            float smy = std::clamp(subY - 6.0f * scale, 34.0f * scale, static_cast<float>(fbH) - smh - 8.0f * scale);

            SGlassParams sgp = gp;
            sgp.x = smx; sgp.y = smy; sgp.w = smw; sgp.h = smh;
            g_glassEngine.drawGlassCard(sgp, fbW, fbH);

            float scy = smy + 6.0f * scale;
            for (size_t j = 0; j < subs.size(); ++j) {
                const auto& sit = subs[j];
                if (sit.isSep) {
                    SGLTex sep = g_texCache.getSolidPill(static_cast<int>(smw - 20), 1, 0.f, 1, 1, 1, 0.16f);
                    if (sep.id) g_glassEngine.drawTextureQuad(sep.id, smx + 10, scy + 4.f * scale, smw - 20, 1, fbW, fbH, ease);
                    scy += 9.0f * scale;
                    continue;
                }
                bool shov = sit.enabled && (localMX >= smx && localMX <= smx + smw && localMY >= scy && localMY <= scy + 26.f * scale);
                if (shov) {
                    SGLTex hi = g_texCache.getSolidPill(static_cast<int>(smw - 12), static_cast<int>(24.f * scale), 7.f, 0.04f, 0.52f, 1.f, 0.85f);
                    if (hi.id) g_glassEngine.drawTextureQuad(hi.id, smx + 6, scy + 1.f * scale, smw - 12, 24.f * scale, fbW, fbH, ease);
                }
                SGLTex txt = g_texCache.getText(sit.label, "SF Pro Text Medium 10", 1, 1, 1, sit.enabled ? 0.96f : 0.38f, false);
                if (txt.id) {
                    g_glassEngine.drawTextureQuad(txt.id, smx + 14, scy + (26.f * scale - txt.h) * 0.5f, static_cast<float>(txt.w), static_cast<float>(txt.h), fbW, fbH, ease);
                }
                if (sit.enabled) {
                    m_submenuHits.push_back({smx, scy, smw, 26.f * scale, "livesub:" + std::to_string(menuIdx) + ":" + std::to_string(m_hoveredSubIdx) + ":" + std::to_string(j)});
                }
                scy += 26.0f * scale;
            }
        }
        return;
    }

    const auto items = currentMenuItems();
    const float mw = 232.0f * scale;
    float mh = 12.0f * scale;
    for (const auto& it : items) mh += it.isSep ? (9.0f * scale) : (26.0f * scale);

    const float mx = m_menuPopupX * scale;
    const float my = m_menuPopupY * scale - 6.0f * scale * (1.0f - ease);

    SGlassParams gp;
    gp.x = mx; gp.y = my; gp.w = mw; gp.h = mh;
    gp.radii = {14.f * scale, 14.f * scale, 14.f * scale, 14.f * scale};
    gp.tintColor = m_cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    gp.tintAmount = m_cfg.glassTint; gp.bezel = m_cfg.glassBezel * scale; gp.thickness = m_cfg.glassThickness * scale;
    gp.ior = m_cfg.glassIor; gp.dispersion = m_cfg.glassDispersion; gp.frost = m_cfg.glassFrost * scale; gp.rim = m_cfg.glassRim;
    gp.saturation = m_cfg.glassSaturation; gp.glassPad = 10.f * scale; gp.shadowAmt = m_cfg.glassShadow; gp.opacity = ease;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);
    float menuInk = g_glassEngine.adaptiveInk("menu_popup", mx, my, mw, mh, fbW, fbH, gp.tintColor, m_cfg.glassTint);

    const float localMX = static_cast<float>((m_mousePos.x - pMonitor->m_position.x) * scale);
    const float localMY = static_cast<float>((m_mousePos.y - pMonitor->m_position.y) * scale);

    float cy = my + 6.0f * scale;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        if (it.isSep) {
            SGLTex sep = g_texCache.getSolidPill(static_cast<int>(mw - 20), 1, 0.f, 1, 1, 1, 0.16f);
            if (sep.id) g_glassEngine.drawTextureQuad(sep.id, mx + 10, cy + 4.f * scale, mw - 20, 1, fbW, fbH, ease);
            cy += 9.0f * scale;
            continue;
        }
        bool hov = (localMX >= mx && localMX <= mx + mw && localMY >= cy && localMY <= cy + 26.f * scale);
        if (hov) {
            SGLTex hi = g_texCache.getSolidPill(static_cast<int>(mw - 12), static_cast<int>(24.f * scale), 7.f, 0.04f, 0.52f, 1.f, 0.85f);
            if (hi.id) g_glassEngine.drawTextureQuad(hi.id, mx + 6, cy + 1.f * scale, mw - 12, 24.f * scale, fbW, fbH, ease);
        }
        SGLTex txt = g_texCache.getText(it.label, "SF Pro Text Medium 10", 1, 1, 1, 0.96f, false);
        if (txt.id) {
            g_glassEngine.drawTextureQuad(txt.id, mx + 14, cy + (26.f * scale - txt.h) * 0.5f, static_cast<float>(txt.w), static_cast<float>(txt.h), fbW, fbH, ease);
        }
        m_menuHits.push_back({mx, cy, mw, 26.f * scale, it.cmd});
        cy += 26.0f * scale;
    }
}

void CShellOverlay::onMouseMove(Vector2D pos) {
    m_mousePos = pos;
    auto mon = Desktop::focusState()->monitor();
    if (!mon) return;
    if (m_lockScreen.isLocked()) {
        m_lockScreen.onMouseMove(static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale),
                                 static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale));
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_powerMenu.isOpen()) {
        m_powerMenu.onMouseMove(static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale),
                                static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale));
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_capture.isOpen()) {
        m_capture.onMouseMove(static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale),
                              static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale));
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_barVis > 0.5f && (m_appleMenuOpen || m_activeAppMenu.rfind("appmenu:", 0) == 0 ||
        m_activeAppMenu == "file" || m_activeAppMenu == "edit" || m_activeAppMenu == "view" ||
        m_activeAppMenu == "window" || m_activeAppMenu == "help")) {
        const float lmx = static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale);
        const float lmy = static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale);
        if (lmy <= m_cfg.barHeight * mon->m_scale) {
            for (const auto& h : m_barHits) {
                if (lmx >= h.x && lmx <= h.x + h.w && lmy >= h.y && lmy <= h.y + h.h) {
                    if (h.id == "apple" && !m_appleMenuOpen) {
                        closePopups();
                        m_appleMenuOpen = true;
                        m_menuPopupX = 14.f;
                        m_menuPopupY = 34.f;
                    } else if (h.id.rfind("appmenu:", 0) == 0 && m_activeAppMenu != h.id) {
                        closePopups();
                        m_activeAppMenu = h.id;
                        m_menuPopupX = h.x / mon->m_scale;
                        m_menuPopupY = 34.f;
                        try {
                            size_t idx = std::stoul(h.id.substr(8));
                            if (m_cachedAppMenu.isLive && idx < m_cachedAppMenu.menus.size()) {
                                m_appMenu.requestAboutToShow(m_cachedAppMenu.menus[idx].id);
                            }
                        } catch (...) {}
                    } else if (h.id.rfind("menu:", 0) == 0 && m_activeAppMenu != h.id.substr(5)) {
                        closePopups();
                        m_activeAppMenu = h.id.substr(5);
                        m_menuPopupX = h.x / mon->m_scale;
                        m_menuPopupY = 34.f;
                    }
                    break;
                }
            }
        }
    }
    if (m_dockPressIdx >= 0) {
        const float mx = static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale);
        const float my = static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale);
        if (!m_dockDragging && std::hypot(mx - m_dockPressX, my - m_dockPressY) >= 8.0f * mon->m_scale) {
            m_dockDragging = true;
            g_pHyprRenderer->setCursorFromName("grabbing", true);
            m_pointerCursor = true;
        }
        if (m_dockDragging) {
            m_dockDragCurX = mx;
            int target = -1;
            float bestD = 1e9f;
            for (const auto& hit : m_dockHits) {
                size_t hi = static_cast<size_t>(std::stoul(hit.id));
                if (hi >= m_pinned.size()) continue;
                float d = std::abs(mx - (hit.x + hit.w * 0.5f));
                if (d < bestD) { bestD = d; target = static_cast<int>(hi); }
            }
            if (target >= 0 && target != m_dockPressIdx && static_cast<size_t>(target) < m_pinned.size()) {
                int from = m_dockPressIdx, to = target;
                float stride = (m_cfg.dockIconSize + m_cfg.dockGap) * mon->m_scale;
                auto rotVec = [&](auto& v) {
                    if (from < to) std::rotate(v.begin() + from, v.begin() + from + 1, v.begin() + to + 1);
                    else std::rotate(v.begin() + to, v.begin() + from, v.begin() + from + 1);
                };
                rotVec(m_pinned);
                rotVec(m_iconScale);
                rotVec(m_iconBounce);
                rotVec(m_dotWidth);
                rotVec(m_iconOffX);
                if (from < to) {
                    for (int j = from; j < to; ++j) m_iconOffX[j] += stride;
                } else {
                    for (int j = to + 1; j <= from; ++j) m_iconOffX[j] -= stride;
                }
                m_dockPressIdx = to;
            }
            g_pHyprRenderer->setCursorFromName("grabbing", true);
            m_pointerCursor = true;
            g_pHyprRenderer->damageMonitor(mon);
            return;
        }
    }
    if (m_settings.isOpen()) {
        const float mx = static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale);
        const float my = static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale);
        if (m_settings.onMouseMove(m_cfg, mx, my)) {
            g_pHyprRenderer->damageMonitor(mon);
            return;
        }
    }
    if (m_dragSlider != 0 && m_controlCenterOpen) {
        const float scale = mon->m_scale;
        const float pw = 336.0f * scale;
        const float bx = static_cast<float>(mon->m_pixelSize.x) - pw - 14.0f * scale;
        const float trW = pw - 28.f * scale;
        const float mx = static_cast<float>((pos.x - mon->m_position.x) * scale);
        int pct = std::clamp(static_cast<int>(((mx - (bx + 14.f)) / trW) * 100.f), 5, 100);
        if (m_dragSlider == 1) CSystemState::spawnDetached("brightnessctl set " + std::to_string(pct) + "%");
        else CSystemState::spawnDetached("wpctl set-volume @DEFAULT_AUDIO_SINK@ " + std::to_string(pct) + "%");
    }
    if (pos.y <= mon->m_position.y + 38 || pos.y >= mon->m_position.y + mon->m_size.y - 110 ||
        m_barVis > 0.01f || m_dockVis > 0.01f || m_controlCenterOpen || m_appleMenuOpen || !m_activeAppMenu.empty()) {
        g_pHyprRenderer->damageMonitor(mon);
    }
    bool overDockIcon = false;
    if (m_dockVis > 0.5f) {
        const float mx = static_cast<float>((pos.x - mon->m_position.x) * mon->m_scale);
        const float my = static_cast<float>((pos.y - mon->m_position.y) * mon->m_scale);
        for (const auto& hit : m_dockHits) {
            if (mx >= hit.x && mx <= hit.x + hit.w &&
                my >= hit.y && my <= hit.y + hit.h) {
                overDockIcon = true;
                break;
            }
        }
    }
    if (overDockIcon) {
        g_pHyprRenderer->setCursorFromName("pointer", true);
        m_pointerCursor = true;
    } else if (m_pointerCursor) {
        g_pHyprRenderer->setCursorFromName("left_ptr", true);
        m_pointerCursor = false;
    }
}

void CShellOverlay::onMouseAxis(Event::SCallbackInfo& info, IPointer::SAxisEvent e) {
    auto mon = Desktop::focusState()->monitor();
    if (!mon) return;
    if (m_lockScreen.isLocked()) { info.cancelled = true; return; }
    if (m_capture.isOpen()) {
        m_capture.onMouseAxis(static_cast<float>(e.delta));
        info.cancelled = true;
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_settings.isOpen()) {
        const float mx = static_cast<float>((m_mousePos.x - mon->m_position.x) * mon->m_scale);
        const float my = static_cast<float>((m_mousePos.y - mon->m_position.y) * mon->m_scale);
        if (m_settings.onMouseAxis(mx, my, static_cast<float>(e.delta))) {
            info.cancelled = true;
            g_pHyprRenderer->damageMonitor(mon);
            return;
        }
    }
    if (m_barVis > 0.5f && m_mousePos.y <= mon->m_position.y + 30) {
        if (e.delta < 0) CSystemState::spawnDetached("wpctl set-volume -l 1.0 @DEFAULT_AUDIO_SINK@ 5%+");
        else CSystemState::spawnDetached("wpctl set-volume @DEFAULT_AUDIO_SINK@ 5%-");
        info.cancelled = true;
    }
}

void CShellOverlay::onMouseButton(Event::SCallbackInfo& info, IPointer::SButtonEvent e) {
    auto mon = Desktop::focusState()->monitor();
    if (!mon) return;
    const float scale = mon->m_scale;
    const float mx = static_cast<float>((m_mousePos.x - mon->m_position.x) * scale);
    const float my = static_cast<float>((m_mousePos.y - mon->m_position.y) * scale);
    const bool pressed = (e.state == WL_POINTER_BUTTON_STATE_PRESSED);
    if (m_lockScreen.isLocked()) {
        info.cancelled = true;
        m_lockScreen.onMouseButton(mx, my, pressed);
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_powerMenu.isOpen()) {
        info.cancelled = true;
        m_powerMenu.onMouseButton(mx, my, pressed);
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_capture.isOpen()) {
        info.cancelled = true;
        bool shiftHeld = g_pInputManager && (g_pInputManager->getModsFromAllKBs() & Input::eKeyboardModifiers::HL_MODIFIER_SHIFT);
        m_capture.onMouseButton(g_sysState.snapshot(), mx, my, static_cast<int>(e.button), pressed, shiftHeld);
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_settings.isOpen()) {
        const float mx = static_cast<float>((m_mousePos.x - mon->m_position.x) * mon->m_scale);
        const float my = static_cast<float>((m_mousePos.y - mon->m_position.y) * mon->m_scale);
        if (m_settings.onMouseButton(m_cfg, g_sysState.snapshot(), mx, my, e.state == WL_POINTER_BUTTON_STATE_PRESSED)) {
            info.cancelled = true;
            g_pHyprRenderer->damageMonitor(mon);
            return;
        }
    }
    const float pmx = static_cast<float>((m_mousePos.x - mon->m_position.x) * mon->m_scale);
    const float pmy = static_cast<float>((m_mousePos.y - mon->m_position.y) * mon->m_scale);
    if (m_notifPanel.onMouseButton(m_cfg, m_notifs, pmx, pmy, e.state == WL_POINTER_BUTTON_STATE_PRESSED)) {
        info.cancelled = true;
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (m_cfg.showWidgets && !m_hasWindows && m_widgets.onMouseButton(pmx, pmy, e.state == WL_POINTER_BUTTON_STATE_PRESSED)) {
        info.cancelled = true;
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }
    if (e.state != WL_POINTER_BUTTON_STATE_PRESSED) {
        m_dragSlider = 0;
        if (m_dockPressIdx >= 0) {
            info.cancelled = true;
            int idx = m_dockPressIdx;
            bool wasDragging = m_dockDragging;
            m_dockPressIdx = -1;
            m_dockDragging = false;
            if (wasDragging) {
                for (const auto& hit : m_dockHits) {
                    if (hit.id == std::to_string(idx) && static_cast<size_t>(idx) < m_iconOffX.size()) {
                        float slotCenter = hit.x + hit.w * 0.5f;
                        m_iconOffX[idx] = std::clamp(m_dockDragCurX - slotCenter, -240.f * mon->m_scale, 240.f * mon->m_scale);
                        break;
                    }
                }
                saveDockOrder();
                g_pHyprRenderer->setCursorFromName("pointer", true);
                m_pointerCursor = true;
            } else {
                activateDockItem(static_cast<size_t>(idx), 272, mon);
            }
            g_pHyprRenderer->damageMonitor(mon);
        }
        return;
    }

    auto hitTest = [&](const std::vector<SRectHit>& list, std::string& outId) {
        for (const auto& h : list) {
            if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
                outId = h.id;
                return true;
            }
        }
        return false;
    };

    auto activateAppEntry = [&](const SAppMenuEntry& ent) {
        if (!ent.shellCmd.empty()) {
            if (ent.shellCmd == "internal:dark") { m_cfg.darkMode = !m_cfg.darkMode; m_cfg.save(); }
            else if (ent.shellCmd == "internal:settings") toggleSettings();
            else CSystemState::spawnDetached(ent.shellCmd);
        } else {
            m_appMenu.activateEntry(ent);
        }
    };

    std::string id;
    if (!m_activeAppMenu.empty() && m_activeAppMenu.rfind("appmenu:", 0) == 0 && hitTest(m_submenuHits, id)) {
        info.cancelled = true;
        if (id.rfind("livesub:", 0) == 0) {
            size_t p1 = id.find(':', 8), p2 = (p1 != std::string::npos) ? id.find(':', p1 + 1) : std::string::npos;
            if (p1 != std::string::npos && p2 != std::string::npos) {
                try {
                    size_t mi = std::stoul(id.substr(8, p1 - 8));
                    size_t ii = std::stoul(id.substr(p1 + 1, p2 - p1 - 1));
                    size_t si = std::stoul(id.substr(p2 + 1));
                    if (mi < m_activeMenus.size() && ii < m_activeMenus[mi].items.size() &&
                        si < m_activeMenus[mi].items[ii].children.size()) {
                        activateAppEntry(m_activeMenus[mi].items[ii].children[si]);
                    }
                } catch (...) {}
            }
        }
        closePopups();
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }

    if ((m_appleMenuOpen || !m_activeAppMenu.empty()) && hitTest(m_menuHits, id)) {
        info.cancelled = true;
        if (id.rfind("live:", 0) == 0) {
            size_t p1 = id.find(':', 5);
            if (p1 != std::string::npos) {
                try {
                    size_t mi = std::stoul(id.substr(5, p1 - 5));
                    size_t ii = std::stoul(id.substr(p1 + 1));
                    if (mi < m_activeMenus.size() && ii < m_activeMenus[mi].items.size()) {
                        activateAppEntry(m_activeMenus[mi].items[ii]);
                    }
                } catch (...) {}
            }
            closePopups();
            g_pHyprRenderer->damageMonitor(mon);
            return;
        }
        closePopups();
        if (id == "internal:dark") { m_cfg.darkMode = !m_cfg.darkMode; m_cfg.save(); }
        else if (id == "internal:settings") toggleSettings();
        else if (id == "internal:about") { m_settings.openTab(9); }
        else if (id == "internal:capture") { openCapture(ECaptureStartMode::Default); }
        else if (id == "internal:record") { toggleRecord(); }
        else if (id == "internal:colorpicker") { openCapture(ECaptureStartMode::ColorPicker); }
        else if (id == "internal:recordly") { CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-capture --recordly"); }
        else if (id == "internal:lock") { lockScreen(); }
        else if (id == "internal:power:suspend") { lockScreen(); CSystemState::spawnDetached("systemctl suspend"); }
        else if (id == "internal:power:logout") { m_powerMenu.openConfirm(EPowerAction::Logout); }
        else if (id == "internal:power:reboot") { m_powerMenu.openConfirm(EPowerAction::Reboot); }
        else if (id == "internal:power:shutdown") { m_powerMenu.openConfirm(EPowerAction::Shutdown); }
        else CSystemState::spawnDetached(id);
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }

    if (m_controlCenterOpen && hitTest(m_ccHits, id)) {
        info.cancelled = true;
        if (id == "wifi") {
            auto s = g_sysState.snapshot();
            CSystemState::spawnDetached(s.wifiEnabled ? "nmcli radio wifi off" : "nmcli radio wifi on");
        } else if (id == "bt") {
            auto s = g_sysState.snapshot();
            CSystemState::spawnDetached(s.btEnabled ? "bluetoothctl power off" : "bluetoothctl power on");
        } else if (id == "exp_net") { m_ccExpanded = (m_ccExpanded == "net" ? "" : "net"); }
        else if (id == "exp_bt") { m_ccExpanded = (m_ccExpanded == "bt" ? "" : "bt"); }
        else if (id == "exp_sound") { m_ccExpanded = (m_ccExpanded == "sound" ? "" : "sound"); }
        else if (id == "exp_display") { m_ccExpanded = (m_ccExpanded == "display" ? "" : "display"); }
        else if (id.rfind("cc_sink:", 0) == 0) {
            size_t idx = std::stoul(id.substr(8));
            auto s = g_sysState.snapshot();
            if (idx < s.audioSinks.size()) {
                std::string sn = s.audioSinks[idx].name;
                CSystemState::spawnDetached("pactl set-default-sink '" + sn + "'; for i in $(pactl list short sink-inputs | awk '{print $1}'); do pactl move-sink-input \"$i\" '" + sn + "'; done");
                g_sysState.triggerPoll();
            }
        } else if (id.rfind("cc_src:", 0) == 0) {
            size_t idx = std::stoul(id.substr(7));
            auto s = g_sysState.snapshot();
            if (idx < s.audioSources.size()) {
                CSystemState::spawnDetached("pactl set-default-source '" + s.audioSources[idx].name + "'");
                g_sysState.triggerPoll();
            }
        } else if (id.rfind("cc_bt:", 0) == 0) {
            size_t idx = std::stoul(id.substr(6));
            auto s = g_sysState.snapshot();
            if (idx < s.btDevices.size()) {
                CSystemState::spawnDetached(std::string("bluetoothctl ") + (s.btDevices[idx].connected ? "disconnect " : "connect ") + s.btDevices[idx].mac);
                g_sysState.triggerPoll();
            }
        } else if (id.rfind("cc_wifi:", 0) == 0) {
            size_t idx = std::stoul(id.substr(8));
            auto s = g_sysState.snapshot();
            if (idx < s.wifiNets.size()) {
                std::string ssid = s.wifiNets[idx].ssid;
                CSystemState::spawnDetached("nmcli dev wifi connect '" + ssid + "' || { P=$(zenity --password --title='Wi-Fi: " + ssid + "'); [ -n \"$P\" ] && nmcli dev wifi connect '" + ssid + "' password \"$P\"; }");
                g_sysState.triggerPoll();
            }
        } else if (id.rfind("cc_scale:", 0) == 0) {
            std::string mname = "eDP-1";
            if (mon) mname = mon->m_name;
            CSystemState::spawnDetached("hyprctl keyword monitor \"" + mname + ",preferred,auto," + id.substr(9) + "\"");
        } else if (id == "open_net") { closePopups(); m_settings.openTab(0); }
        else if (id == "open_bt") { closePopups(); m_settings.openTab(1); }
        else if (id == "open_sound") { closePopups(); m_settings.openTab(2); }
        else if (id == "open_disp") { closePopups(); m_settings.openTab(3); }
        else if (id == "dark") {
            m_cfg.darkMode = !m_cfg.darkMode;
            m_cfg.save();
        } else if (id == "prev") CSystemState::spawnDetached("playerctl previous");
        else if (id == "play") CSystemState::spawnDetached("playerctl play-pause");
        else if (id == "next") CSystemState::spawnDetached("playerctl next");
        else if (id == "mission") { closePopups(); CSystemState::spawnDetached("hyprctl dispatch hyprexpo:expo toggle || hyprctl dispatch hymission:toggle"); }
        else if (id == "shot") { openCapture(ECaptureStartMode::Default); }
        else if (id == "pwr_lock") { lockScreen(); }
        else if (id == "pwr_sleep") { lockScreen(); CSystemState::spawnDetached("systemctl suspend"); }
        else if (id == "pwr_logout") { closePopups(); m_powerMenu.openConfirm(EPowerAction::Logout); }
        else if (id == "pwr_reboot") { closePopups(); m_powerMenu.openConfirm(EPowerAction::Reboot); }
        else if (id == "pwr_shutdown") { closePopups(); m_powerMenu.openConfirm(EPowerAction::Shutdown); }
        else if (id == "bri_slider") m_dragSlider = 1;
        else if (id == "vol_slider") m_dragSlider = 2;
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }

    if (m_barVis > 0.5f && hitTest(m_barHits, id)) {
        info.cancelled = true;
        if (id == "apple") toggleAppleMenu();
        else if (id == "cc") toggleControlCenter();
        else if (id == "notif") toggleNotifPanel();
        else if (id.rfind("ws:", 0) == 0) {
            std::string ws = id.substr(3);
            CSystemState::spawnDetached("hyprctl dispatch 'hl.dsp.focus({ workspace = \"" + ws + "\" })'");
        }
        else if (id == "spotlight") { closePopups(); CSystemState::spawnDetached("vicinae toggle || rofi -show drun || wofi --show drun || fuzzel"); }
        else if (id == "stop_rec") { closePopups(); CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-capture --stop-record"); g_sysState.triggerPoll(); }
        else if (id == "kb") { closePopups(); CSystemState::hyprDispatch("switchxkblayout", "all next"); }
        else if (id.rfind("appmenu:", 0) == 0) {
            bool same = (m_activeAppMenu == id);
            closePopups();
            if (!same) {
                m_activeAppMenu = id;
                m_menuPopupX = mx / scale - 10.f;
                for (const auto& bh : m_barHits) {
                    if (bh.id == id) { m_menuPopupX = bh.x / scale; break; }
                }
                m_menuPopupY = 34.f;
                try {
                    size_t idx = std::stoul(id.substr(8));
                    if (m_cachedAppMenu.isLive && idx < m_cachedAppMenu.menus.size()) {
                        m_appMenu.requestAboutToShow(m_cachedAppMenu.menus[idx].id);
                    }
                } catch (...) {}
            }
        }
        else if (id.rfind("menu:", 0) == 0) {
            std::string key = id.substr(5);
            bool same = (m_activeAppMenu == key);
            closePopups();
            if (!same) { m_activeAppMenu = key; m_menuPopupX = mx / scale - 10.f; m_menuPopupY = 34.f; }
        }
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }

    if (m_dockVis > 0.5f && hitTest(m_dockHits, id)) {
        info.cancelled = true;
        size_t idx = static_cast<size_t>(std::stoul(id));
        if (e.button == 272 && idx < m_pinned.size()) {
            m_dockPressIdx = static_cast<int>(idx);
            m_dockDragging = false;
            m_dockPressX = mx;
            m_dockPressY = my;
            m_dockDragCurX = mx;
            g_pHyprRenderer->damageMonitor(mon);
            return;
        }
        activateDockItem(idx, static_cast<int>(e.button), mon);
        g_pHyprRenderer->damageMonitor(mon);
        return;
    }

    if (m_controlCenterOpen || m_appleMenuOpen || !m_activeAppMenu.empty()) {
        closePopups();
        g_pHyprRenderer->damageMonitor(mon);
    }
}

void CShellOverlay::saveDockOrder() const {
    const std::string dir = CSystemState::homeDir() + "/.config/goldengate";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream out(dir + "/dock.conf");
    if (!out.is_open()) return;
    out << "# Name|IconPath|MatchClass|LaunchCmd\n";
    for (const auto& item : m_pinned) {
        out << item.name << "|" << item.iconPath << "|" << item.matchClass << "|" << item.launchCmd << "\n";
    }
}

void CShellOverlay::activateDockItem(size_t idx, int button, PHLMONITOR mon) {
    auto items = buildDockList();
    if (idx >= items.size()) return;
    const auto& item = items[idx];

    // Right-click (BTN_RIGHT = 273) -> context menu
    if (button == 273 && !item.matchClass.empty()) {
        closePopups();
        m_activeAppMenu = "dock";
        m_dockContextClass = item.matchClass;
        m_dockContextCmd = item.launchCmd;
        const float scale = mon->m_scale;
        const float mx = static_cast<float>((m_mousePos.x - mon->m_position.x) * scale);
        m_menuPopupX = std::clamp(mx / scale - 90.f, 12.f, static_cast<float>(mon->m_size.x) - 244.f);
        m_menuPopupY = static_cast<float>(mon->m_size.y) - 160.f;
        return;
    }

    bool focused = false;
    if (button != 274 && !item.matchClass.empty()) {
        for (const auto& w : Desktop::windowState()->windows()) {
            if (!validMapped(w)) continue;
            std::string cls = w->metadata().appID();
            for (char& c : cls) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (cls.find(item.matchClass) != std::string::npos) {
                Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
                focused = true;
                break;
            }
        }
    }
    if (focused) {
        if (idx < m_iconBounce.size()) m_iconBounce[idx] = SDockBounce{true, false, 0.0f, 0, 1, item.matchClass};
    } else if (!item.launchCmd.empty()) {
        if (idx < m_iconBounce.size()) m_iconBounce[idx] = SDockBounce{true, true, 0.0f, 0, 3, item.matchClass};
        CSystemState::spawnDetached(item.launchCmd);
    }
}
