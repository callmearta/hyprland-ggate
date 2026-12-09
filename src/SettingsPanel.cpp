#include "SettingsPanel.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"
#include "MainLoopDispatch.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <sstream>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace fs = std::filesystem;

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::string fmtFloat(float v, int prec, const char* suf = "") {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f%s", prec, v, suf);
    return buf;
}

std::string toLow(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

struct SWpItem { std::string name; std::string path; };
const std::vector<SWpItem>& getWallpapers() {
    static std::vector<SWpItem> list;
    static bool loaded = false;
    if (loaded) return list;
    loaded = true;
    std::string h = CSystemState::homeDir();
    std::vector<std::string> dirs = {h + "/.local/share/hyprland-ggate/wallpapers", h + "/Pictures/Wallpapers", h + "/Downloads"};
    std::error_code ec;
    for (const auto& d : dirs) {
        if (!fs::exists(d, ec)) continue;
        for (const auto& e : fs::directory_iterator(d, ec)) {
            if (!e.is_regular_file()) continue;
            std::string ext = toLow(e.path().extension().string());
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".webp") {
                list.push_back({e.path().stem().string(), e.path().string()});
            }
        }
    }
    return list;
}

struct SPaneMeta {
    int id;
    int sec;
    const char* name;
    int glyph;
    float r1, g1, b1;
    float r2, g2, b2;
    const char* keys;
};

const std::vector<SPaneMeta>& getPanes() {
    static const std::vector<SPaneMeta> kPanes = {
        {TAB_WIFI,          1, "Wi-Fi",          0,  0.24f, 0.61f, 1.00f, 0.04f, 0.42f, 1.00f, "wireless network internet ssid join"},
        {TAB_BLUETOOTH,     1, "Bluetooth",      1,  0.24f, 0.61f, 1.00f, 0.04f, 0.42f, 1.00f, "devices pair headphones mouse keyboard"},
        {TAB_NETWORK,       1, "Network",        29, 0.24f, 0.61f, 1.00f, 0.04f, 0.42f, 1.00f, "ethernet ip address vpn connection"},
        {TAB_GENERAL,       2, "General",        42, 0.56f, 0.56f, 0.58f, 0.39f, 0.39f, 0.40f, "shell autostart login defaults"},
        {TAB_APPEARANCE,    2, "Appearance",     9,  0.23f, 0.23f, 0.24f, 0.11f, 0.11f, 0.12f, "theme dark light accent liquid glass blur frost ior"},
        {TAB_WALLPAPER,     2, "Wallpaper",      41, 0.35f, 0.78f, 0.98f, 0.00f, 0.48f, 1.00f, "wallpaper background picture image"},
        {TAB_DISPLAYS,      2, "Displays",       15, 0.24f, 0.61f, 1.00f, 0.04f, 0.42f, 1.00f, "brightness night shift monitor scale vrr windows rounding gaps"},
        {TAB_BATTERY,       2, "Battery",        30, 0.30f, 0.85f, 0.39f, 0.16f, 0.65f, 0.27f, "power energy profile performance game mode"},
        {TAB_DOCK,          3, "Desktop & Dock", 31, 0.17f, 0.17f, 0.18f, 0.11f, 0.11f, 0.12f, "dock size magnification spacing radius autohide trash labels"},
        {TAB_MENUBAR,       3, "Menu Bar",       32, 0.24f, 0.61f, 1.00f, 0.04f, 0.42f, 1.00f, "top bar height clock date seconds battery workspaces"},
        {TAB_CONTROLCENTER, 3, "Control Center", 42, 0.56f, 0.56f, 0.58f, 0.39f, 0.39f, 0.40f, "modules tiles controls"},
        {TAB_WIDGETS,       3, "Widgets",        33, 1.00f, 0.62f, 0.04f, 1.00f, 0.48f, 0.00f, "desktop widgets weather clock calendar player image size city"},
        {TAB_NOTIFICATIONS, 4, "Notifications",  28, 1.00f, 0.37f, 0.34f, 0.91f, 0.20f, 0.16f, "alerts banners popups sound dnd test"},
        {TAB_SOUND,         4, "Sound",          12, 1.00f, 0.37f, 0.49f, 0.91f, 0.20f, 0.31f, "volume output input microphone speakers"},
        {TAB_FOCUS,         4, "Focus",          3,  0.49f, 0.48f, 1.00f, 0.35f, 0.34f, 0.84f, "do not disturb keep awake sleep"},
        {TAB_LOCKSCREEN,    5, "Lock Screen",    34, 0.23f, 0.23f, 0.24f, 0.11f, 0.11f, 0.12f, "lock password media album clock"},
        {TAB_USERS,         5, "Users & Groups", 35, 0.24f, 0.61f, 1.00f, 0.04f, 0.42f, 1.00f, "account user name picture avatar"},
        {TAB_KEYBOARD,      6, "Keyboard",       36, 0.65f, 0.65f, 0.68f, 0.49f, 0.49f, 0.51f, "repeat rate delay layout"},
        {TAB_MOUSE,         6, "Mouse",          37, 0.65f, 0.65f, 0.68f, 0.49f, 0.49f, 0.51f, "sensitivity acceleration natural scroll"},
        {TAB_TRACKPAD,      6, "Trackpad",       38, 0.65f, 0.65f, 0.68f, 0.49f, 0.49f, 0.51f, "tap click natural scroll touchpad"},
        {TAB_APPS,          7, "Applications",   39, 1.00f, 0.70f, 0.25f, 1.00f, 0.58f, 0.00f, "pinned dock apps"},
        {TAB_ABOUT,         7, "About",          40, 0.65f, 0.65f, 0.68f, 0.49f, 0.49f, 0.51f, "version os kernel cpu gpu ram reset"},
    };
    return kPanes;
}
} // namespace

void CSettingsPanel::goBack() {
    if (m_backStack.empty()) return;
    m_fwdStack.push_back(m_tab);
    m_tab = m_backStack.back();
    m_backStack.pop_back();
    m_scrollY = m_scrollTargetY = 0.0f;
    m_tabFadeT = 0.0f;
    m_openDropId = -1;
}

void CSettingsPanel::goForward() {
    if (m_fwdStack.empty()) return;
    m_backStack.push_back(m_tab);
    m_tab = m_fwdStack.back();
    m_fwdStack.pop_back();
    m_scrollY = m_scrollTargetY = 0.0f;
    m_tabFadeT = 0.0f;
    m_openDropId = -1;
}

void CSettingsPanel::tick(float dt) {
    m_lastDt = dt;
    float prev = m_animT;
    if (m_open) m_animT = std::min(1.0f, m_animT + dt / 0.24f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.16f);
    m_animating = (std::abs(m_animT - prev) > 0.0005f);

    if (std::abs(m_scrollY - m_scrollTargetY) > 0.3f) {
        m_scrollY += (m_scrollTargetY - m_scrollY) * (1.0f - std::exp(-18.0f * dt));
        m_animating = true;
    } else m_scrollY = m_scrollTargetY;

    if (std::abs(m_sidebarScrollY - m_sidebarScrollTargetY) > 0.3f) {
        m_sidebarScrollY += (m_sidebarScrollTargetY - m_sidebarScrollY) * (1.0f - std::exp(-18.0f * dt));
        m_animating = true;
    } else m_sidebarScrollY = m_sidebarScrollTargetY;

    if (m_tabFadeT < 1.0f) {
        m_tabFadeT = std::min(1.0f, m_tabFadeT + dt / 0.15f);
        m_animating = true;
    }
    if (m_openDropId >= 0 && m_dropAnimT < 1.0f) {
        m_dropAnimT = std::min(1.0f, m_dropAnimT + dt / 0.14f);
        m_animating = true;
    } else if (m_openDropId < 0 && m_dropAnimT > 0.0f) {
        m_dropAnimT = std::max(0.0f, m_dropAnimT - dt / 0.11f);
        m_animating = true;
    }
}

void CSettingsPanel::applySliderAt(SShellConfig& cfg, int idx, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (idx) {
        case 0: cfg.glassFrost = t * 30.0f; break;
        case 1: cfg.glassIor = 1.0f + t * 1.20f; break;
        case 2: cfg.glassBezel = 1.0f + t * 23.0f; break;
        case 3: cfg.glassThickness = t * 24.0f; break;
        case 4: cfg.glassDispersion = t * 0.25f; break;
        case 5: cfg.glassRim = t * 1.20f; break;
        case 6: cfg.glassSaturation = 0.50f + t * 1.50f; break;
        case 7: cfg.glassTint = t * 0.85f; break;
        case 8: cfg.glassShadow = t * 0.80f; break;
        case 10: cfg.autohideDelayMs = 50 + static_cast<int>(t * 1450.0f); break;
        case 11: cfg.dockIconSize = 36.0f + t * 36.0f; break;
        case 12: cfg.dockHoverScale = 1.0f + t * 0.65f; break;
        case 13: cfg.dockHoverRadius = 60.0f + t * 140.0f; break;
        case 14: cfg.dockGap = 2.0f + t * 14.0f; break;
        case 15: cfg.dockRadius = 8.0f + t * 24.0f; break;
        case 16: cfg.dockOpacity = 0.25f + t * 0.75f; break;
        case 17: cfg.dockTint = t * 0.85f; break;
        case 18: cfg.barOpacity = 0.25f + t * 0.75f; break;
        case 19: cfg.barTint = t * 0.85f; break;
        case 20: CSystemState::spawnDetached("wpctl set-volume @DEFAULT_AUDIO_SINK@ " + std::to_string(static_cast<int>(5 + t * 95)) + "%"); break;
        case 21: CSystemState::spawnDetached("brightnessctl set " + std::to_string(static_cast<int>(5 + t * 95)) + "%"); break;
        case 22: cfg.winRounding = t * 28.0f; CSystemState::hyprKeyword("decoration:rounding", std::to_string(static_cast<int>(cfg.winRounding))); break;
        case 23: cfg.winGaps = t * 20.0f; CSystemState::hyprKeyword("general:gaps_in", std::to_string(static_cast<int>(cfg.winGaps))); break;
        case 24: cfg.mouseSens = -1.0f + t * 2.0f; CSystemState::hyprKeyword("input:sensitivity", fmtFloat(cfg.mouseSens, 2)); break;
        case 25: cfg.kbRepeatRate = 15 + static_cast<int>(t * 65.0f); CSystemState::hyprKeyword("input:repeat_rate", std::to_string(cfg.kbRepeatRate)); break;
        case 26: cfg.barHeight = 26.0f + t * 12.0f; break;
        case 27: cfg.nightShiftTemp = 2500 + static_cast<int>(t * 4000.0f); if (cfg.nightShift) g_sysState.setNightShift(true, cfg.nightShiftTemp); break;
        case 28: cfg.widgetScale = 0.60f + t * 0.90f; break;
        case 29: cfg.kbRepeatDelay = 150 + static_cast<int>(t * 650.0f); CSystemState::hyprKeyword("input:repeat_delay", std::to_string(cfg.kbRepeatDelay)); break;
        case 30: cfg.tpScrollFactor = 0.2f + t * 2.8f; CSystemState::hyprKeyword("input:touchpad:scroll_factor", fmtFloat(cfg.tpScrollFactor, 2)); break;
    }
    cfg.save();
}

void CSettingsPanel::draw(const SShellConfig& cfg, const SSystemSnapshot& snap,
                          CNotifDaemon&, CDesktopWidgets& widgets,
                          int fbW, int fbH, float scale) {
    m_hits.clear();
    if (m_animT <= 0.005f) return;

    const float ease = easeOutCubic(m_animT);
    const float sc = 0.95f + 0.05f * ease;
    const float pw = 820.0f * scale * sc;
    const float ph = 620.0f * scale * sc;
    const float px = (fbW - pw) * 0.5f;
    const float py = (fbH - ph) * 0.5f + (1.0f - ease) * 14.0f * scale;
    m_panelX = px; m_panelY = py; m_panelW = pw; m_panelH = ph;
    m_sideW = 216.0f * scale * sc;

    const std::array<float, 4> panelTint = cfg.darkMode ? std::array<float, 4>{0.13f, 0.14f, 0.18f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    auto acc = cfg.accentRgb();

    SGlassParams gp;
    gp.x = px; gp.y = py; gp.w = pw; gp.h = ph;
    gp.radii = {24.f * scale, 24.f * scale, 24.f * scale, 24.f * scale};
    gp.tintColor = panelTint;
    gp.tintAmount = std::min(0.85f, cfg.glassTint + 0.28f);
    gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
    gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion;
    gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
    gp.saturation = cfg.glassSaturation; gp.glassPad = 14.f * scale; gp.shadowAmt = cfg.glassShadow;
    gp.opacity = ease;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);

    float ink = g_glassEngine.adaptiveInk("settings_panel", px, py, pw, ph, fbW, fbH, panelTint, gp.tintAmount);

    // Sidebar separator
    g_glassEngine.drawSolidRect(px + m_sideW, py + 12.f * scale, 1.f, ph - 24.f * scale, 1, 1, 1, 0.12f * ease, fbW, fbH);

    // Search Pill at top of sidebar
    const float srX = px + 14.f * scale, srY = py + 16.f * scale, srW = m_sideW - 28.f * scale, srH = 30.f * scale;
    SGLTex srBg = g_texCache.getSolidPill(static_cast<int>(srW), static_cast<int>(srH), 10.f * scale,
        1, 1, 1, m_searchFocused ? 0.16f : 0.08f, m_searchFocused ? 0.40f : 0.12f);
    if (srBg.id) g_glassEngine.drawTextureQuad(srBg.id, srX, srY, srW, srH, fbW, fbH, ease, ink);
    SGLTex srIco = g_texCache.getCCGlyph(43, static_cast<int>(14.f * scale), 1, 1, 1, 0.70f);
    if (srIco.id) g_glassEngine.drawTextureQuad(srIco.id, srX + 10.f * scale, srY + 8.f * scale, 14.f * scale, 14.f * scale, fbW, fbH, ease, ink);
    std::string srTxtStr = m_searchQuery.empty() ? "Search" : m_searchQuery;
    SGLTex srTxt = g_texCache.getText(srTxtStr, "SF Pro Text 9", 1, 1, 1, m_searchQuery.empty() ? 0.48f : 0.94f, false, static_cast<int>(srW - 52.f * scale), 1);
    if (srTxt.id) g_glassEngine.drawTextureQuad(srTxt.id, srX + 30.f * scale, srY + (srH - srTxt.h) * 0.5f, (float)srTxt.w, (float)srTxt.h, fbW, fbH, ease, ink);
    m_hits.push_back({srX, srY, srW - (m_searchQuery.empty() ? 0.f : 24.f * scale), srH, 9, 0});
    if (!m_searchQuery.empty()) {
        SGLTex clrI = g_texCache.getCCGlyph(25, static_cast<int>(12.f * scale), 1, 1, 1, 0.75f);
        if (clrI.id) g_glassEngine.drawTextureQuad(clrI.id, srX + srW - 22.f * scale, srY + 9.f * scale, 12.f * scale, 12.f * scale, fbW, fbH, ease, ink);
        m_hits.push_back({srX + srW - 26.f * scale, srY, 26.f * scale, srH, 10, 0});
    }

    // Filtered Sidebar Panes
    const auto& panes = getPanes();
    std::string qLow = toLow(m_searchQuery);
    std::vector<int> visIdx;
    for (size_t i = 0; i < panes.size(); ++i) {
        if (qLow.empty() || toLow(panes[i].name).find(qLow) != std::string::npos || toLow(panes[i].keys).find(qLow) != std::string::npos) {
            visIdx.push_back(static_cast<int>(i));
        }
    }

    const float sideTop = py + 56.f * scale;
    const float sideViewH = ph - 70.f * scale;
    float sideContentH = 0.f;
    int prevSec = -1;
    for (int idx : visIdx) {
        if (prevSec != -1 && panes[idx].sec != prevSec) sideContentH += 10.f * scale;
        prevSec = panes[idx].sec;
        sideContentH += 34.f * scale;
    }
    m_sidebarMaxScroll = std::max(0.f, sideContentH - sideViewH);
    m_sidebarScrollTargetY = std::clamp(m_sidebarScrollTargetY, 0.f, m_sidebarMaxScroll);
    m_sidebarScrollY = std::clamp(m_sidebarScrollY, 0.f, m_sidebarMaxScroll);

    g_glassEngine.pushClip(static_cast<int>(px + 6.f * scale), static_cast<int>(sideTop), static_cast<int>(m_sideW - 12.f * scale), static_cast<int>(sideViewH));
    float sy = sideTop - m_sidebarScrollY;
    prevSec = -1;
    for (int idx : visIdx) {
        const auto& p = panes[idx];
        if (prevSec != -1 && p.sec != prevSec) sy += 10.f * scale;
        prevSec = p.sec;
        bool isAct = (m_tab == p.id);
        if (sy + 34.f * scale >= sideTop && sy <= sideTop + sideViewH) {
            if (isAct) {
                SGLTex pill = g_texCache.getSolidPill(static_cast<int>(m_sideW - 20.f * scale), static_cast<int>(30.f * scale), 9.f * scale, acc[0], acc[1], acc[2], 0.92f);
                if (pill.id) g_glassEngine.drawTextureQuad(pill.id, px + 10.f * scale, sy, m_sideW - 20.f * scale, 30.f * scale, fbW, fbH, ease);
            }
            SGLTex sq = g_texCache.getSquircleIcon(p.glyph, static_cast<int>(20.f * scale), p.r1, p.g1, p.b1, p.r2, p.g2, p.b2);
            if (sq.id) g_glassEngine.drawTextureQuad(sq.id, px + 18.f * scale, sy + 5.f * scale, 20.f * scale, 20.f * scale, fbW, fbH, ease);
            SGLTex lbl = g_texCache.getText(p.name, isAct ? "SF Pro Text Bold 9" : "SF Pro Text Medium 9", 1, 1, 1, isAct ? 1.0f : 0.85f, false, static_cast<int>(m_sideW - 58.f * scale), 1);
            if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, px + 46.f * scale, sy + (30.f * scale - lbl.h) * 0.5f, (float)lbl.w, (float)lbl.h, fbW, fbH, ease, isAct ? 0.0f : ink);
            m_hits.push_back({px + 10.f * scale, sy, m_sideW - 20.f * scale, 30.f * scale, 0, p.id});
        }
        sy += 34.f * scale;
    }
    g_glassEngine.popClip();

    // Right Toolbar: Back / Forward + Page Title + Close
    const float cx = px + m_sideW + 22.f * scale;
    const float cw = pw - m_sideW - 44.f * scale;
    SGLTex backI = g_texCache.getCCGlyph(16, static_cast<int>(15.f * scale), 1, 1, 1, m_backStack.empty() ? 0.28f : 0.90f);
    if (backI.id) g_glassEngine.drawTextureQuad(backI.id, cx, py + 18.f * scale, 15.f * scale, 15.f * scale, fbW, fbH, ease, ink);
    m_hits.push_back({cx - 4.f * scale, py + 12.f * scale, 24.f * scale, 26.f * scale, 7, 0});

    SGLTex hdrT = g_texCache.getText(panes[std::clamp(m_tab, 0, (int)panes.size() - 1)].name, "SF Pro Display Bold 15", 1, 1, 1, 0.98f, false);
    if (hdrT.id) g_glassEngine.drawTextureQuad(hdrT.id, cx + 26.f * scale, py + 14.f * scale, (float)hdrT.w, (float)hdrT.h, fbW, fbH, ease, ink);

    SGLTex clsBg = g_texCache.getSolidPill(24, 24, 12.f, 1, 1, 1, 0.14f);
    SGLTex clsI = g_texCache.getCCGlyph(25, static_cast<int>(12.f * scale), 1, 1, 1, 0.90f);
    if (clsBg.id) g_glassEngine.drawTextureQuad(clsBg.id, px + pw - 38.f * scale, py + 16.f * scale, 24.f * scale, 24.f * scale, fbW, fbH, ease, ink);
    if (clsI.id) g_glassEngine.drawTextureQuad(clsI.id, px + pw - 32.f * scale, py + 22.f * scale, 12.f * scale, 12.f * scale, fbW, fbH, ease, ink);
    m_hits.push_back({px + pw - 42.f * scale, py + 12.f * scale, 32.f * scale, 32.f * scale, 1, 0});

    // Scrollable Content Area
    const float viewTop = py + 54.f * scale;
    const float viewH = ph - 70.f * scale;
    const float contentA = ease * easeOutCubic(m_tabFadeT);
    const float rowH = 38.0f * scale;
    float ry = viewTop - m_scrollY;

    g_glassEngine.pushClip(static_cast<int>(px + m_sideW + 2.f * scale), static_cast<int>(viewTop), static_cast<int>(pw - m_sideW - 6.f * scale), static_cast<int>(viewH));
    g_glassEngine.setQuadBlur(std::max((1.0f - ease) * 5.0f, (1.0f - easeOutCubic(m_tabFadeT)) * 4.5f) * scale);

    auto beginSection = [&](const char* title, int rows) {
        SGLTex st = g_texCache.getText(title, "SF Pro Text Bold 8", 1, 1, 1, 0.56f, false);
        if (st.id) g_glassEngine.drawTextureQuad(st.id, cx + 6.f * scale, ry, (float)st.w, (float)st.h, fbW, fbH, contentA, ink);
        ry += 16.f * scale;
        float boxH = std::max(1, rows) * rowH;
        SGLTex grp = g_texCache.getSolidPill(static_cast<int>(cw), static_cast<int>(boxH), 12.f * scale, 1, 1, 1, 0.06f, 0.08f);
        if (grp.id) g_glassEngine.drawTextureQuad(grp.id, cx, ry, cw, boxH, fbW, fbH, contentA, ink);
    };
    auto endSection = [&]() { ry += 12.f * scale; };

    auto drawSliderRow = [&](const char* label, int idx, float val, float minV, float maxV, const std::string& valStr) {
        SGLTex lb = g_texCache.getText(label, "SF Pro Text 9", 1, 1, 1, 0.94f, false);
        SGLTex vl = g_texCache.getText(valStr, "SF Pro Text Medium 8", 1, 1, 1, 0.70f, false);
        if (lb.id) g_glassEngine.drawTextureQuad(lb.id, cx + 14.f * scale, ry + (rowH - lb.h) * 0.5f, (float)lb.w, (float)lb.h, fbW, fbH, contentA, ink);
        if (vl.id) g_glassEngine.drawTextureQuad(vl.id, cx + cw - vl.w - 14.f * scale, ry + (rowH - vl.h) * 0.5f, (float)vl.w, (float)vl.h, fbW, fbH, contentA, ink);
        float trW = 175.f * scale, trX = cx + cw - trW - 68.f * scale, trY = ry + (rowH - 6.f * scale) * 0.5f;
        float t = std::clamp((val - minV) / std::max(0.001f, maxV - minV), 0.f, 1.f);
        SGLTex trBg = g_texCache.getSolidPill(static_cast<int>(trW), 6, 3.f, 0, 0, 0, 0.34f);
        SGLTex trFg = g_texCache.getSolidPill(64, 6, 3.f, acc[0], acc[1], acc[2], 0.96f);
        SGLTex knob = g_texCache.getSolidPill(16, 16, 8.f, 1, 1, 1, 1.f);
        if (trBg.id) g_glassEngine.drawTextureQuad(trBg.id, trX, trY, trW, 6.f * scale, fbW, fbH, contentA);
        if (trFg.id) g_glassEngine.drawTextureQuad(trFg.id, trX, trY, std::max(6.f * scale, trW * t), 6.f * scale, fbW, fbH, contentA);
        if (knob.id) g_glassEngine.drawTextureQuad(knob.id, trX + (trW - 16.f * scale) * t, trY - 5.f * scale, 16.f * scale, 16.f * scale, fbW, fbH, contentA);
        m_hits.push_back({trX - 6.f * scale, ry, trW + 12.f * scale, rowH, 2, idx, minV, maxV});
        ry += rowH;
    };

    auto drawToggleRow = [&](const char* label, int idx, bool on) {
        SGLTex lb = g_texCache.getText(label, "SF Pro Text 9", 1, 1, 1, 0.94f, false);
        if (lb.id) g_glassEngine.drawTextureQuad(lb.id, cx + 14.f * scale, ry + (rowH - lb.h) * 0.5f, (float)lb.w, (float)lb.h, fbW, fbH, contentA, ink);
        float swW = 38.f * scale, swH = 20.f * scale, swX = cx + cw - swW - 14.f * scale, swY = ry + (rowH - swH) * 0.5f;
        float& anim = m_toggleAnim[idx];
        float target = on ? 1.0f : 0.0f;
        anim += (target - anim) * (1.0f - std::exp(-20.0f * m_lastDt));
        if (std::abs(anim - target) > 0.003f) m_animating = true; else anim = target;
        SGLTex swBg = g_texCache.getSolidPill(static_cast<int>(swW), static_cast<int>(swH), swH * 0.5f, on ? acc[0] : 0.4f, on ? acc[1] : 0.4f, on ? acc[2] : 0.44f, on ? 0.92f : 0.45f);
        SGLTex swKnob = g_texCache.getSolidPill(16, 16, 8.f, 1, 1, 1, 0.98f);
        if (swBg.id) g_glassEngine.drawTextureQuad(swBg.id, swX, swY, swW, swH, fbW, fbH, contentA);
        if (swKnob.id) g_glassEngine.drawTextureQuad(swKnob.id, swX + 2.f * scale + anim * (swW - 20.f * scale), swY + 2.f * scale, 16.f * scale, 16.f * scale, fbW, fbH, contentA);
        m_hits.push_back({swX - 6.f * scale, ry, swW + 12.f * scale, rowH, 3, idx});
        ry += rowH;
    };

    auto drawButtonRow = [&](const std::string& label, const std::string& btnText, int idx, bool active = true) {
        SGLTex lb = g_texCache.getText(label, "SF Pro Text 9", 1, 1, 1, 0.94f, false, static_cast<int>(cw - 130.f * scale), 1);
        if (lb.id) g_glassEngine.drawTextureQuad(lb.id, cx + 14.f * scale, ry + (rowH - lb.h) * 0.5f, (float)lb.w, (float)lb.h, fbW, fbH, contentA, ink);
        float bw = 88.f * scale, bh = 26.f * scale, bx = cx + cw - bw - 14.f * scale, by = ry + (rowH - bh) * 0.5f;
        SGLTex bg = g_texCache.getSolidPill(static_cast<int>(bw), static_cast<int>(bh), 8.f * scale, active ? acc[0] : 1.f, active ? acc[1] : 1.f, active ? acc[2] : 1.f, active ? 0.88f : 0.14f);
        SGLTex bt = g_texCache.getText(btnText, "SF Pro Text Bold 8", 1, 1, 1, 0.98f, false);
        if (bg.id) g_glassEngine.drawTextureQuad(bg.id, bx, by, bw, bh, fbW, fbH, contentA);
        if (bt.id) g_glassEngine.drawTextureQuad(bt.id, bx + (bw - bt.w) * 0.5f, by + (bh - bt.h) * 0.5f, (float)bt.w, (float)bt.h, fbW, fbH, contentA);
        m_hits.push_back({bx, by, bw, bh, 4, idx});
        ry += rowH;
    };

    auto drawDropdownRow = [&](const char* label, int dropId, const std::string& curText, const std::vector<std::string>& opts, int actIdx) {
        SGLTex lb = g_texCache.getText(label, "SF Pro Text 9", 1, 1, 1, 0.94f, false);
        if (lb.id) g_glassEngine.drawTextureQuad(lb.id, cx + 14.f * scale, ry + (rowH - lb.h) * 0.5f, (float)lb.w, (float)lb.h, fbW, fbH, contentA, ink);
        float dw = 165.f * scale, dh = 26.f * scale, dx = cx + cw - dw - 14.f * scale, dy = ry + (rowH - dh) * 0.5f;
        SGLTex bg = g_texCache.getSolidPill(static_cast<int>(dw), static_cast<int>(dh), 8.f * scale, 1, 1, 1, 0.12f, 0.14f);
        SGLTex dt = g_texCache.getText(curText, "SF Pro Text Medium 8", 1, 1, 1, 0.94f, false, static_cast<int>(dw - 28.f * scale), 1);
        SGLTex arr = g_texCache.getText("⌄", "SF Pro Text Medium 8", 1, 1, 1, 0.85f, false);
        if (bg.id) g_glassEngine.drawTextureQuad(bg.id, dx, dy, dw, dh, fbW, fbH, contentA, ink);
        if (dt.id) g_glassEngine.drawTextureQuad(dt.id, dx + 10.f * scale, dy + (dh - dt.h) * 0.5f, (float)dt.w, (float)dt.h, fbW, fbH, contentA, ink);
        if (arr.id) g_glassEngine.drawTextureQuad(arr.id, dx + dw - 18.f * scale, dy + (dh - arr.h) * 0.5f, (float)arr.w, (float)arr.h, fbW, fbH, contentA, ink);
        if (m_openDropId == dropId) { m_activeDrop = {dropId, dx, dy + dh + 4.f * scale, dw, actIdx, opts}; }
        m_hits.push_back({dx, dy, dw, dh, 5, dropId});
        ry += rowH;
    };

    if (m_tab == TAB_WIFI) {
        beginSection("WI-FI", 3);
        drawToggleRow("Wi-Fi Radio", 10, snap.wifiEnabled);
        std::vector<std::string> wOpts; int wAct = 0;
        for (size_t i = 0; i < snap.wifiNets.size(); ++i) {
            wOpts.push_back(snap.wifiNets[i].ssid);
            if (snap.wifiNets[i].active) wAct = static_cast<int>(i);
        }
        if (wOpts.empty()) wOpts.push_back("No Networks");
        drawDropdownRow("Network", 1, snap.wifiEnabled ? snap.wifiSsid : "Off", wOpts, wAct);
        drawButtonRow("Nearby Networks", "Rescan", 200);
        endSection();
    } else if (m_tab == TAB_BLUETOOTH) {
        beginSection("BLUETOOTH", 2);
        drawToggleRow("Bluetooth Power", 11, snap.btEnabled);
        drawButtonRow("Discover Devices", "Scan 10s", 220);
        endSection();
        if (!snap.btDevices.empty()) {
            int n = static_cast<int>(std::min<size_t>(snap.btDevices.size(), 6));
            beginSection("MY DEVICES", n);
            for (int i = 0; i < n; ++i) {
                drawButtonRow(snap.btDevices[i].name, snap.btDevices[i].connected ? "Disconnect" : "Connect", 230 + i, !snap.btDevices[i].connected);
            }
            endSection();
        }
    } else if (m_tab == TAB_NETWORK) {
        beginSection("ACTIVE CONNECTION", 3);
        drawButtonRow("Ethernet", snap.ethConnected ? snap.ethName : "Disconnected", 201, snap.ethConnected);
        drawButtonRow("IPv4 Address", snap.ipAddr.empty() ? "None" : snap.ipAddr, 202, false);
        drawButtonRow("VPN", snap.vpnActive ? snap.vpnName : "Inactive", 203, snap.vpnActive);
        endSection();
    } else if (m_tab == TAB_GENERAL) {
        bool autostartOn = fs::exists(CSystemState::homeDir() + "/.config/goldengate/autostart");
        beginSection("SHELL", 3);
        drawToggleRow("Start Golden Gate on Login", 18, autostartOn);
        drawToggleRow("Show Top Bar", 21, cfg.showTopBar);
        drawToggleRow("Show Dock", 22, cfg.showDock);
        endSection();
        beginSection("CONFIGURATION", 2);
        drawButtonRow("Open Config Folder", "Open", 296, false);
        drawButtonRow("Reload Golden Gate 27", "Reload", 297);
        endSection();
    } else if (m_tab == TAB_APPEARANCE) {
        beginSection("APPEARANCE & ACCENT", 2);
        drawToggleRow("Dark Glass Appearance", 0, cfg.darkMode);
        // Accent swatches row
        SGLTex accLbl = g_texCache.getText("Accent Color", "SF Pro Text 9", 1, 1, 1, 0.94f, false);
        if (accLbl.id) g_glassEngine.drawTextureQuad(accLbl.id, cx + 14.f * scale, ry + (rowH - accLbl.h) * 0.5f, (float)accLbl.w, (float)accLbl.h, fbW, fbH, contentA, ink);
        static const float kAcc[8][3] = {
            {0.04f,0.52f,1.00f},{0.69f,0.32f,0.87f},{1.00f,0.22f,0.37f},{1.00f,0.27f,0.23f},
            {1.00f,0.62f,0.04f},{1.00f,0.84f,0.04f},{0.19f,0.82f,0.35f},{0.56f,0.56f,0.58f}
        };
        for (int i = 0; i < 8; ++i) {
            float sx = cx + cw - (8 - i) * 24.f * scale - 10.f * scale;
            float sy = ry + (rowH - 18.f * scale) * 0.5f;
            SGLTex sw = g_texCache.getSolidPill(18, 18, 9.f, kAcc[i][0], kAcc[i][1], kAcc[i][2], 0.98f, cfg.accentPreset == i ? 0.95f : 0.15f);
            if (sw.id) g_glassEngine.drawTextureQuad(sw.id, sx, sy, 18.f * scale, 18.f * scale, fbW, fbH, contentA);
            m_hits.push_back({sx - 2.f * scale, ry, 22.f * scale, rowH, 11, i});
        }
        ry += rowH;
        endSection();
        beginSection("LIQUID GLASS OPTICS", 5);
        drawSliderRow("Blur / Frost", 0, cfg.glassFrost, 0.0f, 30.0f, fmtFloat(cfg.glassFrost, 1));
        drawSliderRow("Refraction (IOR)", 1, cfg.glassIor, 1.0f, 2.2f, fmtFloat(cfg.glassIor, 2));
        drawSliderRow("Bezel Width", 2, cfg.glassBezel, 1.0f, 24.0f, fmtFloat(cfg.glassBezel, 1, " px"));
        drawSliderRow("Glass Thickness", 3, cfg.glassThickness, 0.0f, 24.0f, fmtFloat(cfg.glassThickness, 1));
        drawSliderRow("Dispersion", 4, cfg.glassDispersion, 0.0f, 0.25f, fmtFloat(cfg.glassDispersion, 3));
        endSection();
        beginSection("MATERIAL & PRESETS", 7);
        static const std::vector<std::string> tintOpts = {"Neutral", "Cool Ice", "Midnight Blue", "Warm Amber", "Rose Quartz", "Emerald"};
        drawDropdownRow("Tint Color", 5, tintOpts[std::clamp(cfg.glassTintPreset, 0, 5)], tintOpts, cfg.glassTintPreset);
        drawSliderRow("Specular Rim", 5, cfg.glassRim, 0.0f, 1.2f, fmtFloat(cfg.glassRim, 2));
        drawSliderRow("Saturation", 6, cfg.glassSaturation, 0.5f, 2.0f, fmtFloat(cfg.glassSaturation, 2));
        drawSliderRow("Tint Strength", 7, cfg.glassTint, 0.0f, 0.85f, fmtFloat(cfg.glassTint, 2));
        drawSliderRow("Drop Shadow", 8, cfg.glassShadow, 0.0f, 0.80f, fmtFloat(cfg.glassShadow, 2));
        drawDropdownRow("Apply Preset", 6, "Select Preset...", {"Golden Gate 27", "Crystal Clear", "Heavy Frost"}, 0);
        drawButtonRow("Restore All Defaults", "Reset", 3);
        endSection();
    } else if (m_tab == TAB_WALLPAPER) {
        const float gap = 12.f * scale, tileW = (cw - gap * 2.f) / 3.0f, imgH = 104.f * scale, cellH = imgH + 26.f * scale;
        const auto& wps = getWallpapers();
        int baseIdx = m_bgPage * 9;
        for (int i = 0; i < 9; ++i) {
            int idx = baseIdx + i;
            if (static_cast<size_t>(idx) >= wps.size()) break;
            int col = i % 3, row = i / 3;
            float tx = cx + col * (tileW + gap), ty = ry + row * (cellH + 10.f * scale);
            const auto& wp = wps[idx];
            if (cfg.wallpaperPath == wp.path) {
                SGLTex sel = g_texCache.getSolidPill(static_cast<int>(tileW + 6.f * scale), static_cast<int>(imgH + 6.f * scale), 12.f * scale, acc[0], acc[1], acc[2], 0.95f);
                if (sel.id) g_glassEngine.drawTextureQuad(sel.id, tx - 3.f * scale, ty - 3.f * scale, tileW + 6.f * scale, imgH + 6.f * scale, fbW, fbH, contentA);
            }
            SGLTex im = g_texCache.getImageBox(wp.path, static_cast<int>(tileW), static_cast<int>(imgH), 10.f * scale);
            if (im.id) g_glassEngine.drawTextureQuad(im.id, tx, ty, tileW, imgH, fbW, fbH, contentA);
            SGLTex nm = g_texCache.getText(wp.name, "SF Pro Text Medium 8", 1, 1, 1, 0.90f, false, static_cast<int>(tileW - 8.f * scale), 1);
            if (nm.id) g_glassEngine.drawTextureQuad(nm.id, tx + 4.f * scale, ty + imgH + 4.f * scale, (float)nm.w, (float)nm.h, fbW, fbH, contentA, ink);
            m_hits.push_back({tx, ty, tileW, imgH + 20.f * scale, 4, 300 + idx});
        }
        ry += 3 * (cellH + 10.f * scale) + 8.f * scale;
    } else if (m_tab == TAB_DISPLAYS) {
        if (!snap.monitors.empty()) {
            beginSection("CONNECTED DISPLAYS", static_cast<int>(snap.monitors.size()));
            for (const auto& m : snap.monitors) {
                char mb[64];
                std::snprintf(mb, sizeof(mb), "%dx%d @ %.0f Hz (%.2gx)", m.width, m.height, m.refreshHz, m.scale);
                drawButtonRow(m.name, mb, 208, false);
            }
            endSection();
        }
        beginSection("DISPLAY & NIGHT SHIFT", 5);
        drawSliderRow("Brightness", 21, static_cast<float>(snap.brightnessPct), 5.0f, 100.0f, std::to_string(snap.brightnessPct) + "%");
        drawToggleRow("Night Shift", 23, cfg.nightShift);
        drawSliderRow("Colour Temperature", 27, static_cast<float>(cfg.nightShiftTemp), 2500.0f, 6500.0f, std::to_string(cfg.nightShiftTemp) + "K");
        drawDropdownRow("Display Scale", 4, "1.0x / 1.25x / 1.5x", {"1.0x (Native)", "1.25x", "1.5x"}, 0);
        drawToggleRow("Variable Refresh (VRR)", 15, cfg.vrrEnabled);
        endSection();
        beginSection("WINDOWS", 4);
        drawSliderRow("Corner Rounding", 22, cfg.winRounding, 0.0f, 28.0f, fmtFloat(cfg.winRounding, 0, " px"));
        drawSliderRow("Window Gaps", 23, cfg.winGaps, 0.0f, 20.0f, fmtFloat(cfg.winGaps, 0, " px"));
        drawToggleRow("Ambient Shadows", 14, cfg.winShadows);
        drawToggleRow("Window Traffic Pill", 20, cfg.winTrafficPill);
        endSection();
    } else if (m_tab == TAB_BATTERY) {
        beginSection("BATTERY & ENERGY", 4);
        drawButtonRow("Battery Status", snap.hasBattery ? (std::to_string(snap.batteryPct) + "% (" + snap.batteryStatus + ")") : "AC Power", 204, false);
        static const std::vector<std::string> pOpts = {"power-saver", "balanced", "performance"};
        int pAct = 1;
        for (size_t i = 0; i < pOpts.size(); ++i) if (snap.powerProfile == pOpts[i]) pAct = static_cast<int>(i);
        drawDropdownRow("Energy Mode", 9, snap.powerProfile, pOpts, pAct);
        drawToggleRow("Game Mode", 24, cfg.gameMode);
        drawToggleRow("Auto Game Mode", 25, cfg.gameModeAuto);
        endSection();
    } else if (m_tab == TAB_DOCK) {
        beginSection("APPEARANCE", 4);
        static const std::vector<std::string> dBgOpts = {"Liquid Glass", "Frosted Solid", "Transparent"};
        drawDropdownRow("Background Mode", 7, dBgOpts[std::clamp(cfg.dockBgMode, 0, 2)], dBgOpts, cfg.dockBgMode);
        drawSliderRow("Dock Opacity", 16, cfg.dockOpacity, 0.25f, 1.0f, fmtFloat(cfg.dockOpacity * 100.f, 0, "%"));
        drawSliderRow("Dock Tint", 17, cfg.dockTint, 0.0f, 0.85f, fmtFloat(cfg.dockTint, 2));
        drawSliderRow("Corner Radius", 15, cfg.dockRadius, 8.0f, 32.0f, fmtFloat(cfg.dockRadius, 0, " px"));
        endSection();
        beginSection("SIZE & MAGNIFICATION", 4);
        drawSliderRow("Icon Size", 11, cfg.dockIconSize, 36.0f, 72.0f, fmtFloat(cfg.dockIconSize, 0, " px"));
        drawSliderRow("Hover Magnification", 12, cfg.dockHoverScale, 1.0f, 1.65f, fmtFloat(cfg.dockHoverScale * 100.f, 0, "%"));
        drawSliderRow("Magnification Spread", 13, cfg.dockHoverRadius, 60.0f, 200.0f, fmtFloat(cfg.dockHoverRadius, 0, " px"));
        drawSliderRow("Icon Spacing", 14, cfg.dockGap, 2.0f, 16.0f, fmtFloat(cfg.dockGap, 0, " px"));
        endSection();
        beginSection("BEHAVIOR", 6);
        drawToggleRow("Dock Auto-Hide", 1, cfg.dockAutohide);
        drawSliderRow("Auto-Hide Delay", 10, static_cast<float>(cfg.autohideDelayMs), 50.0f, 1500.0f, std::to_string(cfg.autohideDelayMs) + " ms");
        drawToggleRow("Running Indicator Dots", 2, cfg.dockShowDots);
        drawToggleRow("Show Hover Labels", 26, cfg.dockShowLabels);
        drawToggleRow("Bounce Icons on Launch", 27, cfg.dockBounce);
        drawToggleRow("Show Trash in Dock", 28, cfg.dockShowTrash);
        endSection();
    } else if (m_tab == TAB_MENUBAR) {
        beginSection("APPEARANCE", 4);
        static const std::vector<std::string> bBgOpts = {"None", "Liquid Glass", "Frosted Tint", "Floating Pills"};
        drawDropdownRow("Background Mode", 8, bBgOpts[std::clamp(cfg.barBgMode, 0, 3)], bBgOpts, cfg.barBgMode);
        drawSliderRow("Bar Opacity", 18, cfg.barOpacity, 0.25f, 1.0f, fmtFloat(cfg.barOpacity * 100.f, 0, "%"));
        drawSliderRow("Bar Tint", 19, cfg.barTint, 0.0f, 0.85f, fmtFloat(cfg.barTint, 2));
        drawSliderRow("Bar Height", 26, cfg.barHeight, 26.0f, 38.0f, fmtFloat(cfg.barHeight, 0, " px"));
        endSection();
        beginSection("CLOCK & MODULES", 8);
        drawToggleRow("Top Bar Auto-Hide", 3, cfg.barAutohide);
        drawToggleRow("24-Hour Clock", 29, cfg.clock24h);
        drawToggleRow("Show Date", 30, cfg.barShowDate);
        drawToggleRow("Show Seconds", 31, cfg.barShowSeconds);
        drawToggleRow("Week Starts on Monday", 32, cfg.weekStartsMonday);
        drawToggleRow("Show Battery Percentage", 33, cfg.barShowBattery);
        drawToggleRow("Workspace Pills", 4, cfg.showWorkspaces);
        drawToggleRow("Weather in Top Bar", 19, cfg.barShowWeather);
        endSection();
    } else if (m_tab == TAB_CONTROLCENTER) {
        static const std::pair<const char*, const char*> kCcMods[14] = {
            {"wifi", "Wi-Fi"}, {"bluetooth", "Bluetooth"}, {"airplane", "Airplane Mode"}, {"focus", "Focus"},
            {"gaming", "Game Mode"}, {"record", "Screen Recording"}, {"nightshift", "Night Shift"}, {"keepawake", "Keep Awake"},
            {"darkmode", "Appearance"}, {"screenshot", "Screenshot"}, {"nowplaying", "Now Playing"},
            {"sound", "Sound"}, {"display", "Display"}, {"power", "Power Strip"}
        };
        auto hasMod = [&](const char* id) -> bool {
            std::istringstream ss(cfg.ccControls);
            std::string tok;
            while (std::getline(ss, tok, ',')) if (tok == id) return true;
            return false;
        };
        beginSection("CONTROL CENTER MODULES", 14);
        for (int i = 0; i < 14; ++i) {
            drawToggleRow(kCcMods[i].second, 50 + i, hasMod(kCcMods[i].first));
        }
        endSection();
        beginSection("ACTIONS", 2);
        drawButtonRow("Customize Tiles in Control Center", "Edit", 250);
        drawButtonRow("Reset Control Center Layout", "Reset", 251, false);
        endSection();
    } else if (m_tab == TAB_WIDGETS) {
        beginSection("DESKTOP WIDGETS", 6);
        drawToggleRow("Show Desktop Widgets", 5, cfg.showWidgets);
        drawToggleRow("Edit Widgets on Desktop", 34, widgets.isEditMode());
        drawSliderRow("Widget Size", 28, cfg.widgetScale, 0.60f, 1.50f, fmtFloat(cfg.widgetScale * 100.f, 0, "%"));
        drawToggleRow("Use Fahrenheit (°F)", 35, cfg.weatherFahrenheit);
        drawButtonRow("Weather City (" + snap.weatherCity + ")", "Refresh", 252);
        drawButtonRow("Custom Weather City", "Set City…", 266);
        endSection();
        beginSection("ADD WIDGET", 6);
        drawButtonRow("Clock Widget", "+ Small", 253);
        drawButtonRow("Calendar Widget", "+ Small", 254);
        drawButtonRow("Weather Widget", "+ Medium", 255);
        drawButtonRow("Music Player Widget", "+ Medium", 256);
        drawButtonRow("System Monitor Widget", "+ Small", 257);
        drawButtonRow("Image Widget", "+ Choose…", 258);
        endSection();
        const auto& wlist = widgets.widgets();
        if (!wlist.empty()) {
            beginSection("ON YOUR DESKTOP", static_cast<int>(wlist.size()));
            for (size_t i = 0; i < wlist.size(); ++i) {
                const char* sz = (wlist[i].size == 0) ? "Small" : (wlist[i].size == 1 ? "Medium" : "Large");
                drawButtonRow(wlist[i].type + " (" + sz + ")", "Remove", 400 + static_cast<int>(i), false);
            }
            endSection();
        }
        beginSection("MANAGE", 2);
        drawButtonRow("Reset Default Widgets", "Reset", 259, false);
        drawButtonRow("Remove All Widgets", "Clear All", 260, false);
        endSection();
    } else if (m_tab == TAB_NOTIFICATIONS) {
        beginSection("NOTIFICATIONS", 5);
        drawToggleRow("Show Notification Banners", 36, cfg.notifBanners);
        drawToggleRow("Play Notification Sound", 7, cfg.notifSound);
        drawToggleRow("Screenshot Notifications", 37, cfg.notifScreenshot);
        drawButtonRow("Test Notification", "Send Test", 261);
        drawButtonRow("Clear Notification Center", "Clear All", 262, false);
        endSection();
    } else if (m_tab == TAB_SOUND) {
        beginSection("OUTPUT & INPUT", 5);
        std::vector<std::string> sOpts; int sAct = 0;
        for (size_t i = 0; i < snap.audioSinks.size(); ++i) { sOpts.push_back(snap.audioSinks[i].desc); if (snap.audioSinks[i].isDefault) sAct = static_cast<int>(i); }
        if (sOpts.empty()) sOpts.push_back("Default Output");
        drawDropdownRow("Output Device", 2, sOpts[sAct], sOpts, sAct);
        drawSliderRow("Output Volume", 20, static_cast<float>(snap.volumePct), 5.0f, 100.0f, std::to_string(snap.volumePct) + "%");
        drawToggleRow("Mute Output", 12, snap.muted);
        std::vector<std::string> mOpts; int mAct = 0;
        for (size_t i = 0; i < snap.audioSources.size(); ++i) { mOpts.push_back(snap.audioSources[i].desc); if (snap.audioSources[i].isDefault) mAct = static_cast<int>(i); }
        if (mOpts.empty()) mOpts.push_back("Default Input");
        drawDropdownRow("Input Device", 3, mOpts[mAct], mOpts, mAct);
        drawToggleRow("Mute Microphone", 13, snap.micMuted);
        endSection();
        beginSection("EFFECTS", 1);
        drawToggleRow("Play UI Sound Effects", 38, cfg.uiSounds);
        endSection();
    } else if (m_tab == TAB_FOCUS) {
        beginSection("FOCUS & POWER", 2);
        drawToggleRow("Do Not Disturb", 6, cfg.notifDnd);
        drawToggleRow("Keep Awake (Prevent Sleep)", 39, cfg.keepAwake);
        endSection();
    } else if (m_tab == TAB_LOCKSCREEN) {
        beginSection("LOCK SCREEN", 4);
        drawToggleRow("Show Now Playing", 40, cfg.lockShowMedia);
        drawToggleRow("Album Art Background", 41, cfg.lockAlbumBg);
        static const std::vector<std::string> clkOpts = {"Glass", "Classic", "Serif", "Thin"};
        drawDropdownRow("Clock Style", 10, clkOpts[std::clamp(cfg.lockClockStyle, 0, 3)], clkOpts, cfg.lockClockStyle);
        drawButtonRow("Lock Screen Now", "Lock", 291);
        endSection();
    } else if (m_tab == TAB_USERS) {
        beginSection("CURRENT USER", 4);
        drawButtonRow("Full Name", snap.userFullName.empty() ? "User" : snap.userFullName, 205, false);
        drawButtonRow("Account Name", snap.userName.empty() ? "user" : snap.userName, 206, false);
        drawButtonRow("Home Folder", CSystemState::homeDir(), 207, false);
        drawButtonRow("Profile Picture", "Choose…", 265);
        endSection();
    } else if (m_tab == TAB_KEYBOARD) {
        beginSection("KEYBOARD", 3);
        drawButtonRow("Active Layout (" + snap.kbLayout + ")", "Switch", 280);
        drawSliderRow("Key Repeat Rate", 25, static_cast<float>(cfg.kbRepeatRate), 15.0f, 80.0f, std::to_string(cfg.kbRepeatRate));
        drawSliderRow("Delay Until Repeat", 29, static_cast<float>(cfg.kbRepeatDelay), 150.0f, 800.0f, std::to_string(cfg.kbRepeatDelay) + " ms");
        endSection();
    } else if (m_tab == TAB_MOUSE) {
        beginSection("MOUSE", 3);
        drawSliderRow("Mouse Sensitivity", 24, cfg.mouseSens, -1.0f, 1.0f, fmtFloat(cfg.mouseSens, 2));
        drawToggleRow("Flat Acceleration", 16, cfg.mouseFlatAccel);
        drawToggleRow("Natural Scrolling", 17, cfg.naturalScroll);
        endSection();
    } else if (m_tab == TAB_TRACKPAD) {
        beginSection("TRACKPAD", 4);
        drawToggleRow("Tap to Click", 42, cfg.tpTapToClick);
        drawToggleRow("Natural Scrolling", 43, cfg.tpNaturalScroll);
        drawToggleRow("Disable While Typing", 44, cfg.tpDisableWhileTyping);
        drawSliderRow("Scroll Speed", 30, cfg.tpScrollFactor, 0.2f, 3.0f, fmtFloat(cfg.tpScrollFactor, 2));
        endSection();
    } else if (m_tab == TAB_APPS) {
        beginSection("DOCK APPLICATIONS", 1);
        drawButtonRow("Reset Dock to Detected Defaults", "Reset Dock", 270, false);
        endSection();
    } else if (m_tab == TAB_ABOUT) {
        beginSection("THIS COMPUTER", 5);
        drawButtonRow("Golden Gate 27", "v4.1.0", 299, false);
        drawButtonRow("OS", snap.osName, 299, false);
        drawButtonRow("Kernel", snap.kernelVer, 299, false);
        drawButtonRow("Processor", snap.cpuModel, 299, false);
        drawButtonRow("Memory", fmtFloat(snap.ramTotalGb, 0, " GB") + " (" + std::to_string(snap.ramPct) + "% used)", 299, false);
        endSection();
        beginSection("SESSION", 5);
        drawButtonRow("Lock Screen", "Lock", 291);
        drawButtonRow("Sleep / Suspend", "Suspend", 292);
        drawButtonRow(m_confirmPower == 3 ? "Click again to Log Out" : "Log Out Session", m_confirmPower == 3 ? "Confirm" : "Log Out", 295, m_confirmPower == 3);
        drawButtonRow(m_confirmPower == 1 ? "Click again to Reboot" : "Restart System", m_confirmPower == 1 ? "Confirm" : "Reboot", 293, m_confirmPower == 1);
        drawButtonRow(m_confirmPower == 2 ? "Click again to Shut Down" : "Shut Down System", m_confirmPower == 2 ? "Confirm" : "Shut Down", 294, m_confirmPower == 2);
        endSection();
    }

    m_maxScroll = std::max(0.0f, (ry + m_scrollY) - (viewTop + viewH - 12.f * scale));
    m_scrollTargetY = std::clamp(m_scrollTargetY, 0.0f, m_maxScroll);
    m_scrollY = std::clamp(m_scrollY, 0.0f, m_maxScroll);
    g_glassEngine.popClip();
    g_glassEngine.setQuadBlur(0.0f);

    // Active Dropdown Overlay
    if ((m_openDropId >= 0 || m_dropAnimT > 0.005f) && !m_activeDrop.items.empty()) {
        float da = contentA * easeOutCubic(m_dropAnimT);
        float dh = static_cast<float>(m_activeDrop.items.size()) * 28.f * scale + 8.f * scale;
        SGlassParams dgp;
        dgp.x = m_activeDrop.x; dgp.y = m_activeDrop.y; dgp.w = m_activeDrop.w; dgp.h = dh;
        dgp.radii = {10.f * scale, 10.f * scale, 10.f * scale, 10.f * scale};
        dgp.tintColor = panelTint; dgp.tintAmount = 0.55f; dgp.frost = 16.f * scale; dgp.glassPad = 6.f * scale; dgp.opacity = da;
        g_glassEngine.drawGlassCard(dgp, fbW, fbH);
        g_glassEngine.setQuadBlur((1.0f - easeOutCubic(m_dropAnimT)) * 4.0f * scale);
        for (size_t i = 0; i < m_activeDrop.items.size(); ++i) {
            float iy = m_activeDrop.y + 4.f * scale + i * 28.f * scale;
            if (static_cast<int>(i) == m_activeDrop.activeIdx) {
                SGLTex hi = g_texCache.getSolidPill(static_cast<int>(m_activeDrop.w - 8.f * scale), static_cast<int>(24.f * scale), 6.f * scale, acc[0], acc[1], acc[2], 0.90f);
                if (hi.id) g_glassEngine.drawTextureQuad(hi.id, m_activeDrop.x + 4.f * scale, iy + 2.f * scale, m_activeDrop.w - 8.f * scale, 24.f * scale, fbW, fbH, da);
            }
            SGLTex it = g_texCache.getText(m_activeDrop.items[i], "SF Pro Text Medium 8", 1, 1, 1, 0.96f, false, static_cast<int>(m_activeDrop.w - 20.f * scale), 1);
            if (it.id) g_glassEngine.drawTextureQuad(it.id, m_activeDrop.x + 12.f * scale, iy + (28.f * scale - it.h) * 0.5f, (float)it.w, (float)it.h, fbW, fbH, da, static_cast<int>(i) == m_activeDrop.activeIdx ? 0.0f : ink);
            m_hits.push_back({m_activeDrop.x, iy, m_activeDrop.w, 28.f * scale, 6, static_cast<int>(i)});
        }
        g_glassEngine.setQuadBlur(0.0f);
    }
}

bool CSettingsPanel::onMouseMove(SShellConfig& cfg, float mx, float my) {
    if (!m_open || m_dragSliderIdx < 0) return false;
    for (const auto& h : m_hits) {
        if (h.kind == 2 && h.idx == m_dragSliderIdx) {
            applySliderAt(cfg, h.idx, (mx - h.x) / std::max(1.0f, h.w));
            return true;
        }
    }
    return false;
}

bool CSettingsPanel::onMouseAxis(float mx, float my, float delta) {
    if (!m_open) return false;
    if (mx < m_panelX || mx > m_panelX + m_panelW || my < m_panelY || my > m_panelY + m_panelH) return false;
    if (mx < m_panelX + m_sideW) {
        m_sidebarScrollTargetY = std::clamp(m_sidebarScrollTargetY + delta * 28.0f, 0.0f, m_sidebarMaxScroll);
    } else {
        m_scrollTargetY = std::clamp(m_scrollTargetY + delta * 28.0f, 0.0f, m_maxScroll);
    }
    return true;
}

bool CSettingsPanel::onKeyUtf8(uint32_t sym, const std::string& utf8) {
    if (!m_open) return false;
    if (sym == XKB_KEY_Escape) {
        if (m_searchFocused && !m_searchQuery.empty()) { m_searchQuery.clear(); return true; }
        close();
        return true;
    }
    if (!m_searchFocused) return false;
    if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) {
        m_searchFocused = false;
        return true;
    }
    if (sym == XKB_KEY_BackSpace) {
        if (!m_searchQuery.empty()) m_searchQuery.pop_back();
        return true;
    }
    if (!utf8.empty() && static_cast<unsigned char>(utf8[0]) >= 0x20) {
        m_searchQuery += utf8;
        return true;
    }
    return false;
}

bool CSettingsPanel::onMouseButton(SShellConfig& cfg, const SSystemSnapshot& snap,
                                   CNotifDaemon& notifs, CDesktopWidgets& widgets,
                                   float mx, float my, bool pressed) {
    if (!m_open) return false;
    if (!pressed) { m_dragSliderIdx = -1; return true; }

    if (mx < m_panelX || mx > m_panelX + m_panelW || my < m_panelY || my > m_panelY + m_panelH) {
        close();
        return true;
    }

    if (m_openDropId >= 0) {
        for (const auto& h : m_hits) {
            if (h.kind == 6 && mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
                int opt = h.idx;
                if (m_openDropId == 1 && static_cast<size_t>(opt) < snap.wifiNets.size()) {
                    CSystemState::spawnDetached("nmcli dev wifi connect '" + snap.wifiNets[opt].ssid + "'");
                } else if (m_openDropId == 2 && static_cast<size_t>(opt) < snap.audioSinks.size()) {
                    g_sysState.setDefaultSink(snap.audioSinks[opt].name);
                } else if (m_openDropId == 3 && static_cast<size_t>(opt) < snap.audioSources.size()) {
                    g_sysState.setDefaultSource(snap.audioSources[opt].name);
                } else if (m_openDropId == 4) {
                    const char* scales[3] = {"1", "1.25", "1.5"};
                    CSystemState::spawnDetached(std::string("hyprctl keyword monitor \",preferred,auto,") + scales[std::clamp(opt, 0, 2)] + "\"");
                } else if (m_openDropId == 5) { cfg.glassTintPreset = std::clamp(opt, 0, 5); cfg.save(); }
                else if (m_openDropId == 6) {
                    if (opt == 0) { cfg.glassFrost = 12.f; cfg.glassIor = 1.46f; cfg.glassBezel = 9.f; cfg.glassThickness = 8.f; cfg.glassDispersion = 0.028f; cfg.glassRim = 0.52f; }
                    else if (opt == 1) { cfg.glassFrost = 4.f; cfg.glassIor = 1.54f; cfg.glassBezel = 12.f; cfg.glassThickness = 12.f; cfg.glassDispersion = 0.06f; cfg.glassRim = 0.78f; }
                    else { cfg.glassFrost = 22.f; cfg.glassIor = 1.38f; cfg.glassBezel = 8.f; cfg.glassThickness = 6.f; cfg.glassDispersion = 0.015f; cfg.glassRim = 0.35f; }
                    cfg.save();
                } else if (m_openDropId == 7) { cfg.dockBgMode = std::clamp(opt, 0, 2); cfg.save(); }
                else if (m_openDropId == 8) { cfg.barBgMode = std::clamp(opt, 0, 3); cfg.save(); }
                else if (m_openDropId == 9) {
                    static const char* po[3] = {"power-saver", "balanced", "performance"};
                    CSystemState::spawnDetached(std::string("powerprofilesctl set ") + po[std::clamp(opt, 0, 2)]);
                    g_sysState.triggerPoll();
                } else if (m_openDropId == 10) {
                    cfg.lockClockStyle = std::clamp(opt, 0, 3); cfg.save();
                }
                m_openDropId = -1;
                return true;
            }
        }
        m_openDropId = -1;
    }

    m_searchFocused = false;
    for (const auto& h : m_hits) {
        if (mx < h.x || mx > h.x + h.w || my < h.y || my > h.y + h.h) continue;
        if (h.kind == 0) { openTab(h.idx); return true; }
        if (h.kind == 1) { close(); return true; }
        if (h.kind == 7) { goBack(); return true; }
        if (h.kind == 8) { goForward(); return true; }
        if (h.kind == 9) { m_searchFocused = true; return true; }
        if (h.kind == 10) { m_searchQuery.clear(); m_searchFocused = true; return true; }
        if (h.kind == 11) { cfg.accentPreset = std::clamp(h.idx, 0, 7); cfg.save(); return true; }
        if (h.kind == 2) { m_dragSliderIdx = h.idx; applySliderAt(cfg, h.idx, (mx - h.x) / std::max(1.f, h.w)); return true; }
        if (h.kind == 5) { m_openDropId = (m_openDropId == h.idx ? -1 : h.idx); if (m_openDropId >= 0) m_dropAnimT = 0.0f; return true; }
        if (h.kind == 3) {
            switch (h.idx) {
                case 0: cfg.darkMode = !cfg.darkMode; break;
                case 1: cfg.dockAutohide = !cfg.dockAutohide; break;
                case 2: cfg.dockShowDots = !cfg.dockShowDots; break;
                case 3: cfg.barAutohide = !cfg.barAutohide; break;
                case 4: cfg.showWorkspaces = !cfg.showWorkspaces; break;
                case 5: cfg.showWidgets = !cfg.showWidgets; break;
                case 6: cfg.notifDnd = !cfg.notifDnd; notifs.setOptions(cfg.notifDnd, cfg.notifSound, cfg.notifBanners); break;
                case 7: cfg.notifSound = !cfg.notifSound; notifs.setOptions(cfg.notifDnd, cfg.notifSound, cfg.notifBanners); break;
                case 10: CSystemState::spawnDetached(snap.wifiEnabled ? "nmcli radio wifi off" : "nmcli radio wifi on"); g_sysState.triggerPoll(); break;
                case 11: CSystemState::spawnDetached(snap.btEnabled ? "bluetoothctl power off" : "bluetoothctl power on"); g_sysState.triggerPoll(); break;
                case 12: CSystemState::spawnDetached("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"); g_sysState.triggerPoll(); break;
                case 13: CSystemState::spawnDetached("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"); g_sysState.triggerPoll(); break;
                case 14: cfg.winShadows = !cfg.winShadows; CSystemState::hyprKeyword("decoration:shadow:enabled", cfg.winShadows ? "1" : "0"); break;
                case 15: cfg.vrrEnabled = !cfg.vrrEnabled; CSystemState::hyprKeyword("misc:vrr", cfg.vrrEnabled ? "1" : "0"); break;
                case 16: cfg.mouseFlatAccel = !cfg.mouseFlatAccel; CSystemState::hyprKeyword("input:accel_profile", cfg.mouseFlatAccel ? "flat" : "adaptive"); break;
                case 17: cfg.naturalScroll = !cfg.naturalScroll; CSystemState::hyprKeyword("input:natural_scroll", cfg.naturalScroll ? "1" : "0"); break;
                case 18: {
                    std::string p = CSystemState::homeDir() + "/.config/goldengate/autostart";
                    std::error_code ec;
                    if (fs::exists(p, ec)) fs::remove(p, ec);
                    else { fs::create_directories(fs::path(p).parent_path(), ec); std::ofstream o(p); o << "1\n"; }
                    break;
                }
                case 19: cfg.barShowWeather = !cfg.barShowWeather; break;
                case 20: cfg.winTrafficPill = !cfg.winTrafficPill; break;
                case 21: cfg.showTopBar = !cfg.showTopBar; break;
                case 22: cfg.showDock = !cfg.showDock; break;
                case 23: cfg.nightShift = !cfg.nightShift; g_sysState.setNightShift(cfg.nightShift, cfg.nightShiftTemp); break;
                case 24: cfg.gameMode = !cfg.gameMode; g_sysState.setGameMode(cfg.gameMode); break;
                case 25: cfg.gameModeAuto = !cfg.gameModeAuto; break;
                case 26: cfg.dockShowLabels = !cfg.dockShowLabels; break;
                case 27: cfg.dockBounce = !cfg.dockBounce; break;
                case 28: cfg.dockShowTrash = !cfg.dockShowTrash; break;
                case 29: cfg.clock24h = !cfg.clock24h; break;
                case 30: cfg.barShowDate = !cfg.barShowDate; break;
                case 31: cfg.barShowSeconds = !cfg.barShowSeconds; break;
                case 32: cfg.weekStartsMonday = !cfg.weekStartsMonday; break;
                case 33: cfg.barShowBattery = !cfg.barShowBattery; break;
                case 34: widgets.setEditMode(!widgets.isEditMode()); break;
                case 35: cfg.weatherFahrenheit = !cfg.weatherFahrenheit; break;
                case 36: cfg.notifBanners = !cfg.notifBanners; notifs.setOptions(cfg.notifDnd, cfg.notifSound, cfg.notifBanners); break;
                case 37: cfg.notifScreenshot = !cfg.notifScreenshot; break;
                case 38: cfg.uiSounds = !cfg.uiSounds; break;
                case 39: cfg.keepAwake = !cfg.keepAwake; g_sysState.setKeepAwake(cfg.keepAwake); break;
                case 40: cfg.lockShowMedia = !cfg.lockShowMedia; break;
                case 41: cfg.lockAlbumBg = !cfg.lockAlbumBg; break;
                case 42: cfg.tpTapToClick = !cfg.tpTapToClick; CSystemState::hyprKeyword("input:touchpad:tap-to-click", cfg.tpTapToClick ? "1" : "0"); break;
                case 43: cfg.tpNaturalScroll = !cfg.tpNaturalScroll; CSystemState::hyprKeyword("input:touchpad:natural_scroll", cfg.tpNaturalScroll ? "1" : "0"); break;
                case 44: cfg.tpDisableWhileTyping = !cfg.tpDisableWhileTyping; CSystemState::hyprKeyword("input:touchpad:disable_while_typing", cfg.tpDisableWhileTyping ? "1" : "0"); break;
                default:
                    if (h.idx >= 50 && h.idx < 64) {
                        static const char* kIds[14] = {"wifi","bluetooth","airplane","focus","gaming","record","nightshift","keepawake","darkmode","screenshot","nowplaying","sound","display","power"};
                        std::string target = kIds[h.idx - 50];
                        std::istringstream ss(cfg.ccControls);
                        std::string tok, out;
                        bool found = false;
                        while (std::getline(ss, tok, ',')) {
                            if (tok.empty()) continue;
                            if (tok == target) { found = true; continue; }
                            if (!out.empty()) out += ",";
                            out += tok;
                        }
                        if (!found) {
                            if (!out.empty()) out += ",";
                            out += target;
                        }
                        cfg.ccControls = out;
                    }
                    break;
            }
            cfg.save();
            return true;
        }
        if (h.kind == 4) {
            if (h.idx == 3) { cfg.resetDefaults(); cfg.save(); }
            else if (h.idx == 200) { CSystemState::spawnDetached("nmcli dev wifi rescan"); g_sysState.triggerPoll(); }
            else if (h.idx == 220) { CSystemState::spawnDetached("bluetoothctl --timeout 10 scan on"); g_sysState.triggerPoll(); }
            else if (h.idx >= 230 && h.idx < 240) {
                size_t bi = static_cast<size_t>(h.idx - 230);
                if (bi < snap.btDevices.size()) {
                    CSystemState::spawnDetached(std::string("bluetoothctl ") + (snap.btDevices[bi].connected ? "disconnect " : "connect ") + snap.btDevices[bi].mac);
                    g_sysState.triggerPoll();
                }
            } else if (h.idx == 250) { close(); CSystemState::hyprDispatch("goldengate:controlcenter"); }
            else if (h.idx == 251) { cfg.ccControls = "wifi,nowplaying,record,focus,gaming,keepawake,nightshift,bluetooth,sound,display"; cfg.save(); }
            else if (h.idx == 252) { g_sysState.refreshWeather(); }
            else if (h.idx == 253) { widgets.addWidget("clock", 0); }
            else if (h.idx == 254) { widgets.addWidget("calendar", 0); }
            else if (h.idx == 255) { widgets.addWidget("weather", 1); }
            else if (h.idx == 256) { widgets.addWidget("player", 1); }
            else if (h.idx == 257) { widgets.addWidget("system", 0); }
            else if (h.idx == 258) {
                std::thread([&widgets]() {
                    FILE* p = popen("zenity --file-selection --title='Choose Widget Image' --file-filter='Images | *.png *.jpg *.jpeg *.webp' 2>/dev/null || kdialog --getopenfilename ~ '*.png *.jpg *.jpeg *.webp' 2>/dev/null", "r");
                    if (!p) return;
                    char buf[1024]; std::string path;
                    if (fgets(buf, sizeof(buf), p)) path = buf;
                    pclose(p);
                    while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
                    if (path.empty()) return;
                    std::error_code ec;
                    std::string dir = CSystemState::homeDir() + "/.config/goldengate/widgets/images";
                    fs::create_directories(dir, ec);
                    std::string dst = dir + "/" + fs::path(path).filename().string();
                    fs::copy_file(path, dst, fs::copy_options::overwrite_existing, ec);
                    postToMainLoop([&widgets, dst]() {
                        widgets.addWidget("image", 0, dst);
                    });
                    postDamageMonitor();
                }).detach();
            }
            else if (h.idx == 259) { widgets.resetDefaults(); }
            else if (h.idx == 260) { widgets.clearWidgets(); }
            else if (h.idx == 261) { notifs.sendTestNotification(); }
            else if (h.idx == 262) { notifs.clearAll(); }
            else if (h.idx == 265) {
                std::thread([]() {
                    FILE* p = popen("zenity --file-selection --title='Choose Profile Picture' --file-filter='Images | *.png *.jpg *.jpeg *.webp' 2>/dev/null || kdialog --getopenfilename ~ '*.png *.jpg *.jpeg *.webp' 2>/dev/null", "r");
                    if (!p) return;
                    char buf[1024]; std::string path;
                    if (fgets(buf, sizeof(buf), p)) path = buf;
                    pclose(p);
                    while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
                    if (path.empty()) return;
                    std::error_code ec;
                    fs::copy_file(path, CSystemState::homeDir() + "/.face", fs::copy_options::overwrite_existing, ec);
                    g_sysState.triggerPoll();
                }).detach();
            }
            else if (h.idx == 266) {
                std::thread([&cfg]() {
                    FILE* p = popen("zenity --entry --title='Weather City' --text='City name (empty for auto):' 2>/dev/null || kdialog --inputbox 'City name (empty for auto):' 2>/dev/null", "r");
                    if (!p) return;
                    char buf[256]; std::string city;
                    if (fgets(buf, sizeof(buf), p)) city = buf;
                    pclose(p);
                    while (!city.empty() && (city.back() == '\n' || city.back() == '\r')) city.pop_back();
                    postToMainLoop([&cfg, city]() {
                        cfg.weatherCustomCity = city;
                        cfg.save();
                        g_sysState.setWeatherCity(city);
                    });
                }).detach();
            }
            else if (h.idx >= 400) {
                size_t wi = static_cast<size_t>(h.idx - 400);
                const auto& wl = widgets.widgets();
                if (wi < wl.size()) widgets.removeWidget(wl[wi].id);
            }
            else if (h.idx == 270) {
                std::error_code ec;
                fs::remove(CSystemState::homeDir() + "/.config/goldengate/dock.conf", ec);
                CSystemState::spawnDetached("ggate reload");
            } else if (h.idx == 280) {
                CSystemState::spawnDetached("hyprctl switchxkblayout all next");
                g_sysState.triggerPoll();
            } else if (h.idx == 291) { close(); CSystemState::hyprDispatch("goldengate:lock"); }
            else if (h.idx == 292) { close(); CSystemState::hyprDispatch("goldengate:lock"); CSystemState::spawnDetached("systemctl suspend"); }
            else if (h.idx == 293) {
                if (m_confirmPower == 1) { m_confirmPower = 0; close(); CSystemState::spawnDetached("systemctl reboot"); }
                else m_confirmPower = 1;
            } else if (h.idx == 294) {
                if (m_confirmPower == 2) { m_confirmPower = 0; close(); CSystemState::spawnDetached("systemctl poweroff"); }
                else m_confirmPower = 2;
            } else if (h.idx == 295) {
                if (m_confirmPower == 3) { m_confirmPower = 0; close(); CSystemState::spawnDetached("hyprctl dispatch exit"); }
                else m_confirmPower = 3;
            } else if (h.idx == 296) { CSystemState::spawnDetached("xdg-open ~/.config/goldengate"); }
            else if (h.idx == 297) { close(); CSystemState::spawnDetached("ggate reload"); }
            else if (h.idx >= 300) {
                const auto& wps = getWallpapers();
                size_t wi = static_cast<size_t>(h.idx - 300);
                if (wi < wps.size()) {
                    cfg.wallpaperPath = wps[wi].path; cfg.save();
                    CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-set-bg \"" + wps[wi].path + "\"");
                }
            }
            return true;
        }
    }
    return true;
}

bool CSettingsPanel::isHoveringInteractive(float mx, float my) const {
    if (!m_open) return false;
    for (const auto& h : m_hits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) return true;
    }
    return false;
}
