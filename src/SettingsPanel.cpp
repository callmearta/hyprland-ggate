#include "SettingsPanel.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"
#include "ShellOverlay.hpp"
#include "SystemState.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <GLES3/gl32.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::string fmtFloat(float v, int dec, const char* suffix = "") {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f%s", dec, v, suffix);
    return buf;
}

struct SWallpaperEntry {
    std::string id;
    std::string name;
    std::string path;
};

const std::vector<SWallpaperEntry>& getWallpapers() {
    static std::vector<SWallpaperEntry> list;
    if (!list.empty()) return list;
    const std::string h = CSystemState::homeDir();
    auto tryAdd = [&](const std::string& id, const std::string& name, const std::string& p) {
        std::error_code ec;
        if (std::filesystem::exists(p, ec)) list.push_back({id, name, p});
    };
    tryAdd("gg-dusk", "Golden Gate Dusk", h + "/.local/share/hyprland-ggate/wallpapers/MacGoldenGate-Dusk.png");
    tryAdd("gg-day", "Golden Gate Day", h + "/.local/share/hyprland-ggate/wallpapers/MacGoldenGate-Day.png");
    std::error_code ec;
    for (const auto& base : {h + "/.local/share/hyprland-ggate/wallpapers", h + "/.local/share/wallpapers"}) {
        if (!std::filesystem::exists(base, ec)) continue;
        for (const auto& ent : std::filesystem::directory_iterator(base, ec)) {
            if (list.size() >= 18) break;
            if (ent.is_regular_file()) {
                std::string p = ent.path().string();
                std::string fn = ent.path().stem().string();
                if (fn == "MacGoldenGate-Dusk" || fn == "MacGoldenGate-Day") continue;
                list.push_back({fn, fn, p});
            }
        }
    }
    return list;
}
} // namespace

void CSettingsPanel::tick(float dt) {
    m_lastDt = dt;
    float prev = m_animT;
    if (m_open) m_animT = std::min(1.0f, m_animT + dt / 0.20f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.14f);
    m_animating = (std::abs(m_animT - prev) > 0.0005f);

    if (std::abs(m_scrollTargetY - m_scrollY) > 0.4f) {
        m_scrollY += (m_scrollTargetY - m_scrollY) * (1.0f - std::exp(-18.0f * dt));
        m_animating = true;
    } else {
        m_scrollY = m_scrollTargetY;
    }

    float prevTab = m_tabFadeT;
    m_tabFadeT = std::min(1.0f, m_tabFadeT + dt / 0.18f);
    if (std::abs(m_tabFadeT - prevTab) > 0.0005f) m_animating = true;

    float prevDrop = m_dropAnimT;
    if (m_openDropId >= 0) m_dropAnimT = std::min(1.0f, m_dropAnimT + dt / 0.16f);
    else m_dropAnimT = 0.0f;
    if (std::abs(m_dropAnimT - prevDrop) > 0.0005f) m_animating = true;

    if (!m_tabPillInit) {
        m_tabPillY = static_cast<float>(m_tab);
        m_tabPillInit = true;
    } else if (std::abs(static_cast<float>(m_tab) - m_tabPillY) > 0.005f) {
        m_tabPillY += (static_cast<float>(m_tab) - m_tabPillY) * (1.0f - std::exp(-22.0f * dt));
        m_animating = true;
    } else {
        m_tabPillY = static_cast<float>(m_tab);
    }
}

void CSettingsPanel::applySliderAt(SShellConfig& cfg, int idx, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (idx) {
        case 0: cfg.glassFrost = t * 30.0f; break;
        case 1: cfg.glassIor = 1.0f + t * 1.2f; break;
        case 2: cfg.glassBezel = 1.0f + t * 23.0f; break;
        case 3: cfg.glassThickness = t * 24.0f; break;
        case 4: cfg.glassDispersion = t * 0.25f; break;
        case 5: cfg.glassRim = t * 1.2f; break;
        case 6: cfg.glassSaturation = 0.5f + t * 1.5f; break;
        case 7: cfg.glassTint = t * 0.85f; break;
        case 8: cfg.glassShadow = t * 0.80f; break;
        case 10: cfg.autohideDelayMs = static_cast<int>(50.0f + t * 1450.0f); break;
        case 11: cfg.dockIconSize = 36.0f + t * 36.0f; break;
        case 12: cfg.dockHoverScale = 1.0f + t * 0.65f; break;
        case 13: cfg.dockHoverRadius = 60.0f + t * 140.0f; break;
        case 14: cfg.dockGap = 2.0f + t * 14.0f; break;
        case 15: cfg.dockRadius = 8.0f + t * 24.0f; break;
        case 16: cfg.dockOpacity = 0.25f + t * 0.75f; break;
        case 17: cfg.dockTint = t * 0.85f; break;
        case 18: cfg.barOpacity = 0.25f + t * 0.75f; break;
        case 19: cfg.barTint = t * 0.85f; break;
        case 26: cfg.barHeight = 26.0f + t * 12.0f; break;
        case 20: {
            int pct = static_cast<int>(5.0f + t * 95.0f);
            CSystemState::spawnDetached("wpctl set-volume @DEFAULT_AUDIO_SINK@ " + std::to_string(pct) + "%");
            g_sysState.triggerPoll();
            break;
        }
        case 21: {
            int pct = static_cast<int>(5.0f + t * 95.0f);
            CSystemState::spawnDetached("brightnessctl set " + std::to_string(pct) + "%");
            g_sysState.triggerPoll();
            break;
        }
        case 22:
            cfg.winRounding = t * 28.0f;
            CSystemState::spawnDetached("hyprctl keyword decoration:rounding " + std::to_string(static_cast<int>(cfg.winRounding)));
            break;
        case 23:
            cfg.winGaps = t * 20.0f;
            CSystemState::spawnDetached("hyprctl keyword general:gaps_in " + std::to_string(static_cast<int>(cfg.winGaps)));
            break;
        case 24:
            cfg.mouseSens = -1.0f + t * 2.0f;
            CSystemState::spawnDetached("hyprctl keyword input:sensitivity " + fmtFloat(cfg.mouseSens, 2));
            break;
        case 25:
            cfg.kbRepeatRate = static_cast<int>(15.0f + t * 65.0f);
            CSystemState::spawnDetached("hyprctl keyword input:repeat_rate " + std::to_string(cfg.kbRepeatRate));
            break;
        default: break;
    }
}

void CSettingsPanel::draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale) {
    m_hits.clear();
    if (m_animT <= 0.005f) return;

    const float ease = easeOutCubic(m_animT);
    const float sc = 0.95f + 0.05f * ease;
    const float pw = 860.0f * scale * sc;
    const float ph = 620.0f * scale * sc;
    const float px = (fbW - pw) * 0.5f;
    const float py = (fbH - ph) * 0.5f + (1.0f - ease) * 14.0f * scale;

    m_panelX = px; m_panelY = py; m_panelW = pw; m_panelH = ph;

    SGlassParams gp;
    gp.x = px; gp.y = py; gp.w = pw; gp.h = ph;
    gp.radii = {22.f * scale, 22.f * scale, 22.f * scale, 22.f * scale};
    gp.tintColor = cfg.tintRgb();
    gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
    gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale;
    gp.rim = cfg.glassRim; gp.saturation = cfg.glassSaturation; gp.glassPad = 12.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = ease;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);

    // Sidebar
    const float sideW = 194.0f * scale * sc;
    SGLTex sideBg = g_texCache.getSolidPill(static_cast<int>(sideW), static_cast<int>(ph - 16.f * scale), 16.f * scale, 0.f, 0.f, 0.f, 0.18f);
    if (sideBg.id) g_glassEngine.drawTextureQuad(sideBg.id, px + 8.f * scale, py + 8.f * scale, sideW, ph - 16.f * scale, fbW, fbH, ease);

    SGLTex appTitle = g_texCache.getText("GoldenGate", "SF Pro Text Bold 14", 1, 1, 1, 0.96f, false);
    SGLTex appSub = g_texCache.getText("System Settings", "SF Pro Text 9", 1, 1, 1, 0.60f, false);
    if (appTitle.id) g_glassEngine.drawTextureQuad(appTitle.id, px + 22.f * scale, py + 22.f * scale, (float)appTitle.w, (float)appTitle.h, fbW, fbH, ease);
    if (appSub.id) g_glassEngine.drawTextureQuad(appSub.id, px + 22.f * scale, py + 44.f * scale, (float)appSub.w, (float)appSub.h, fbW, fbH, ease);

    const char* tabs[] = {
        "Network", "Bluetooth", "Sound", "Display", "Input",
        "Liquid Glass", "Dock", "Top Bar", "Background", "Power & About"
    };
    const float pillW = sideW - 14.f * scale;
    const float pillH = 31.f * scale;
    SGLTex pill = g_texCache.getSolidPill(static_cast<int>(pillW), static_cast<int>(pillH), 9.f * scale, 0.04f, 0.52f, 1.0f, 0.88f);
    if (pill.id) g_glassEngine.drawTextureQuad(pill.id, px + 14.f * scale, py + 76.f * scale + m_tabPillY * 36.f * scale, pillW, pillH, fbW, fbH, ease);
    for (int i = 0; i < 10; ++i) {
        float ty = py + 76.f * scale + i * 36.f * scale;
        float tx = px + 14.f * scale;
        float tw = pillW;
        float th = pillH;
        SGLTex tLbl = g_texCache.getText(tabs[i], "SF Pro Text Medium 10", 1, 1, 1, m_tab == i ? 1.0f : 0.78f, false);
        if (tLbl.id) g_glassEngine.drawTextureQuad(tLbl.id, tx + 12.f * scale, ty + (th - tLbl.h) * 0.5f, (float)tLbl.w, (float)tLbl.h, fbW, fbH, ease);
        m_hits.push_back({tx, ty, tw, th, 0, i});
    }

    // Header & Close
    const float cx = px + sideW + 24.f * scale;
    const float cw = pw - sideW - 46.f * scale;
    SGLTex hdr = g_texCache.getText(tabs[m_tab], "SF Pro Text Bold 15", 1, 1, 1, 0.98f, false);
    if (hdr.id) g_glassEngine.drawTextureQuad(hdr.id, cx, py + 20.f * scale, (float)hdr.w, (float)hdr.h, fbW, fbH, ease);

    const float closeS = 26.f * scale;
    const float closeX = px + pw - closeS - 18.f * scale;
    const float closeY = py + 18.f * scale;
    SGLTex closeBg = g_texCache.getSolidPill(static_cast<int>(closeS), static_cast<int>(closeS), closeS * 0.5f, 1, 1, 1, 0.14f);
    SGLTex closeXTex = g_texCache.getText("×", "SF Pro Text Bold 13", 1, 1, 1, 0.90f, false);
    if (closeBg.id) g_glassEngine.drawTextureQuad(closeBg.id, closeX, closeY, closeS, closeS, fbW, fbH, ease);
    if (closeXTex.id) g_glassEngine.drawTextureQuad(closeXTex.id, closeX + (closeS - closeXTex.w) * 0.5f, closeY + (closeS - closeXTex.h) * 0.5f - 1.f, (float)closeXTex.w, (float)closeXTex.h, fbW, fbH, ease);
    m_hits.push_back({closeX, closeY, closeS, closeS, 1, 0});

    // Background tab header controls (outside scroll area)
    if (m_tab == 8) {
        const float chW = 104.f * scale, chH = 26.f * scale;
        const float chX = closeX - 210.f * scale, chY = py + 17.f * scale;
        SGLTex chBg = g_texCache.getSolidPill(static_cast<int>(chW), static_cast<int>(chH), 8.f * scale, 0.04f, 0.52f, 1.0f, 0.88f);
        SGLTex chTxt = g_texCache.getText("Choose File...", "SF Pro Text Medium 9", 1, 1, 1, 0.98f, false);
        if (chBg.id) g_glassEngine.drawTextureQuad(chBg.id, chX, chY, chW, chH, fbW, fbH, ease);
        if (chTxt.id) g_glassEngine.drawTextureQuad(chTxt.id, chX + (chW - chTxt.w) * 0.5f, chY + (chH - chTxt.h) * 0.5f, (float)chTxt.w, (float)chTxt.h, fbW, fbH, ease);
        m_hits.push_back({chX, chY, chW, chH, 4, 12});

        SGLTex prevB = g_texCache.getText("<", "SF Pro Text Bold 11", 1, 1, 1, m_bgPage > 0 ? 0.92f : 0.35f, false);
        SGLTex pageT = g_texCache.getText(std::to_string(m_bgPage + 1) + " / 2", "SF Pro Text Medium 10", 1, 1, 1, 0.80f, false);
        SGLTex nextB = g_texCache.getText(">", "SF Pro Text Bold 11", 1, 1, 1, m_bgPage < 1 ? 0.92f : 0.35f, false);
        float pxOff = closeX - 96.f * scale;
        if (prevB.id) g_glassEngine.drawTextureQuad(prevB.id, pxOff, py + 22.f * scale, (float)prevB.w, (float)prevB.h, fbW, fbH, ease);
        if (pageT.id) g_glassEngine.drawTextureQuad(pageT.id, pxOff + 22.f * scale, py + 23.f * scale, (float)pageT.w, (float)pageT.h, fbW, fbH, ease);
        if (nextB.id) g_glassEngine.drawTextureQuad(nextB.id, pxOff + 60.f * scale, py + 22.f * scale, (float)nextB.w, (float)nextB.h, fbW, fbH, ease);
        m_hits.push_back({pxOff - 8.f * scale, py + 16.f * scale, 26.f * scale, 26.f * scale, 4, 10});
        m_hits.push_back({pxOff + 52.f * scale, py + 16.f * scale, 26.f * scale, 26.f * scale, 4, 11});
    }

    // Scissor-clipped scrollable content area
    const float viewTop = py + 56.f * scale;
    const float viewH = ph - 72.f * scale;
    g_glassEngine.pushClip(static_cast<int>(cx - 4.f * scale), static_cast<int>(viewTop),
                           static_cast<int>(cw + 8.f * scale), static_cast<int>(viewH));

    const float tabE = easeOutCubic(m_tabFadeT);
    const float cAlpha = ease * tabE;
    float ry = viewTop - m_scrollY + (1.0f - tabE) * 8.f * scale;
    const float rowH = 42.f * scale;

    SGLTex trBg = g_texCache.getSolidPill(164, 6, 3.f, 0, 0, 0, 0.36f);
    SGLTex trFg = g_texCache.getSolidPill(64, 6, 3.f, 0.04f, 0.52f, 1.0f, 0.95f);
    SGLTex knob = g_texCache.getSolidPill(18, 14, 7.f, 1, 1, 1, 1.f);
    SGLTex togOn = g_texCache.getSolidPill(38, 22, 11.f, 0.04f, 0.52f, 1.0f, 0.95f);
    SGLTex togOff = g_texCache.getSolidPill(38, 22, 11.f, 1, 1, 1, 0.22f);
    SGLTex togThumb = g_texCache.getSolidPill(18, 18, 9.f, 1, 1, 1, 1.f);
    SGLTex divTex = g_texCache.getSolidPill(static_cast<int>(cw - 28.f * scale), 1, 0.f, 1, 1, 1, 0.09f);

    int secRem = 0;
    auto beginSection = [&](const char* title, int rows) {
        if (ry > viewTop - m_scrollY + 2.f) ry += 10.f * scale;
        SGLTex st = g_texCache.getText(title, "SF Pro Text Bold 9", 1, 1, 1, 0.56f, false);
        if (st.id) g_glassEngine.drawTextureQuad(st.id, cx + 6.f * scale, ry, (float)st.w, (float)st.h, fbW, fbH, ease);
        ry += 20.f * scale;
        float ch = rows * rowH;
        SGLTex card = g_texCache.getSolidPill(static_cast<int>(cw), static_cast<int>(ch), 12.f * scale, 1, 1, 1, 0.075f, 0.10f);
        if (card.id) g_glassEngine.drawTextureQuad(card.id, cx, ry, cw, ch, fbW, fbH, ease);
        secRem = rows;
    };

    auto stepRow = [&]() {
        secRem--;
        if (secRem > 0 && divTex.id) {
            g_glassEngine.drawTextureQuad(divTex.id, cx + 14.f * scale, ry + rowH - 1.f, cw - 28.f * scale, 1.f, fbW, fbH, ease);
        }
        ry += rowH;
    };

    auto drawSliderRow = [&](const char* label, int idx, float val, float minV, float maxV, const std::string& valStr) {
        SGLTex lbl = g_texCache.getText(label, "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, cx + 16.f * scale, ry + (rowH - lbl.h) * 0.5f, (float)lbl.w, (float)lbl.h, fbW, fbH, ease);
        float t = std::clamp((val - minV) / (maxV - minV), 0.0f, 1.0f);
        float slW = 164.f * scale, slX = cx + cw - slW - 16.f * scale, slY = ry + (rowH - 6.f * scale) * 0.5f;
        if (trBg.id) g_glassEngine.drawTextureQuad(trBg.id, slX, slY, slW, 6.f * scale, fbW, fbH, ease);
        if (trFg.id) g_glassEngine.drawTextureQuad(trFg.id, slX, slY, std::max(6.f * scale, slW * t), 6.f * scale, fbW, fbH, ease);
        if (knob.id) g_glassEngine.drawTextureQuad(knob.id, slX + (slW - 18.f * scale) * t, ry + (rowH - 14.f * scale) * 0.5f, 18.f * scale, 14.f * scale, fbW, fbH, ease);
        SGLTex vTex = g_texCache.getText(valStr, "SF Pro Text 9", 1, 1, 1, 0.68f, false);
        if (vTex.id) g_glassEngine.drawTextureQuad(vTex.id, slX - vTex.w - 12.f * scale, ry + (rowH - vTex.h) * 0.5f, (float)vTex.w, (float)vTex.h, fbW, fbH, ease);
        m_hits.push_back({slX - 6.f * scale, ry, slW + 12.f * scale, rowH, 2, idx, minV, maxV});
        stepRow();
    };

    auto drawToggleRow = [&](const char* label, int idx, bool on) {
        float targetT = on ? 1.0f : 0.0f;
        auto itT = m_toggleAnim.find(idx);
        float tVal = (itT == m_toggleAnim.end()) ? targetT : itT->second;
        if (std::abs(targetT - tVal) > 0.005f) {
            tVal += (targetT - tVal) * (1.0f - std::exp(-22.0f * m_lastDt));
            m_animating = true;
        } else {
            tVal = targetT;
        }
        m_toggleAnim[idx] = tVal;
        SGLTex lbl = g_texCache.getText(label, "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, cx + 16.f * scale, ry + (rowH - lbl.h) * 0.5f, (float)lbl.w, (float)lbl.h, fbW, fbH, cAlpha);
        float tw = 38.f * scale, th = 22.f * scale, tx = cx + cw - tw - 16.f * scale, ty = ry + (rowH - th) * 0.5f;
        if (togOff.id) g_glassEngine.drawTextureQuad(togOff.id, tx, ty, tw, th, fbW, fbH, cAlpha);
        if (togOn.id && tVal > 0.01f) g_glassEngine.drawTextureQuad(togOn.id, tx, ty, tw, th, fbW, fbH, cAlpha * tVal);
        float thumbX = tx + 2.f * scale + (tw - 22.f * scale) * tVal;
        if (togThumb.id) g_glassEngine.drawTextureQuad(togThumb.id, thumbX, ty + 2.f * scale, 18.f * scale, 18.f * scale, fbW, fbH, cAlpha);
        m_hits.push_back({tx - 6.f * scale, ry, tw + 12.f * scale, rowH, 3, idx});
        stepRow();
    };

    auto drawButtonRow = [&](const std::string& label, const std::string& btnText, int idx, bool active = true) {
        SGLTex lbl = g_texCache.getText(label, "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, cx + 16.f * scale, ry + (rowH - lbl.h) * 0.5f, std::min(cw - 144.f * scale, (float)lbl.w), (float)lbl.h, fbW, fbH, ease);
        float bw = 104.f * scale, bh = 26.f * scale, bx = cx + cw - bw - 16.f * scale, by = ry + (rowH - bh) * 0.5f;
        SGLTex bBg = g_texCache.getSolidPill(static_cast<int>(bw), static_cast<int>(bh), 8.f * scale, active ? 0.04f : 1.f, active ? 0.52f : 1.f, 1.f, active ? 0.85f : 0.16f);
        SGLTex bTxt = g_texCache.getText(btnText, "SF Pro Text Medium 9", 1, 1, 1, 0.98f, false);
        if (bBg.id) g_glassEngine.drawTextureQuad(bBg.id, bx, by, bw, bh, fbW, fbH, ease);
        if (bTxt.id) g_glassEngine.drawTextureQuad(bTxt.id, bx + (bw - bTxt.w) * 0.5f, by + (bh - bTxt.h) * 0.5f, (float)bTxt.w, (float)bTxt.h, fbW, fbH, ease);
        m_hits.push_back({bx, by, bw, bh, 4, idx});
        stepRow();
    };

    auto drawInfoRow = [&](const std::string& label, const std::string& value) {
        SGLTex lbl = g_texCache.getText(label, "SF Pro Text Medium 10", 1, 1, 1, 0.90f, false);
        SGLTex val = g_texCache.getText(value, "SF Pro Text 9", 1, 1, 1, 0.66f, false);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, cx + 16.f * scale, ry + (rowH - lbl.h) * 0.5f, (float)lbl.w, (float)lbl.h, fbW, fbH, ease);
        if (val.id) g_glassEngine.drawTextureQuad(val.id, cx + cw - std::min(cw * 0.62f, (float)val.w) - 16.f * scale, ry + (rowH - val.h) * 0.5f, std::min(cw * 0.62f, (float)val.w), (float)val.h, fbW, fbH, ease);
        stepRow();
    };

    auto drawDropdownRow = [&](const char* label, int dropId, const std::string& curText, const std::vector<std::string>& opts, int activeIdx) {
        SGLTex lbl = g_texCache.getText(label, "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, cx + 16.f * scale, ry + (rowH - lbl.h) * 0.5f, (float)lbl.w, (float)lbl.h, fbW, fbH, ease);
        float dw = 216.f * scale, dh = 26.f * scale, dx = cx + cw - dw - 16.f * scale, dy = ry + (rowH - dh) * 0.5f;
        SGLTex dBg = g_texCache.getSolidPill(static_cast<int>(dw), static_cast<int>(dh), 8.f * scale, 1, 1, 1, 0.14f, 0.16f);
        SGLTex dTxt = g_texCache.getText(curText, "SF Pro Text Medium 9", 1, 1, 1, 0.94f, false);
        SGLTex chev = g_texCache.getText("⌄", "SF Pro Text Bold 10", 1, 1, 1, 0.72f, false);
        if (dBg.id) g_glassEngine.drawTextureQuad(dBg.id, dx, dy, dw, dh, fbW, fbH, ease);
        if (dTxt.id) g_glassEngine.drawTextureQuad(dTxt.id, dx + 10.f * scale, dy + (dh - dTxt.h) * 0.5f, std::min(dw - 30.f * scale, (float)dTxt.w), (float)dTxt.h, fbW, fbH, ease);
        if (chev.id) g_glassEngine.drawTextureQuad(chev.id, dx + dw - 18.f * scale, dy + (dh - chev.h) * 0.5f - 1.f, (float)chev.w, (float)chev.h, fbW, fbH, ease);
        m_hits.push_back({dx, dy, dw, dh, 5, dropId});
        if (m_openDropId == dropId) {
            m_activeDrop = {dropId, dx, dy + dh + 4.f * scale, dw, activeIdx, opts};
        }
        stepRow();
    };

    if (m_tab == 0) { // Network
        beginSection("ACTIVE CONNECTION", 2);
        drawInfoRow("Ethernet", snap.ethConnected ? (snap.ethName + (snap.ipAddr.empty() ? "" : (" (" + snap.ipAddr + ")"))) : "Disconnected");
        drawInfoRow("VPN", snap.vpnActive ? ("Active (" + snap.vpnName + ")") : "Off");

        beginSection("WI-FI", 3);
        drawToggleRow("Wi-Fi Radio", 10, snap.wifiEnabled);
        std::vector<std::string> wOpts;
        int wAct = 0;
        for (size_t i = 0; i < snap.wifiNets.size(); ++i) {
            wOpts.push_back(snap.wifiNets[i].ssid + " (" + std::to_string(snap.wifiNets[i].signal) + "%)");
            if (snap.wifiNets[i].active) wAct = static_cast<int>(i);
        }
        if (wOpts.empty()) wOpts.push_back("No Networks Found");
        drawDropdownRow("Network", 1, snap.wifiEnabled ? snap.wifiSsid : "Off", wOpts, wAct);
        drawButtonRow("Nearby Networks", "Rescan", 200);
    } else if (m_tab == 1) { // Bluetooth
        beginSection("BLUETOOTH RADIO", 2);
        drawToggleRow("Bluetooth Power", 11, snap.btEnabled);
        drawButtonRow("Discover Devices", "Scan 10s", 220);
        if (!snap.btDevices.empty()) {
            beginSection("PAIRED DEVICES", static_cast<int>(std::min<size_t>(snap.btDevices.size(), 6)));
            for (size_t i = 0; i < snap.btDevices.size() && i < 6; ++i) {
                const auto& d = snap.btDevices[i];
                drawButtonRow(d.name, d.connected ? "Disconnect" : "Connect", 230 + static_cast<int>(i), !d.connected);
            }
        }
    } else if (m_tab == 2) { // Sound
        beginSection("OUTPUT", 3);
        std::vector<std::string> sOpts;
        int sAct = 0;
        for (size_t i = 0; i < snap.audioSinks.size(); ++i) {
            sOpts.push_back(snap.audioSinks[i].desc);
            if (snap.audioSinks[i].isDefault) sAct = static_cast<int>(i);
        }
        if (sOpts.empty()) sOpts.push_back("Default Output");
        drawDropdownRow("Output Device", 2, sOpts[sAct], sOpts, sAct);
        drawSliderRow("Output Volume", 20, static_cast<float>(snap.volumePct), 5.0f, 100.0f, std::to_string(snap.volumePct) + "%");
        drawToggleRow("Mute Output", 12, snap.muted);

        beginSection("INPUT", 2);
        std::vector<std::string> mOpts;
        int mAct = 0;
        for (size_t i = 0; i < snap.audioSources.size(); ++i) {
            mOpts.push_back(snap.audioSources[i].desc);
            if (snap.audioSources[i].isDefault) mAct = static_cast<int>(i);
        }
        if (mOpts.empty()) mOpts.push_back("Default Microphone");
        drawDropdownRow("Input Device", 3, mOpts[mAct], mOpts, mAct);
        drawToggleRow("Mute Microphone", 13, snap.micMuted);
    } else if (m_tab == 3) { // Display
        beginSection("MONITOR", 4);
        std::string dispInfo = "Active Monitor";
        if (auto m = Desktop::focusState()->monitor()) {
            dispInfo = m->m_name + " · " + std::to_string(static_cast<int>(m->m_pixelSize.x)) + "×" +
                       std::to_string(static_cast<int>(m->m_pixelSize.y)) + " @ " +
                       std::to_string(static_cast<int>(m->m_refreshRate)) + "Hz";
        }
        drawInfoRow("Display", dispInfo);
        drawSliderRow("Brightness", 21, static_cast<float>(snap.brightnessPct), 5.0f, 100.0f, std::to_string(snap.brightnessPct) + "%");
        drawDropdownRow("Display Scale", 4, "1.0x / 1.25x / 1.5x", {"1.0x (Native)", "1.25x", "1.5x"}, 0);
        drawToggleRow("Variable Refresh (VRR)", 15, cfg.vrrEnabled);

        beginSection("WINDOWS", 4);
        drawSliderRow("Corner Rounding", 22, cfg.winRounding, 0.0f, 28.0f, fmtFloat(cfg.winRounding, 0, " px"));
        drawSliderRow("Window Gaps", 23, cfg.winGaps, 0.0f, 20.0f, fmtFloat(cfg.winGaps, 0, " px"));
        drawToggleRow("Ambient Shadows", 14, cfg.winShadows);
        drawToggleRow("Window Traffic Pill", 20, cfg.winTrafficPill);
    } else if (m_tab == 4) { // Input
        beginSection("KEYBOARD", 2);
        drawButtonRow("Active Layout (" + snap.kbLayout + ")", "Switch", 280);
        drawSliderRow("Key Repeat Rate", 25, static_cast<float>(cfg.kbRepeatRate), 15.0f, 80.0f, std::to_string(cfg.kbRepeatRate) + "/s");

        beginSection("POINTER", 3);
        drawSliderRow("Mouse Sensitivity", 24, cfg.mouseSens, -1.0f, 1.0f, fmtFloat(cfg.mouseSens, 2));
        drawToggleRow("Flat Acceleration", 16, cfg.mouseFlatAccel);
        drawToggleRow("Natural Scrolling", 17, cfg.naturalScroll);
    } else if (m_tab == 5) { // Liquid Glass
        beginSection("OPTICS & REFRACTION", 5);
        drawSliderRow("Blur / Frost", 0, cfg.glassFrost, 0.0f, 30.0f, fmtFloat(cfg.glassFrost, 1));
        drawSliderRow("Refraction (IOR)", 1, cfg.glassIor, 1.0f, 2.2f, fmtFloat(cfg.glassIor, 2));
        drawSliderRow("Bezel Width", 2, cfg.glassBezel, 1.0f, 24.0f, fmtFloat(cfg.glassBezel, 1, " px"));
        drawSliderRow("Glass Thickness", 3, cfg.glassThickness, 0.0f, 24.0f, fmtFloat(cfg.glassThickness, 1));
        drawSliderRow("Dispersion", 4, cfg.glassDispersion, 0.0f, 0.25f, fmtFloat(cfg.glassDispersion, 3));

        beginSection("MATERIAL & TINT", 6);
        static const std::vector<std::string> tintOpts = {"Neutral", "Cool Ice", "Midnight Blue", "Warm Amber", "Rose Quartz", "Emerald"};
        drawDropdownRow("Tint Color", 5, tintOpts[std::clamp(cfg.glassTintPreset, 0, 5)], tintOpts, cfg.glassTintPreset);
        drawSliderRow("Specular Rim", 5, cfg.glassRim, 0.0f, 1.2f, fmtFloat(cfg.glassRim, 2));
        drawSliderRow("Saturation", 6, cfg.glassSaturation, 0.5f, 2.0f, fmtFloat(cfg.glassSaturation, 2));
        drawSliderRow("Tint Strength", 7, cfg.glassTint, 0.0f, 0.85f, fmtFloat(cfg.glassTint, 2));
        drawSliderRow("Drop Shadow", 8, cfg.glassShadow, 0.0f, 0.80f, fmtFloat(cfg.glassShadow, 2));
        drawToggleRow("Dark Glass Appearance", 0, cfg.darkMode);

        beginSection("PRESETS", 2);
        drawDropdownRow("Apply Preset", 6, "Select Preset...", {"Golden Gate 27", "Crystal Clear", "Heavy Frost"}, 0);
        drawButtonRow("Restore All Defaults", "Reset", 3);
    } else if (m_tab == 6) { // Dock
        beginSection("APPEARANCE", 4);
        static const std::vector<std::string> dBgOpts = {"Liquid Glass", "Frosted Solid", "Transparent"};
        drawDropdownRow("Background Mode", 7, dBgOpts[std::clamp(cfg.dockBgMode, 0, 2)], dBgOpts, cfg.dockBgMode);
        drawSliderRow("Dock Opacity", 16, cfg.dockOpacity, 0.25f, 1.0f, fmtFloat(cfg.dockOpacity * 100.f, 0, "%"));
        drawSliderRow("Dock Tint", 17, cfg.dockTint, 0.0f, 0.85f, fmtFloat(cfg.dockTint, 2));
        drawSliderRow("Corner Radius", 15, cfg.dockRadius, 8.0f, 32.0f, fmtFloat(cfg.dockRadius, 0, " px"));

        beginSection("SIZE & MAGNIFICATION", 4);
        drawSliderRow("Icon Size", 11, cfg.dockIconSize, 36.0f, 72.0f, fmtFloat(cfg.dockIconSize, 0, " px"));
        drawSliderRow("Hover Magnification", 12, cfg.dockHoverScale, 1.0f, 1.65f, fmtFloat(cfg.dockHoverScale * 100.f, 0, "%"));
        drawSliderRow("Magnification Spread", 13, cfg.dockHoverRadius, 60.0f, 200.0f, fmtFloat(cfg.dockHoverRadius, 0, " px"));
        drawSliderRow("Icon Spacing", 14, cfg.dockGap, 2.0f, 16.0f, fmtFloat(cfg.dockGap, 0, " px"));

        beginSection("BEHAVIOR", 3);
        drawToggleRow("Dock Auto-Hide", 1, cfg.dockAutohide);
        drawSliderRow("Auto-Hide Delay", 10, static_cast<float>(cfg.autohideDelayMs), 50.0f, 1500.0f, std::to_string(cfg.autohideDelayMs) + " ms");
        drawToggleRow("Running Indicator Dots", 2, cfg.dockShowDots);
    } else if (m_tab == 7) { // Top Bar
        beginSection("APPEARANCE", 4);
        static const std::vector<std::string> bBgOpts = {"None", "Liquid Glass", "Frosted Tint", "Floating Pills"};
        drawDropdownRow("Background Mode", 8, bBgOpts[std::clamp(cfg.barBgMode, 0, 3)], bBgOpts, cfg.barBgMode);
        drawSliderRow("Bar Opacity", 18, cfg.barOpacity, 0.25f, 1.0f, fmtFloat(cfg.barOpacity * 100.f, 0, "%"));
        drawSliderRow("Bar Tint", 19, cfg.barTint, 0.0f, 0.85f, fmtFloat(cfg.barTint, 2));
        drawSliderRow("Bar Height", 26, cfg.barHeight, 26.0f, 38.0f, fmtFloat(cfg.barHeight, 0, " px"));

        beginSection("MODULES & BEHAVIOR", 3);
        drawToggleRow("Top Bar Auto-Hide", 3, cfg.barAutohide);
        drawToggleRow("Workspace Pills", 4, cfg.showWorkspaces);
        drawToggleRow("Weather in Top Bar", 19, cfg.barShowWeather);

        beginSection("DESKTOP & NOTIFICATIONS", 3);
        drawToggleRow("Desktop Widgets", 5, cfg.showWidgets);
        drawToggleRow("Do Not Disturb", 6, cfg.notifDnd);
        drawToggleRow("Notification Sound", 7, cfg.notifSound);
    } else if (m_tab == 8) { // Background
        const float gap = 12.f * scale, tileW = (cw - gap * 2.f) / 3.0f, imgH = 104.f * scale, cellH = imgH + 26.f * scale;
        const std::string thumbDir = CSystemState::homeDir() + "/.cache/goldengate/thumbs/";
        const auto& wps = getWallpapers();
        int baseIdx = m_bgPage * 9;
        for (int i = 0; i < 9; ++i) {
            int idx = baseIdx + i;
            if (static_cast<size_t>(idx) >= wps.size()) break;
            int col = i % 3, row = i / 3;
            float tx = cx + col * (tileW + gap), ty = ry + row * (cellH + 10.f * scale);
            const auto& wp = wps[idx];
            bool active = (cfg.wallpaperPath == wp.path);
            if (active) {
                SGLTex sel = g_texCache.getSolidPill(static_cast<int>(tileW + 6.f * scale), static_cast<int>(imgH + 6.f * scale), 12.f * scale, 0.04f, 0.52f, 1.0f, 0.95f);
                if (sel.id) g_glassEngine.drawTextureQuad(sel.id, tx - 3.f * scale, ty - 3.f * scale, tileW + 6.f * scale, imgH + 6.f * scale, fbW, fbH, ease);
            }
            std::string thumb = thumbDir + wp.id + ".jpg";
            std::error_code ec;
            std::string loadPath = std::filesystem::exists(thumb, ec) ? thumb : wp.path;
            SGLTex img = g_texCache.getImageBox(loadPath, static_cast<int>(tileW), static_cast<int>(imgH), 10.f * scale);
            if (img.id) g_glassEngine.drawTextureQuad(img.id, tx, ty, tileW, imgH, fbW, fbH, ease);
            SGLTex lbl = g_texCache.getText(wp.name, active ? "SF Pro Text Bold 9" : "SF Pro Text 9", 1, 1, 1, active ? 1.0f : 0.85f, false);
            if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, tx + (tileW - std::min(tileW, (float)lbl.w)) * 0.5f, ty + imgH + 6.f * scale, std::min(tileW, (float)lbl.w), (float)lbl.h, fbW, fbH, ease);
            m_hits.push_back({tx, ty, tileW, cellH, 4, 100 + idx});
        }
        ry += 3 * (cellH + 10.f * scale);
    } else { // Power & About
        std::error_code ec;
        bool autostartOn = std::filesystem::exists(CSystemState::homeDir() + "/.config/goldengate/autostart", ec);
        beginSection("POWER & LOGIN", 2);
        static const std::vector<std::string> pOpts = {"performance", "balanced", "power-saver"};
        int pAct = (snap.powerProfile == "performance") ? 0 : (snap.powerProfile == "power-saver" ? 2 : 1);
        drawDropdownRow("Power Profile", 9, snap.powerProfile, pOpts, pAct);
        drawToggleRow("Start Golden Gate on Login", 18, autostartOn);

        beginSection("THIS COMPUTER", 5);
        drawInfoRow("OS", snap.osName);
        drawInfoRow("Kernel", snap.kernelVer);
        drawInfoRow("CPU", snap.cpuModel);
        drawInfoRow("GPU", snap.gpuModel);
        drawInfoRow("Uptime", snap.uptimeStr);

        beginSection("SESSION", 5);
        drawButtonRow("Lock Screen", "Lock", 291);
        drawButtonRow("Sleep / Suspend", "Suspend", 292);
        drawButtonRow(m_confirmPower == 3 ? "Click again to Log Out" : "Log Out Session", m_confirmPower == 3 ? "Confirm" : "Log Out", 295, m_confirmPower != 3);
        drawButtonRow(m_confirmPower == 1 ? "Click again to Reboot" : "Restart System", m_confirmPower == 1 ? "Confirm" : "Reboot", 293, m_confirmPower != 1);
        drawButtonRow(m_confirmPower == 2 ? "Click again to Shut Down" : "Shut Down System", m_confirmPower == 2 ? "Confirm" : "Power Off", 294, m_confirmPower != 2);
    }

    float totalH = (ry + m_scrollY) - viewTop + 12.f * scale;
    m_maxScroll = std::max(0.0f, totalH - viewH);
    m_scrollY = std::clamp(m_scrollY, 0.0f, m_maxScroll);

    g_glassEngine.popClip();

    // Floating macOS Pop-Up Dropdown Menu (drawn outside scissor clip)
    if (m_openDropId >= 0 && m_activeDrop.id == m_openDropId && !m_activeDrop.items.empty()) {
        const float de = easeOutCubic(m_dropAnimT);
        float mw = m_activeDrop.w;
        float mh = 10.f * scale + m_activeDrop.items.size() * 28.f * scale;
        float mx = m_activeDrop.x;
        float my = std::min(m_activeDrop.y, py + ph - mh - 10.f * scale) - (1.0f - de) * 6.f * scale;
        float da = ease * de;

        SGlassParams dgp;
        dgp.x = mx; dgp.y = my; dgp.w = mw; dgp.h = mh * (0.88f + 0.12f * de);
        dgp.radii = {12.f * scale, 12.f * scale, 12.f * scale, 12.f * scale};
        dgp.tintColor = cfg.tintRgb();
        dgp.tintAmount = std::min(0.85f, cfg.glassTint + 0.14f); dgp.bezel = cfg.glassBezel * scale; dgp.thickness = cfg.glassThickness * scale;
        dgp.ior = cfg.glassIor; dgp.dispersion = cfg.glassDispersion; dgp.frost = cfg.glassFrost * scale; dgp.rim = cfg.glassRim;
        dgp.saturation = cfg.glassSaturation; dgp.glassPad = 8.f * scale; dgp.shadowAmt = cfg.glassShadow; dgp.opacity = da;
        g_glassEngine.drawGlassCard(dgp, fbW, fbH);

        float iy = my + 5.f * scale;
        for (size_t i = 0; i < m_activeDrop.items.size(); ++i) {
            bool sel = (static_cast<int>(i) == m_activeDrop.activeIdx);
            if (sel) {
                SGLTex hi = g_texCache.getSolidPill(static_cast<int>(mw - 10.f * scale), static_cast<int>(26.f * scale), 7.f * scale, 0.04f, 0.52f, 1.0f, 0.86f);
                if (hi.id) g_glassEngine.drawTextureQuad(hi.id, mx + 5.f * scale, iy + 1.f * scale, mw - 10.f * scale, 26.f * scale, fbW, fbH, da);
            }
            SGLTex it = g_texCache.getText((sel ? "✓ " : "   ") + m_activeDrop.items[i], "SF Pro Text Medium 9", 1, 1, 1, 0.96f, false);
            if (it.id) g_glassEngine.drawTextureQuad(it.id, mx + 12.f * scale, iy + (28.f * scale - it.h) * 0.5f, std::min(mw - 24.f * scale, (float)it.w), (float)it.h, fbW, fbH, da);
            m_hits.push_back({mx, iy, mw, 28.f * scale, 6, static_cast<int>(i)});
            iy += 28.f * scale;
        }
    }
}

bool CSettingsPanel::onMouseAxis(float mx, float my, float delta) {
    if (!m_open) return false;
    if (mx < m_panelX || mx > m_panelX + m_panelW || my < m_panelY || my > m_panelY + m_panelH) return false;
    m_openDropId = -1;
    m_scrollTargetY = std::clamp(m_scrollTargetY + delta * 42.0f, 0.0f, m_maxScroll);
    return true;
}

bool CSettingsPanel::onMouseMove(SShellConfig& cfg, float mx, float my) {
    if (!m_open) return false;
    if (m_dragSliderIdx >= 0) {
        for (const auto& h : m_hits) {
            if (h.kind == 2 && h.idx == m_dragSliderIdx) {
                float t = (mx - (h.x + 6.f)) / std::max(1.0f, h.w - 12.f);
                applySliderAt(cfg, h.idx, t);
                return true;
            }
        }
    }
    return (mx >= m_panelX && mx <= m_panelX + m_panelW && my >= m_panelY && my <= m_panelY + m_panelH);
}

bool CSettingsPanel::onMouseButton(SShellConfig& cfg, const SSystemSnapshot& snap, float mx, float my, bool pressed) {
    if (!m_open) return false;
    if (!pressed) {
        if (m_dragSliderIdx >= 0) {
            m_dragSliderIdx = -1;
            cfg.save();
        }
        return true;
    }

    if (mx < m_panelX || mx > m_panelX + m_panelW || my < m_panelY || my > m_panelY + m_panelH) {
        close();
        return true;
    }

    // Check floating dropdown items first
    if (m_openDropId >= 0) {
        for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
            if (it->kind == 6 && mx >= it->x && mx <= it->x + it->w && my >= it->y && my <= it->y + it->h) {
                int opt = it->idx;
                int did = m_openDropId;
                m_openDropId = -1;
                if (did == 1 && static_cast<size_t>(opt) < snap.wifiNets.size()) {
                    std::string ssid = snap.wifiNets[opt].ssid;
                    CSystemState::spawnDetached("nmcli dev wifi connect '" + ssid + "' || { P=$(zenity --password --title='Wi-Fi: " + ssid + "'); [ -n \"$P\" ] && nmcli dev wifi connect '" + ssid + "' password \"$P\"; }");
                    g_sysState.triggerPoll();
                } else if (did == 2 && static_cast<size_t>(opt) < snap.audioSinks.size()) {
                    std::string sname = snap.audioSinks[opt].name;
                    CSystemState::spawnDetached("pactl set-default-sink '" + sname + "'; for id in $(pactl list short sink-inputs | awk '{print $1}'); do pactl move-sink-input \"$id\" '" + sname + "'; done");
                    g_sysState.triggerPoll();
                } else if (did == 3 && static_cast<size_t>(opt) < snap.audioSources.size()) {
                    CSystemState::spawnDetached("pactl set-default-source '" + snap.audioSources[opt].name + "'");
                    g_sysState.triggerPoll();
                } else if (did == 4) {
                    const char* scales[] = {"1.0", "1.25", "1.5"};
                    std::string mname = "eDP-1";
                    if (auto m = Desktop::focusState()->monitor()) mname = m->m_name;
                    CSystemState::spawnDetached("hyprctl keyword monitor \"" + mname + ",preferred,auto," + scales[std::clamp(opt, 0, 2)] + "\"");
                } else if (did == 5) {
                    cfg.glassTintPreset = std::clamp(opt, 0, 5); cfg.save();
                } else if (did == 6) {
                    if (opt == 0) { cfg.glassFrost = 12.f; cfg.glassIor = 1.46f; cfg.glassBezel = 9.f; cfg.glassThickness = 8.f; cfg.glassDispersion = 0.028f; cfg.glassRim = 0.52f; cfg.glassSaturation = 1.28f; cfg.glassTint = 0.20f; cfg.glassShadow = 0.22f; }
                    else if (opt == 1) { cfg.glassFrost = 3.5f; cfg.glassIor = 1.56f; cfg.glassBezel = 12.f; cfg.glassThickness = 12.f; cfg.glassDispersion = 0.045f; cfg.glassRim = 0.68f; cfg.glassSaturation = 1.35f; cfg.glassTint = 0.08f; cfg.glassShadow = 0.16f; }
                    else if (opt == 2) { cfg.glassFrost = 22.f; cfg.glassIor = 1.38f; cfg.glassBezel = 8.f; cfg.glassThickness = 6.f; cfg.glassDispersion = 0.018f; cfg.glassRim = 0.45f; cfg.glassSaturation = 1.22f; cfg.glassTint = 0.30f; cfg.glassShadow = 0.24f; }
                    cfg.save();
                } else if (did == 7) {
                    cfg.dockBgMode = std::clamp(opt, 0, 2); cfg.save();
                } else if (did == 8) {
                    cfg.barBgMode = std::clamp(opt, 0, 3); cfg.save();
                } else if (did == 9) {
                    const char* profs[] = {"performance", "balanced", "power-saver"};
                    CSystemState::spawnDetached(std::string("powerprofilesctl set ") + profs[std::clamp(opt, 0, 2)]);
                    g_sysState.triggerPoll();
                }
                return true;
            }
        }
        m_openDropId = -1;
    }

    for (const auto& h : m_hits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            if (h.kind == 0) {
                m_tab = h.idx; m_scrollY = 0.0f; m_scrollTargetY = 0.0f; m_tabFadeT = 0.0f; m_confirmPower = 0; m_openDropId = -1;
            } else if (h.kind == 1) {
                close();
            } else if (h.kind == 5) {
                m_openDropId = (m_openDropId == h.idx) ? -1 : h.idx;
                m_dropAnimT = 0.0f;
            } else if (h.kind == 2) {
                m_dragSliderIdx = h.idx;
                float t = (mx - (h.x + 6.f)) / std::max(1.0f, h.w - 12.f);
                applySliderAt(cfg, h.idx, t);
            } else if (h.kind == 3) {
                if (h.idx == 0) cfg.darkMode = !cfg.darkMode;
                else if (h.idx == 1) cfg.dockAutohide = !cfg.dockAutohide;
                else if (h.idx == 2) cfg.dockShowDots = !cfg.dockShowDots;
                else if (h.idx == 3) cfg.barAutohide = !cfg.barAutohide;
                else if (h.idx == 4) cfg.showWorkspaces = !cfg.showWorkspaces;
                else if (h.idx == 5) cfg.showWidgets = !cfg.showWidgets;
                else if (h.idx == 6) cfg.notifDnd = !cfg.notifDnd;
                else if (h.idx == 7) cfg.notifSound = !cfg.notifSound;
                else if (h.idx == 19) cfg.barShowWeather = !cfg.barShowWeather;
                else if (h.idx == 10) { CSystemState::spawnDetached(snap.wifiEnabled ? "nmcli radio wifi off" : "nmcli radio wifi on"); g_sysState.triggerPoll(); }
                else if (h.idx == 11) { CSystemState::spawnDetached(snap.btEnabled ? "bluetoothctl power off" : "bluetoothctl power on"); g_sysState.triggerPoll(); }
                else if (h.idx == 12) { CSystemState::spawnDetached("wpctl set-mute @DEFAULT_AUDIO_SINK@ toggle"); g_sysState.triggerPoll(); }
                else if (h.idx == 13) { CSystemState::spawnDetached("wpctl set-mute @DEFAULT_AUDIO_SOURCE@ toggle"); g_sysState.triggerPoll(); }
                else if (h.idx == 14) { cfg.winShadows = !cfg.winShadows; CSystemState::spawnDetached(std::string("hyprctl keyword decoration:shadow:enabled ") + (cfg.winShadows ? "true" : "false")); }
                else if (h.idx == 20) { cfg.winTrafficPill = !cfg.winTrafficPill; }
                else if (h.idx == 15) { cfg.vrrEnabled = !cfg.vrrEnabled; CSystemState::spawnDetached(std::string("hyprctl keyword misc:vrr ") + (cfg.vrrEnabled ? "1" : "0")); }
                else if (h.idx == 16) { cfg.mouseFlatAccel = !cfg.mouseFlatAccel; CSystemState::spawnDetached(std::string("hyprctl keyword input:accel_profile ") + (cfg.mouseFlatAccel ? "flat" : "adaptive")); }
                else if (h.idx == 17) { cfg.naturalScroll = !cfg.naturalScroll; CSystemState::spawnDetached(std::string("hyprctl keyword input:natural_scroll ") + (cfg.naturalScroll ? "true" : "false")); }
                else if (h.idx == 18) {
                    std::string flag = CSystemState::homeDir() + "/.config/goldengate/autostart";
                    std::error_code ec;
                    if (std::filesystem::exists(flag, ec)) std::filesystem::remove(flag, ec);
                    else CSystemState::spawnDetached("mkdir -p ~/.config/goldengate && touch ~/.config/goldengate/autostart");
                }
                cfg.save();
            } else if (h.kind == 4) {
                if (h.idx == 10 && m_bgPage > 0) m_bgPage--;
                else if (h.idx == 11 && m_bgPage < 1) m_bgPage++;
                else if (h.idx == 12) { close(); CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-set-bg --pick"); }
                else if (h.idx >= 100 && h.idx < 118) {
                    const auto& wps = getWallpapers();
                    size_t wi = static_cast<size_t>(h.idx - 100);
                    if (wi < wps.size()) {
                        const std::string& wpPath = wps[wi].path;
                        std::error_code ec;
                        if (std::filesystem::exists(wpPath, ec)) {
                            cfg.wallpaperPath = wpPath; cfg.save();
                            CSystemState::spawnDetached(CSystemState::homeDir() + "/.local/bin/goldengate-set-bg '" + wpPath + "'");
                        }
                    }
                } else if (h.idx == 3) { cfg.resetDefaults(); cfg.save(); }
                else if (h.idx == 200) { CSystemState::spawnDetached("nmcli dev wifi rescan 2>/dev/null"); g_sysState.triggerPoll(); }
                else if (h.idx == 220) { CSystemState::spawnDetached("bluetoothctl --timeout 10 scan on >/dev/null 2>&1"); g_sysState.triggerPoll(); }
                else if (h.idx >= 230 && h.idx < 236) {
                    size_t i = static_cast<size_t>(h.idx - 230);
                    if (i < snap.btDevices.size()) {
                        const auto& d = snap.btDevices[i];
                        CSystemState::spawnDetached(std::string("bluetoothctl ") + (d.connected ? "disconnect " : "connect ") + d.mac);
                        g_sysState.triggerPoll();
                    }
                } else if (h.idx == 280) { CSystemState::spawnDetached("hyprctl switchxkblayout all next"); g_sysState.triggerPoll(); }
                else if (h.idx == 291) { close(); g_shellOverlay.lockScreen(); }
                else if (h.idx == 292) { close(); g_shellOverlay.lockScreen(); CSystemState::spawnDetached("systemctl suspend"); }
                else if (h.idx == 295) { if (m_confirmPower == 3) { close(); CSystemState::hyprDispatch("exit"); } else m_confirmPower = 3; }
                else if (h.idx == 293) { if (m_confirmPower == 1) { close(); CSystemState::spawnDetached("systemctl reboot"); } else m_confirmPower = 1; }
                else if (h.idx == 294) { if (m_confirmPower == 2) { close(); CSystemState::spawnDetached("systemctl poweroff"); } else m_confirmPower = 2; }
            }
            return true;
        }
    }
    return true;
}
