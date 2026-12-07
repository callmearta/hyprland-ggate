#include "PowerMenu.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"
#include "ShellOverlay.hpp"
#include "SystemState.hpp"

#include <algorithm>
#include <cmath>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

const char* actionName(EPowerAction a) {
    switch (a) {
        case EPowerAction::Lock: return "Lock Screen";
        case EPowerAction::Sleep: return "Sleep";
        case EPowerAction::Logout: return "Log Out";
        case EPowerAction::Reboot: return "Restart";
        case EPowerAction::Shutdown: return "Shut Down";
        default: return "";
    }
}
} // namespace

void CPowerMenu::open() {
    m_open = true;
    m_confirmAction = EPowerAction::None;
    m_selectedIdx = 0;
    m_hoveredIdx = -1;
}

void CPowerMenu::openConfirm(EPowerAction action) {
    m_open = true;
    m_confirmAction = action;
    m_hoveredIdx = -1;
}

void CPowerMenu::close() {
    m_open = false;
    m_confirmAction = EPowerAction::None;
}

void CPowerMenu::tick(float dt) {
    float prev = m_animT;
    if (m_open) m_animT = std::min(1.0f, m_animT + dt / 0.18f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.13f);
    m_animating = (std::abs(m_animT - prev) > 0.0005f);
}

void CPowerMenu::executeAction(EPowerAction act) {
    close();
    switch (act) {
        case EPowerAction::Lock:
            g_shellOverlay.lockScreen();
            break;
        case EPowerAction::Sleep:
            g_shellOverlay.lockScreen();
            CSystemState::spawnDetached("systemctl suspend");
            break;
        case EPowerAction::Logout:
            CSystemState::hyprDispatch("exit");
            break;
        case EPowerAction::Reboot:
            CSystemState::spawnDetached("systemctl reboot");
            break;
        case EPowerAction::Shutdown:
            CSystemState::spawnDetached("systemctl poweroff");
            break;
        default:
            break;
    }
}

void CPowerMenu::draw(const SShellConfig& cfg, int fbW, int fbH, float scale) {
    m_hits.clear();
    if (m_animT <= 0.005f) return;

    const float ease = easeOutCubic(m_animT);
    g_glassEngine.drawSolidRect(0.f, 0.f, static_cast<float>(fbW), static_cast<float>(fbH), 0.f, 0.f, 0.f, 0.42f * ease, fbW, fbH);

    const float sc = 0.94f + 0.06f * ease;
    if (m_confirmAction != EPowerAction::None) {
        const float pw = 380.f * scale * sc;
        const float ph = 158.f * scale * sc;
        const float px = (fbW - pw) * 0.5f;
        const float py = (fbH - ph) * 0.5f + (1.f - ease) * 10.f * scale;

        SGlassParams gp;
        gp.x = px; gp.y = py; gp.w = pw; gp.h = ph;
        gp.radii = {22.f * scale, 22.f * scale, 22.f * scale, 22.f * scale};
        gp.tintColor = cfg.tintRgb();
        gp.tintAmount = std::min(0.85f, cfg.glassTint + 0.10f);
        gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
        gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale;
        gp.rim = cfg.glassRim; gp.saturation = cfg.glassSaturation; gp.glassPad = 12.f * scale;
        gp.shadowAmt = cfg.glassShadow; gp.opacity = ease;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
        const float ink = g_glassEngine.adaptiveInk("power_confirm", px, py, pw, ph, fbW, fbH, gp.tintColor, gp.tintAmount);

        std::string title = std::string("Are you sure you want to ") + actionName(m_confirmAction) + "?";
        SGLTex tTex = g_texCache.getText(title, "SF Pro Display Bold 13", 1, 1, 1, 0.96f, false, static_cast<int>(pw - 32.f * scale), 2);
        SGLTex sTex = g_texCache.getText("Press Return to confirm or Esc to cancel.", "SF Pro Text 9", 1, 1, 1, 0.68f, false);
        if (tTex.id) g_glassEngine.drawTextureQuad(tTex.id, px + (pw - (float)tTex.w) * 0.5f, py + 28.f * scale, (float)tTex.w, (float)tTex.h, fbW, fbH, ease, ink);
        if (sTex.id) g_glassEngine.drawTextureQuad(sTex.id, px + (pw - sTex.w) * 0.5f, py + 58.f * scale, (float)sTex.w, (float)sTex.h, fbW, fbH, ease, ink);

        const float bw = 132.f * scale, bh = 34.f * scale, by = py + ph - bh - 22.f * scale;
        const float cx1 = px + pw * 0.5f - bw - 8.f * scale;
        const float cx2 = px + pw * 0.5f + 8.f * scale;

        SGLTex cancelBg = g_texCache.getSolidPill(static_cast<int>(bw), static_cast<int>(bh), 10.f * scale, 1, 1, 1, 0.16f);
        SGLTex cancelTxt = g_texCache.getText("Cancel", "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
        if (cancelBg.id) g_glassEngine.drawTextureQuad(cancelBg.id, cx1, by, bw, bh, fbW, fbH, ease, ink);
        if (cancelTxt.id) g_glassEngine.drawTextureQuad(cancelTxt.id, cx1 + (bw - cancelTxt.w) * 0.5f, by + (bh - cancelTxt.h) * 0.5f, (float)cancelTxt.w, (float)cancelTxt.h, fbW, fbH, ease, ink);
        m_hits.push_back({cx1, by, bw, bh, 1, 0});

        SGLTex okBg = g_texCache.getSolidPill(static_cast<int>(bw), static_cast<int>(bh), 10.f * scale, 0.92f, 0.24f, 0.24f, 0.92f);
        SGLTex okTxt = g_texCache.getText(actionName(m_confirmAction), "SF Pro Text Bold 10", 1, 1, 1, 0.98f, false);
        if (okBg.id) g_glassEngine.drawTextureQuad(okBg.id, cx2, by, bw, bh, fbW, fbH, ease);
        if (okTxt.id) g_glassEngine.drawTextureQuad(okTxt.id, cx2 + (bw - okTxt.w) * 0.5f, by + (bh - okTxt.h) * 0.5f, (float)okTxt.w, (float)okTxt.h, fbW, fbH, ease);
        m_hits.push_back({cx2, by, bw, bh, 2, static_cast<int>(m_confirmAction)});
        return;
    }

    const float pw = 560.f * scale * sc;
    const float ph = 164.f * scale * sc;
    const float px = (fbW - pw) * 0.5f;
    const float py = (fbH - ph) * 0.5f + (1.f - ease) * 10.f * scale;

    SGlassParams gp;
    gp.x = px; gp.y = py; gp.w = pw; gp.h = ph;
    gp.radii = {24.f * scale, 24.f * scale, 24.f * scale, 24.f * scale};
    gp.tintColor = cfg.tintRgb();
    gp.tintAmount = std::min(0.85f, cfg.glassTint + 0.08f);
    gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
    gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale;
    gp.rim = cfg.glassRim; gp.saturation = cfg.glassSaturation; gp.glassPad = 12.f * scale;
    gp.shadowAmt = cfg.glassShadow; gp.opacity = ease;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);
    const float ink = g_glassEngine.adaptiveInk("power_menu", px, py, pw, ph, fbW, fbH, gp.tintColor, gp.tintAmount);

    const float padX = 20.f * scale, gap = 10.f * scale;
    const float tileW = (pw - padX * 2.f - gap * 4.f) / 5.f;
    const float tileH = 104.f * scale;
    const float ty = py + (ph - tileH) * 0.5f;

    const char* labels[5] = {"Lock", "Sleep", "Log Out", "Restart", "Shut Down"};
    for (int i = 0; i < 5; ++i) {
        float tx = px + padX + i * (tileW + gap);
        bool active = (m_hoveredIdx == i || m_selectedIdx == i);
        SGLTex card = g_texCache.getSolidPill(static_cast<int>(tileW), static_cast<int>(tileH), 16.f * scale,
            active ? 0.04f : 1.f, active ? 0.52f : 1.f, 1.f, active ? 0.85f : 0.09f, active ? 0.45f : 0.10f);
        const float tileInk = active ? 0.0f : ink;
        if (card.id) g_glassEngine.drawTextureQuad(card.id, tx, ty, tileW, tileH, fbW, fbH, ease, tileInk);

        const int icoS = static_cast<int>(28.f * scale);
        SGLTex ico = g_texCache.getPowerIcon(i, icoS);
        if (ico.id) g_glassEngine.drawTextureQuad(ico.id, tx + (tileW - icoS) * 0.5f, ty + 22.f * scale, (float)icoS, (float)icoS, fbW, fbH, ease, tileInk);

        SGLTex lbl = g_texCache.getText(labels[i], "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, tx + (tileW - lbl.w) * 0.5f, ty + tileH - lbl.h - 16.f * scale, (float)lbl.w, (float)lbl.h, fbW, fbH, ease, tileInk);

        m_hits.push_back({tx, ty, tileW, tileH, 0, i});
    }
}

bool CPowerMenu::onMouseMove(float mx, float my) {
    if (!m_open) return false;
    m_hoveredIdx = -1;
    for (const auto& h : m_hits) {
        if (h.kind == 0 && mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            m_hoveredIdx = h.idx;
            m_selectedIdx = h.idx;
            break;
        }
    }
    return true;
}

bool CPowerMenu::onMouseButton(float mx, float my, bool pressed) {
    if (!m_open) return false;
    if (!pressed) return true;

    for (const auto& h : m_hits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            if (h.kind == 1) {
                close();
            } else if (h.kind == 2) {
                executeAction(static_cast<EPowerAction>(h.idx));
            } else if (h.kind == 0) {
                EPowerAction act = static_cast<EPowerAction>(h.idx);
                if (act == EPowerAction::Lock || act == EPowerAction::Sleep) {
                    executeAction(act);
                } else {
                    m_confirmAction = act;
                }
            }
            return true;
        }
    }
    close();
    return true;
}

bool CPowerMenu::onKey(uint32_t xkbSym) {
    if (!m_open) return false;
    if (xkbSym == XKB_KEY_Escape) {
        if (m_confirmAction != EPowerAction::None) m_confirmAction = EPowerAction::None;
        else close();
        return true;
    }
    if (xkbSym == XKB_KEY_Return || xkbSym == XKB_KEY_KP_Enter) {
        if (m_confirmAction != EPowerAction::None) {
            executeAction(m_confirmAction);
        } else {
            EPowerAction act = static_cast<EPowerAction>(std::clamp(m_selectedIdx, 0, 4));
            if (act == EPowerAction::Lock || act == EPowerAction::Sleep) executeAction(act);
            else m_confirmAction = act;
        }
        return true;
    }
    if (m_confirmAction == EPowerAction::None) {
        if (xkbSym == XKB_KEY_Left) m_selectedIdx = (m_selectedIdx + 4) % 5;
        else if (xkbSym == XKB_KEY_Right || xkbSym == XKB_KEY_Tab) m_selectedIdx = (m_selectedIdx + 1) % 5;
    }
    return true;
}
