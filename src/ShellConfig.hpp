#pragma once

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

struct SShellConfig {
    // Liquid Glass shader parameters
    float glassFrost = 12.0f;      // 0.0 .. 30.0
    float glassIor = 1.46f;        // 1.00 .. 2.20
    float glassBezel = 9.0f;       // 1.0 .. 24.0
    float glassThickness = 8.0f;   // 0.0 .. 24.0
    float glassDispersion = 0.028f;// 0.00 .. 0.25
    float glassRim = 0.52f;        // 0.00 .. 1.20
    float glassSaturation = 1.28f; // 0.50 .. 2.00
    float glassTint = 0.20f;       // 0.00 .. 0.85
    float glassShadow = 0.22f;     // 0.00 .. 0.80
    int glassTintPreset = 0;       // 0=Neutral, 1=Cool Ice, 2=Midnight Blue, 3=Warm Amber, 4=Rose Quartz, 5=Emerald
    bool darkMode = true;

    // Dock parameters
    int dockBgMode = 0;            // 0=Liquid Glass, 1=Frosted Solid, 2=Transparent
    float dockOpacity = 1.0f;      // 0.25 .. 1.00
    float dockTint = 0.20f;        // 0.00 .. 0.85
    bool dockAutohide = true;
    int autohideDelayMs = 250;     // 50 .. 1500
    float dockIconSize = 52.0f;    // 36 .. 72
    float dockHoverScale = 1.30f;  // 1.00 .. 1.65
    float dockHoverRadius = 115.0f;// 60 .. 200
    float dockGap = 6.0f;          // 2 .. 16
    float dockRadius = 22.0f;      // 8 .. 32
    bool dockShowDots = true;

    // Top Bar & Widgets & Notifications
    int barBgMode = 0;             // 0=None, 1=Liquid Glass, 2=Frosted Tint, 3=Floating Pills
    float barOpacity = 0.88f;      // 0.25 .. 1.00
    float barTint = 0.22f;         // 0.00 .. 0.85
    float barHeight = 30.0f;       // 26 .. 38
    bool barShowWeather = true;
    bool barAutohide = true;
    bool showWorkspaces = true;
    bool showWidgets = true;
    bool notifDnd = false;
    bool notifSound = true;
    static std::string defaultWallpaper() {
        const char* h = std::getenv("HOME");
        return std::string(h ? h : "") + "/.local/share/hyprland-ggate/wallpapers/MacGoldenGate-Dusk.png";
    }
    std::string wallpaperPath = defaultWallpaper();

    // Display & Input
    float winRounding = 16.0f;
    float winGaps = 6.0f;
    bool winShadows = true;
    bool winTrafficPill = true;
    bool vrrEnabled = false;
    float mouseSens = 0.0f;
    bool mouseFlatAccel = true;
    bool naturalScroll = false;
    int kbRepeatRate = 25;

    // Control Center & Runtime Toggles
    std::string ccControls = "wifi,nowplaying,record,focus,gaming,keepawake,nightshift,bluetooth,sound,display";
    bool nightShift = false;
    int nightShiftTemp = 4200;
    bool keepAwake = false;
    bool gameMode = false;
    bool gameModeAuto = true;
    bool airplaneMode = false;

    // Appearance & Dock
    int accentPreset = 0; // 0=Blue, 1=Purple, 2=Pink, 3=Red, 4=Orange, 5=Yellow, 6=Green, 7=Graphite
    bool showDock = true;
    bool showTopBar = true;
    bool dockShowLabels = true;
    bool dockShowTrash = true;
    bool dockBounce = true;

    // Menu Bar
    bool clock24h = true;
    bool barShowDate = true;
    bool barShowSeconds = false;
    bool weekStartsMonday = false;
    bool barShowBattery = true;
    bool barShowAppMenu = true;

    // Widgets & Weather
    float widgetScale = 1.0f;
    bool weatherFahrenheit = false;
    std::string weatherCustomCity;

    // Notifications & Sound
    bool notifBanners = true;
    bool notifScreenshot = true;
    bool uiSounds = false;

    // Lock Screen
    bool lockShowMedia = true;
    bool lockAlbumBg = true;
    int lockClockStyle = 0; // 0=Glass, 1=Classic, 2=Serif, 3=Thin

    // Input
    int kbRepeatDelay = 300;
    bool tpTapToClick = true;
    bool tpNaturalScroll = true;
    bool tpDisableWhileTyping = true;
    float tpScrollFactor = 1.0f;

    std::array<float, 3> accentRgb() const {
        switch (accentPreset) {
            case 1: return {0.69f, 0.32f, 0.87f}; // Purple
            case 2: return {1.00f, 0.22f, 0.37f}; // Pink
            case 3: return {1.00f, 0.27f, 0.23f}; // Red
            case 4: return {1.00f, 0.62f, 0.04f}; // Orange
            case 5: return {1.00f, 0.84f, 0.04f}; // Yellow
            case 6: return {0.19f, 0.82f, 0.35f}; // Green
            case 7: return {0.56f, 0.56f, 0.58f}; // Graphite
            default: return {0.04f, 0.52f, 1.00f}; // Blue
        }
    }

    void resetDefaults() {
        *this = SShellConfig{};
    }

    std::array<float, 4> tintRgb() const {
        if (!darkMode) {
            switch (glassTintPreset) {
                case 1: return {0.88f, 0.94f, 1.00f, 1.0f};
                case 2: return {0.78f, 0.86f, 0.98f, 1.0f};
                case 3: return {0.98f, 0.92f, 0.84f, 1.0f};
                case 4: return {0.98f, 0.88f, 0.92f, 1.0f};
                case 5: return {0.86f, 0.96f, 0.90f, 1.0f};
                default: return {0.95f, 0.96f, 0.99f, 1.0f};
            }
        }
        switch (glassTintPreset) {
            case 1: return {0.14f, 0.22f, 0.30f, 1.0f};
            case 2: return {0.10f, 0.16f, 0.32f, 1.0f};
            case 3: return {0.26f, 0.18f, 0.12f, 1.0f};
            case 4: return {0.26f, 0.14f, 0.20f, 1.0f};
            case 5: return {0.12f, 0.24f, 0.18f, 1.0f};
            default: return {0.16f, 0.18f, 0.24f, 1.0f};
        }
    }

    static std::string configPath() {
        const char* h = std::getenv("HOME");
        return std::string(h ? h : "") + "/.config/goldengate/settings.conf";
    }

    void load() {
        std::ifstream f(configPath());
        if (!f.is_open()) return;
        std::string line;
        while (std::getline(f, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            try {
                if (k == "glassFrost") glassFrost = std::clamp(std::stof(v), 0.0f, 30.0f);
                else if (k == "glassIor") glassIor = std::clamp(std::stof(v), 1.0f, 2.2f);
                else if (k == "glassBezel") glassBezel = std::clamp(std::stof(v), 1.0f, 24.0f);
                else if (k == "glassThickness") glassThickness = std::clamp(std::stof(v), 0.0f, 24.0f);
                else if (k == "glassDispersion") glassDispersion = std::clamp(std::stof(v), 0.0f, 0.25f);
                else if (k == "glassRim") glassRim = std::clamp(std::stof(v), 0.0f, 1.2f);
                else if (k == "glassSaturation") glassSaturation = std::clamp(std::stof(v), 0.5f, 2.0f);
                else if (k == "glassTint") glassTint = std::clamp(std::stof(v), 0.0f, 0.85f);
                else if (k == "glassShadow") glassShadow = std::clamp(std::stof(v), 0.0f, 0.8f);
                else if (k == "glassTintPreset") glassTintPreset = std::clamp(std::stoi(v), 0, 5);
                else if (k == "darkMode") darkMode = (v == "1" || v == "true");
                else if (k == "dockBgMode") dockBgMode = std::clamp(std::stoi(v), 0, 2);
                else if (k == "dockOpacity") dockOpacity = std::clamp(std::stof(v), 0.25f, 1.0f);
                else if (k == "dockTint") dockTint = std::clamp(std::stof(v), 0.0f, 0.85f);
                else if (k == "dockAutohide") dockAutohide = (v == "1" || v == "true");
                else if (k == "autohideDelayMs") autohideDelayMs = std::clamp(std::stoi(v), 50, 1500);
                else if (k == "dockIconSize") dockIconSize = std::clamp(std::stof(v), 36.0f, 72.0f);
                else if (k == "dockHoverScale") dockHoverScale = std::clamp(std::stof(v), 1.0f, 1.65f);
                else if (k == "dockHoverRadius") dockHoverRadius = std::clamp(std::stof(v), 60.0f, 200.0f);
                else if (k == "dockGap") dockGap = std::clamp(std::stof(v), 2.0f, 16.0f);
                else if (k == "dockRadius") dockRadius = std::clamp(std::stof(v), 8.0f, 32.0f);
                else if (k == "dockShowDots") dockShowDots = (v == "1" || v == "true");
                else if (k == "barBgMode") barBgMode = std::clamp(std::stoi(v), 0, 3);
                else if (k == "barOpacity") barOpacity = std::clamp(std::stof(v), 0.25f, 1.0f);
                else if (k == "barTint") barTint = std::clamp(std::stof(v), 0.0f, 0.85f);
                else if (k == "barHeight") barHeight = std::clamp(std::stof(v), 26.0f, 38.0f);
                else if (k == "barShowWeather") barShowWeather = (v == "1" || v == "true");
                else if (k == "barAutohide") barAutohide = (v == "1" || v == "true");
                else if (k == "showWorkspaces") showWorkspaces = (v == "1" || v == "true");
                else if (k == "showWidgets") showWidgets = (v == "1" || v == "true");
                else if (k == "notifDnd") notifDnd = (v == "1" || v == "true");
                else if (k == "notifSound") notifSound = (v == "1" || v == "true");
                else if (k == "wallpaperPath" && !v.empty()) wallpaperPath = v;
                else if (k == "winRounding") winRounding = std::clamp(std::stof(v), 0.0f, 28.0f);
                else if (k == "winGaps") winGaps = std::clamp(std::stof(v), 0.0f, 20.0f);
                else if (k == "winShadows") winShadows = (v == "1" || v == "true");
                else if (k == "winTrafficPill") winTrafficPill = (v == "1" || v == "true");
                else if (k == "vrrEnabled") vrrEnabled = (v == "1" || v == "true");
                else if (k == "mouseSens") mouseSens = std::clamp(std::stof(v), -1.0f, 1.0f);
                else if (k == "mouseFlatAccel") mouseFlatAccel = (v == "1" || v == "true");
                else if (k == "naturalScroll") naturalScroll = (v == "1" || v == "true");
                else if (k == "kbRepeatRate") kbRepeatRate = std::clamp(std::stoi(v), 15, 80);
                else if (k == "ccControls" && !v.empty()) ccControls = v;
                else if (k == "nightShift") nightShift = (v == "1" || v == "true");
                else if (k == "nightShiftTemp") nightShiftTemp = std::clamp(std::stoi(v), 2500, 6500);
                else if (k == "keepAwake") keepAwake = (v == "1" || v == "true");
                else if (k == "gameMode") gameMode = (v == "1" || v == "true");
                else if (k == "gameModeAuto") gameModeAuto = (v == "1" || v == "true");
                else if (k == "airplaneMode") airplaneMode = (v == "1" || v == "true");
                else if (k == "accentPreset") accentPreset = std::clamp(std::stoi(v), 0, 7);
                else if (k == "showDock") showDock = (v == "1" || v == "true");
                else if (k == "showTopBar") showTopBar = (v == "1" || v == "true");
                else if (k == "dockShowLabels") dockShowLabels = (v == "1" || v == "true");
                else if (k == "dockShowTrash") dockShowTrash = (v == "1" || v == "true");
                else if (k == "dockBounce") dockBounce = (v == "1" || v == "true");
                else if (k == "clock24h") clock24h = (v == "1" || v == "true");
                else if (k == "barShowDate") barShowDate = (v == "1" || v == "true");
                else if (k == "barShowSeconds") barShowSeconds = (v == "1" || v == "true");
                else if (k == "weekStartsMonday") weekStartsMonday = (v == "1" || v == "true");
                else if (k == "barShowBattery") barShowBattery = (v == "1" || v == "true");
                else if (k == "barShowAppMenu") barShowAppMenu = (v == "1" || v == "true");
                else if (k == "widgetScale") widgetScale = std::clamp(std::stof(v), 0.60f, 1.50f);
                else if (k == "weatherFahrenheit") weatherFahrenheit = (v == "1" || v == "true");
                else if (k == "weatherCustomCity") weatherCustomCity = v;
                else if (k == "notifBanners") notifBanners = (v == "1" || v == "true");
                else if (k == "notifScreenshot") notifScreenshot = (v == "1" || v == "true");
                else if (k == "uiSounds") uiSounds = (v == "1" || v == "true");
                else if (k == "lockShowMedia") lockShowMedia = (v == "1" || v == "true");
                else if (k == "lockAlbumBg") lockAlbumBg = (v == "1" || v == "true");
                else if (k == "lockClockStyle") lockClockStyle = std::clamp(std::stoi(v), 0, 3);
                else if (k == "kbRepeatDelay") kbRepeatDelay = std::clamp(std::stoi(v), 150, 800);
                else if (k == "tpTapToClick") tpTapToClick = (v == "1" || v == "true");
                else if (k == "tpNaturalScroll") tpNaturalScroll = (v == "1" || v == "true");
                else if (k == "tpDisableWhileTyping") tpDisableWhileTyping = (v == "1" || v == "true");
                else if (k == "tpScrollFactor") tpScrollFactor = std::clamp(std::stof(v), 0.2f, 3.0f);
            } catch (...) {}
        }
    }

    void save() const {
        std::error_code ec;
        std::filesystem::path p(configPath());
        std::filesystem::create_directories(p.parent_path(), ec);
        std::ofstream f(p);
        if (!f.is_open()) return;
        f << "glassFrost=" << glassFrost << "\n"
          << "glassIor=" << glassIor << "\n"
          << "glassBezel=" << glassBezel << "\n"
          << "glassThickness=" << glassThickness << "\n"
          << "glassDispersion=" << glassDispersion << "\n"
          << "glassRim=" << glassRim << "\n"
          << "glassSaturation=" << glassSaturation << "\n"
          << "glassTint=" << glassTint << "\n"
          << "glassShadow=" << glassShadow << "\n"
          << "glassTintPreset=" << glassTintPreset << "\n"
          << "darkMode=" << (darkMode ? 1 : 0) << "\n"
          << "dockBgMode=" << dockBgMode << "\n"
          << "dockOpacity=" << dockOpacity << "\n"
          << "dockTint=" << dockTint << "\n"
          << "dockAutohide=" << (dockAutohide ? 1 : 0) << "\n"
          << "autohideDelayMs=" << autohideDelayMs << "\n"
          << "dockIconSize=" << dockIconSize << "\n"
          << "dockHoverScale=" << dockHoverScale << "\n"
          << "dockHoverRadius=" << dockHoverRadius << "\n"
          << "dockGap=" << dockGap << "\n"
          << "dockRadius=" << dockRadius << "\n"
          << "dockShowDots=" << (dockShowDots ? 1 : 0) << "\n"
          << "barBgMode=" << barBgMode << "\n"
          << "barOpacity=" << barOpacity << "\n"
          << "barTint=" << barTint << "\n"
          << "barHeight=" << barHeight << "\n"
          << "barShowWeather=" << (barShowWeather ? 1 : 0) << "\n"
          << "barAutohide=" << (barAutohide ? 1 : 0) << "\n"
          << "showWorkspaces=" << (showWorkspaces ? 1 : 0) << "\n"
          << "showWidgets=" << (showWidgets ? 1 : 0) << "\n"
          << "notifDnd=" << (notifDnd ? 1 : 0) << "\n"
          << "notifSound=" << (notifSound ? 1 : 0) << "\n"
          << "wallpaperPath=" << wallpaperPath << "\n"
          << "winRounding=" << winRounding << "\n"
          << "winGaps=" << winGaps << "\n"
          << "winShadows=" << (winShadows ? 1 : 0) << "\n"
          << "winTrafficPill=" << (winTrafficPill ? 1 : 0) << "\n"
          << "vrrEnabled=" << (vrrEnabled ? 1 : 0) << "\n"
          << "mouseSens=" << mouseSens << "\n"
          << "mouseFlatAccel=" << (mouseFlatAccel ? 1 : 0) << "\n"
          << "naturalScroll=" << (naturalScroll ? 1 : 0) << "\n"
          << "kbRepeatRate=" << kbRepeatRate << "\n"
          << "ccControls=" << ccControls << "\n"
          << "nightShift=" << (nightShift ? 1 : 0) << "\n"
          << "nightShiftTemp=" << nightShiftTemp << "\n"
          << "keepAwake=" << (keepAwake ? 1 : 0) << "\n"
          << "gameMode=" << (gameMode ? 1 : 0) << "\n"
          << "gameModeAuto=" << (gameModeAuto ? 1 : 0) << "\n"
          << "airplaneMode=" << (airplaneMode ? 1 : 0) << "\n"
          << "accentPreset=" << accentPreset << "\n"
          << "showDock=" << (showDock ? 1 : 0) << "\n"
          << "showTopBar=" << (showTopBar ? 1 : 0) << "\n"
          << "dockShowLabels=" << (dockShowLabels ? 1 : 0) << "\n"
          << "dockShowTrash=" << (dockShowTrash ? 1 : 0) << "\n"
          << "dockBounce=" << (dockBounce ? 1 : 0) << "\n"
          << "clock24h=" << (clock24h ? 1 : 0) << "\n"
          << "barShowDate=" << (barShowDate ? 1 : 0) << "\n"
          << "barShowSeconds=" << (barShowSeconds ? 1 : 0) << "\n"
          << "weekStartsMonday=" << (weekStartsMonday ? 1 : 0) << "\n"
          << "barShowBattery=" << (barShowBattery ? 1 : 0) << "\n"
          << "barShowAppMenu=" << (barShowAppMenu ? 1 : 0) << "\n"
          << "widgetScale=" << widgetScale << "\n"
          << "weatherFahrenheit=" << (weatherFahrenheit ? 1 : 0) << "\n"
          << "weatherCustomCity=" << weatherCustomCity << "\n"
          << "notifBanners=" << (notifBanners ? 1 : 0) << "\n"
          << "notifScreenshot=" << (notifScreenshot ? 1 : 0) << "\n"
          << "uiSounds=" << (uiSounds ? 1 : 0) << "\n"
          << "lockShowMedia=" << (lockShowMedia ? 1 : 0) << "\n"
          << "lockAlbumBg=" << (lockAlbumBg ? 1 : 0) << "\n"
          << "lockClockStyle=" << lockClockStyle << "\n"
          << "kbRepeatDelay=" << kbRepeatDelay << "\n"
          << "tpTapToClick=" << (tpTapToClick ? 1 : 0) << "\n"
          << "tpNaturalScroll=" << (tpNaturalScroll ? 1 : 0) << "\n"
          << "tpDisableWhileTyping=" << (tpDisableWhileTyping ? 1 : 0) << "\n"
          << "tpScrollFactor=" << tpScrollFactor << "\n";
    }
};
