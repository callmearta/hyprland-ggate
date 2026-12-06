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
          << "kbRepeatRate=" << kbRepeatRate << "\n";
    }
};
