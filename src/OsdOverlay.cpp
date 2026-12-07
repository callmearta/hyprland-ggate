#include "OsdOverlay.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}
} // namespace

void COsdOverlay::trigger(EOsdKind kind) {
    m_kind = kind;
    m_active = true;
    m_shownAt = std::chrono::steady_clock::now();
}

void COsdOverlay::showVolume(int pct, bool muted) {
    m_intVal = std::clamp(pct, 0, 150);
    m_flag = muted;
    m_targetVal = muted ? 0.0f : std::clamp(m_intVal / 100.0f, 0.0f, 1.0f);
    trigger(EOsdKind::Volume);
}

void COsdOverlay::showMic(bool muted) {
    m_flag = muted;
    m_title = muted ? "Mic Muted" : "Mic Active";
    m_sub.clear();
    m_glyphKind = muted ? 48 : 47;
    trigger(EOsdKind::Mic);
}

void COsdOverlay::showBrightness(int pct) {
    m_intVal = std::clamp(pct, 1, 100);
    m_flag = false;
    m_targetVal = m_intVal / 100.0f;
    trigger(EOsdKind::Brightness);
}

void COsdOverlay::showLayout(const std::string& shortCode, const std::string& fullName) {
    m_title = shortCode.empty() ? "US" : shortCode;
    m_sub = fullName;
    m_flag = true;
    trigger(EOsdKind::KbLayout);
}

void COsdOverlay::showLockKey(bool isCaps, bool on) {
    m_flag = on;
    m_title = isCaps ? (on ? "Caps Lock On" : "Caps Lock Off")
                     : (on ? "Num Lock On" : "Num Lock Off");
    m_sub.clear();
    m_glyphKind = 49;
    trigger(isCaps ? EOsdKind::CapsLock : EOsdKind::NumLock);
}

void COsdOverlay::showCustom(int glyphKind, const std::string& label, bool active) {
    m_glyphKind = glyphKind;
    m_title = label;
    m_sub.clear();
    m_flag = active;
    trigger(EOsdKind::Custom);
}

int COsdOverlay::remainingHoldMs() const {
    if (!m_active) return 0;
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - m_shownAt).count();
    return std::max(1, m_holdMs - static_cast<int>(elapsed));
}

void COsdOverlay::tick(float dt) {
    m_animating = false;
    if (m_active) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - m_shownAt).count();
        if (elapsed >= m_holdMs) m_active = false;
    }

    float prev = m_animT;
    if (m_active) m_animT = std::min(1.0f, m_animT + dt / 0.15f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.20f);
    if (std::abs(m_animT - prev) > 0.0005f) m_animating = true;

    if (std::abs(m_displayVal - m_targetVal) > 0.002f) {
        m_displayVal += (m_targetVal - m_displayVal) * (1.0f - std::exp(-24.0f * dt));
        m_animating = true;
    } else {
        m_displayVal = m_targetVal;
    }
}

void COsdOverlay::draw(const SShellConfig& cfg, int fbW, int fbH, float scale, float dockVis) {
    if (m_animT <= 0.005f) return;
    const float e = easeOutCubic(m_animT);
    const bool isSlider = (m_kind == EOsdKind::Volume || m_kind == EOsdKind::Brightness);

    const std::array<float, 4> osdTint = cfg.darkMode
        ? std::array<float, 4>{0.16f, 0.18f, 0.24f, 1.f}
        : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    auto acc = cfg.accentRgb();

    float w = 276.0f * scale;
    float h = isSlider ? 50.0f * scale : 46.0f * scale;

    SGLTex titleTex{};
    SGLTex subTex{};
    if (!isSlider) {
        if (m_kind == EOsdKind::KbLayout) {
            titleTex = g_texCache.getText(m_title, "SF Pro Text Bold 10", 1, 1, 1, 0.98f, false);
            if (!m_sub.empty()) subTex = g_texCache.getText(m_sub, "SF Pro Text Medium 10", 1, 1, 1, 0.88f, false, static_cast<int>(150.f * scale), 1);
            float cw = (titleTex.id ? titleTex.w : 20.f) + 22.f * scale + (subTex.id ? (float)subTex.w + 10.f * scale : 0.f) + 32.f * scale;
            w = std::clamp(cw, 156.f * scale, 280.f * scale);
        } else {
            titleTex = g_texCache.getText(m_title, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
            float cw = 20.f * scale + 10.f * scale + (titleTex.id ? (float)titleTex.w : 80.f) + 34.f * scale;
            w = std::clamp(cw, 156.f * scale, 280.f * scale);
        }
    }

    const float baseBottom = static_cast<float>(fbH) * 0.88f;
    const float dockLift = dockVis * 74.0f * scale;
    const float x = (static_cast<float>(fbW) - w) * 0.5f;
    const float y = std::min(baseBottom - h, static_cast<float>(fbH) - h - 22.f * scale - dockLift) + (1.0f - e) * 14.0f * scale;

    SGlassParams gp;
    gp.x = x; gp.y = y; gp.w = w; gp.h = h;
    gp.radii = {h * 0.5f, h * 0.5f, h * 0.5f, h * 0.5f};
    gp.tintColor = osdTint;
    gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
    gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
    gp.saturation = cfg.glassSaturation; gp.glassPad = 10.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = e;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);

    const float ink = g_glassEngine.adaptiveInk("osd_pill", x, y, w, h, fbW, fbH, osdTint, cfg.glassTint);
    g_glassEngine.setQuadBlur((1.0f - e) * 5.0f * scale);

    if (isSlider) {
        const float icoS = 18.f * scale;
        const float ix = x + 16.f * scale;
        const float iy = y + (h - icoS) * 0.5f;
        int gk = 12;
        if (m_kind == EOsdKind::Volume) {
            gk = m_flag ? 13 : (m_intVal < 40 ? 11 : 12);
        } else {
            gk = (m_intVal < 45) ? 14 : 15;
        }
        SGLTex ico = g_texCache.getCCGlyph(gk, static_cast<int>(icoS),
            (m_kind == EOsdKind::Volume && m_flag) ? 1.0f : 1.0f,
            (m_kind == EOsdKind::Volume && m_flag) ? 0.35f : 1.0f,
            (m_kind == EOsdKind::Volume && m_flag) ? 0.32f : 1.0f, 0.96f);
        if (ico.id) {
            g_glassEngine.drawTextureQuad(ico.id, ix, iy, icoS, icoS, fbW, fbH, e,
                (m_kind == EOsdKind::Volume && m_flag) ? 0.0f : ink);
        }

        std::string pctStr = (m_kind == EOsdKind::Volume && m_flag) ? "Muted" : (std::to_string(m_intVal) + "%");
        SGLTex pctTex = g_texCache.getText(pctStr, "SF Pro Text Bold 9", 1, 1, 1, 0.92f, false);
        const float pctReserve = 42.f * scale;
        if (pctTex.id) {
            g_glassEngine.drawTextureQuad(pctTex.id, x + w - 16.f * scale - pctTex.w,
                                          y + (h - pctTex.h) * 0.5f, (float)pctTex.w, (float)pctTex.h, fbW, fbH, e, ink);
        }

        const float trX = ix + icoS + 12.f * scale;
        const float trW = std::max(40.f, (x + w - 16.f * scale - pctReserve) - trX);
        const float trH = 7.f * scale;
        const float trY = y + (h - trH) * 0.5f;

        SGLTex trBg = g_texCache.getSolidPill(static_cast<int>(trW), static_cast<int>(trH), trH * 0.5f, 0, 0, 0, 0.30f);
        if (trBg.id) g_glassEngine.drawTextureQuad(trBg.id, trX, trY, trW, trH, fbW, fbH, e);

        if (m_displayVal > 0.005f) {
            float fr = acc[0], fg = acc[1], fb = acc[2];
            if (m_kind == EOsdKind::Volume && m_intVal > 100 && !m_flag) {
                fr = 1.0f; fg = 0.62f; fb = 0.04f;
            }
            SGLTex trFg = g_texCache.getSolidPill(64, static_cast<int>(trH), trH * 0.5f, fr, fg, fb, 0.96f);
            if (trFg.id) {
                g_glassEngine.drawTextureQuad(trFg.id, trX, trY, std::max(trH, trW * std::clamp(m_displayVal, 0.0f, 1.0f)), trH, fbW, fbH, e);
            }
        }
    } else if (m_kind == EOsdKind::KbLayout) {
        const float badgeW = (titleTex.id ? titleTex.w : 20.f) + 16.f * scale;
        const float badgeH = 24.f * scale;
        const float totalW = badgeW + (subTex.id ? (float)subTex.w + 10.f * scale : 0.f);
        float cx = x + (w - totalW) * 0.5f;
        SGLTex bBg = g_texCache.getSolidPill(static_cast<int>(badgeW), static_cast<int>(badgeH), 8.f * scale, acc[0], acc[1], acc[2], 0.92f);
        if (bBg.id) g_glassEngine.drawTextureQuad(bBg.id, cx, y + (h - badgeH) * 0.5f, badgeW, badgeH, fbW, fbH, e);
        if (titleTex.id) g_glassEngine.drawTextureQuad(titleTex.id, cx + (badgeW - titleTex.w) * 0.5f, y + (h - titleTex.h) * 0.5f, (float)titleTex.w, (float)titleTex.h, fbW, fbH, e);
        if (subTex.id) {
            float sx = cx + badgeW + 10.f * scale;
            g_glassEngine.drawTextureQuad(subTex.id, sx, y + (h - subTex.h) * 0.5f, (float)subTex.w, (float)subTex.h, fbW, fbH, e, ink);
        }
    } else {
        const float icoS = 18.f * scale;
        const float gap = 10.f * scale;
        const float tw = titleTex.id ? (float)titleTex.w : 0.f;
        float cx = x + (w - (icoS + gap + tw)) * 0.5f;
        bool accentGlyph = (m_kind == EOsdKind::Mic && m_flag) || ((m_kind == EOsdKind::CapsLock || m_kind == EOsdKind::NumLock) && m_flag);
        float gr = (m_kind == EOsdKind::Mic && m_flag) ? 1.0f : (accentGlyph ? acc[0] : 1.0f);
        float gg = (m_kind == EOsdKind::Mic && m_flag) ? 0.35f : (accentGlyph ? acc[1] : 1.0f);
        float gb = (m_kind == EOsdKind::Mic && m_flag) ? 0.32f : (accentGlyph ? acc[2] : 1.0f);
        SGLTex ico = g_texCache.getCCGlyph(m_glyphKind, static_cast<int>(icoS), gr, gg, gb, 0.96f);
        if (ico.id) g_glassEngine.drawTextureQuad(ico.id, cx, y + (h - icoS) * 0.5f, icoS, icoS, fbW, fbH, e, accentGlyph ? 0.0f : ink);
        if (titleTex.id) g_glassEngine.drawTextureQuad(titleTex.id, cx + icoS + gap, y + (h - titleTex.h) * 0.5f, tw, (float)titleTex.h, fbW, fbH, e, ink);
    }
    g_glassEngine.setQuadBlur(0.0f);
}
