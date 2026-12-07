#include "NotifPanel.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

std::string formatAgo(const std::chrono::steady_clock::time_point& createdAt, const std::string& fallback) {
    if (createdAt == std::chrono::steady_clock::time_point{}) return fallback;
    auto sec = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - createdAt).count();
    if (sec < 60) return "now";
    if (sec < 3600) return std::to_string(sec / 60) + "m ago";
    if (sec < 86400) return std::to_string(sec / 3600) + "h ago";
    return fallback;
}

void drawNotifCard(const SNotification& n, float x, float y, float w, float h, float scale,
                   int fbW, int fbH, float alpha, float ink, bool hovered, bool showTime) {
    const float icoS = 44.0f * scale;
    const float ix = x + 14.0f * scale;
    const float iy = y + (h - icoS) * 0.5f;

    SGLTex appIco{};
    if (!n.appIcon.empty()) {
        std::error_code ec;
        if (std::filesystem::exists(n.appIcon, ec)) {
            if (n.appIcon.size() >= 4 && n.appIcon.compare(n.appIcon.size() - 4, 4, ".svg") == 0) {
                appIco = g_texCache.getSvgColor(n.appIcon, static_cast<int>(icoS));
            } else {
                appIco = g_texCache.getImageBox(n.appIcon, static_cast<int>(icoS), static_cast<int>(icoS), 10.0f * scale);
            }
        }
    }
    if (appIco.id) {
        g_glassEngine.drawTextureQuad(appIco.id, ix, iy, icoS, icoS, fbW, fbH, alpha);
    } else {
        SGLTex badge = g_texCache.getSolidPill(static_cast<int>(icoS), static_cast<int>(icoS), 10.0f * scale, 0.04f, 0.52f, 1.0f, 0.92f);
        SGLTex bell = g_texCache.getCCGlyph(28, static_cast<int>(22.f * scale), 1.f, 1.f, 1.f, 0.98f);
        if (badge.id) g_glassEngine.drawTextureQuad(badge.id, ix, iy, icoS, icoS, fbW, fbH, alpha);
        if (bell.id) g_glassEngine.drawTextureQuad(bell.id, ix + (icoS - 22.f * scale) * 0.5f, iy + (icoS - 22.f * scale) * 0.5f, 22.f * scale, 22.f * scale, fbW, fbH, alpha);
    }

    const float tx = ix + icoS + 12.0f * scale;
    const float twMax = std::max(40.0f, w - (tx - x) - 40.0f * scale);

    if (n.urgency == 2) {
        SGLTex urgT = g_texCache.getText("TIME SENSITIVE", "SF Pro Text Bold 8", 1.0f, 0.27f, 0.23f, 0.98f, false, static_cast<int>(twMax), 1);
        if (urgT.id) g_glassEngine.drawTextureQuad(urgT.id, tx, y + 11.f * scale, (float)urgT.w, (float)urgT.h, fbW, fbH, alpha);
    } else {
        SGLTex appT = g_texCache.getText(n.appName, "SF Pro Text Bold 8", 1, 1, 1, 0.68f, false, static_cast<int>(twMax), 1);
        if (appT.id) g_glassEngine.drawTextureQuad(appT.id, tx, y + 11.f * scale, (float)appT.w, (float)appT.h, fbW, fbH, alpha, ink);
    }

    if (hovered) {
        const float cx = x + w - 32.0f * scale;
        const float cy = y + 10.0f * scale;
        SGLTex cBg = g_texCache.getSolidPill(22, 22, 11.f, 1.f, 1.f, 1.f, 0.16f);
        SGLTex cIco = g_texCache.getCCGlyph(25, static_cast<int>(12.f * scale), 1, 1, 1, 0.92f);
        if (cBg.id) g_glassEngine.drawTextureQuad(cBg.id, cx, cy, 22.f * scale, 22.f * scale, fbW, fbH, alpha, ink);
        if (cIco.id) g_glassEngine.drawTextureQuad(cIco.id, cx + 5.f * scale, cy + 5.f * scale, 12.f * scale, 12.f * scale, fbW, fbH, alpha, ink);
    } else if (showTime) {
        SGLTex timeT = g_texCache.getText(formatAgo(n.createdAt, n.timeStr), "SF Pro Text 8", 1, 1, 1, 0.52f, false);
        if (timeT.id) g_glassEngine.drawTextureQuad(timeT.id, x + w - timeT.w - 14.f * scale, y + 11.f * scale, (float)timeT.w, (float)timeT.h, fbW, fbH, alpha, ink);
    }

    SGLTex sumT = g_texCache.getText(n.summary, "SF Pro Text Bold 10", 1, 1, 1, 0.98f, false, static_cast<int>(twMax + 18.f * scale), 1);
    if (sumT.id) g_glassEngine.drawTextureQuad(sumT.id, tx, y + 27.f * scale, (float)sumT.w, (float)sumT.h, fbW, fbH, alpha, ink);

    if (!n.body.empty()) {
        SGLTex bodyT = g_texCache.getText(n.body, "SF Pro Text 9", 1, 1, 1, 0.78f, false, static_cast<int>(twMax + 18.f * scale), 2);
        if (bodyT.id) g_glassEngine.drawTextureQuad(bodyT.id, tx, y + 44.f * scale, (float)bodyT.w, (float)bodyT.h, fbW, fbH, alpha, ink);
    }
}
} // namespace

void CNotifPanel::tick(float dt) {
    m_lastDt = dt;
    float prev = m_animT;
    if (m_open) m_animT = std::min(1.0f, m_animT + dt / 0.22f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.14f);
    m_animating = (std::abs(m_animT - prev) > 0.0005f);

    if (!m_exiting.empty()) {
        for (auto& ex : m_exiting) {
            if (ex.delay > 0.0f) ex.delay = std::max(0.0f, ex.delay - dt);
            else ex.t += dt / 0.24f;
        }
        m_exiting.erase(std::remove_if(m_exiting.begin(), m_exiting.end(),
            [](const SExitingNotif& e) { return e.t >= 1.0f; }), m_exiting.end());
        m_animating = true;
    }

    if (std::abs(m_scrollY - m_scrollTargetY) > 0.3f) {
        m_scrollY += (m_scrollTargetY - m_scrollY) * (1.0f - std::exp(-18.0f * dt));
        m_animating = true;
    } else {
        m_scrollY = m_scrollTargetY;
    }

    float prevEmpty = m_emptyAnimT;
    if (!m_hadNotifs && m_exiting.empty()) {
        m_emptyAnimT = std::min(1.0f, m_emptyAnimT + dt / 0.28f);
    } else {
        m_emptyAnimT = 0.0f;
    }
    if (std::abs(m_emptyAnimT - prevEmpty) > 0.0005f) m_animating = true;

    if (m_calSlideT < 1.0f) {
        m_calSlideT = std::min(1.0f, m_calSlideT + dt / 0.18f);
        m_animating = true;
    }
}

void CNotifPanel::drawToasts(const SShellConfig& cfg, CNotifDaemon& daemon, int fbW, int fbH, float scale) {
    m_toastHits.clear();
    if (!cfg.notifBanners) return;
    auto items = daemon.snapshot();
    const float tw = 364.0f * scale;
    const float th = 82.0f * scale;
    const float txBase = fbW - tw - 14.0f * scale;
    float ty = 42.0f * scale;
    int shown = 0;

    for (const auto& n : items) {
        if (n.toastAnimT <= 0.005f) continue;
        if (shown >= 3) break;
        float e = easeOutCubic(n.toastAnimT);
        float tx = txBase + (1.0f - e) * 46.0f * scale;

        SGlassParams gp;
        gp.x = tx; gp.y = ty; gp.w = tw; gp.h = th;
        gp.radii = {24.f * scale, 24.f * scale, 24.f * scale, 24.f * scale};
        gp.tintColor = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
        gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
        gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
        gp.saturation = cfg.glassSaturation; gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = e;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
        float ink = g_glassEngine.adaptiveInk("toast_" + std::to_string(n.id), tx, ty, tw, th, fbW, fbH, gp.tintColor, cfg.glassTint);

        bool hov = (m_mouseX >= tx && m_mouseX <= tx + tw && m_mouseY >= ty && m_mouseY <= ty + th);
        g_glassEngine.setQuadBlur((1.0f - e) * 5.5f * scale);
        drawNotifCard(n, tx, ty, tw, th, scale, fbW, fbH, e, ink, hov, false);
        g_glassEngine.setQuadBlur(0.0f);

        m_toastHits.push_back({tx, ty, tw, th, 0, n.id});
        ty += th + 8.0f * scale;
        shown++;
    }
}

void CNotifPanel::drawPanel(const SShellConfig& cfg, const SSystemSnapshot&, CNotifDaemon& daemon, int fbW, int fbH, float scale) {
    m_panelHits.clear();
    m_lastScale = scale;
    if (m_animT <= 0.005f) {
        m_listHInit = false;
        m_scrollY = 0.0f;
        m_scrollTargetY = 0.0f;
        return;
    }

    const float e = easeOutCubic(m_animT);
    const float pw = 364.0f * scale;
    const float px = fbW - pw - 14.0f * scale;
    const float calY = 38.0f * scale - (1.0f - e) * 14.0f * scale;
    const float calH = 236.0f * scale;
    const float calGap = 10.0f * scale;
    const float py = calY + calH + calGap;

    const std::array<float, 4> npTint = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    auto acc = cfg.accentRgb();
    auto isHov = [&](float x, float y, float w, float h) {
        return m_mouseX >= x && m_mouseX <= x + w && m_mouseY >= y && m_mouseY <= y + h;
    };

    // Interactive Calendar Liquid Glass Card
    {
        SGlassParams cgp;
        cgp.x = px; cgp.y = calY; cgp.w = pw; cgp.h = calH;
        cgp.radii = {26.f * scale, 26.f * scale, 26.f * scale, 26.f * scale};
        cgp.tintColor = npTint;
        cgp.tintAmount = cfg.glassTint; cgp.bezel = cfg.glassBezel * scale; cgp.thickness = cfg.glassThickness * scale;
        cgp.ior = cfg.glassIor; cgp.dispersion = cfg.glassDispersion; cgp.frost = cfg.glassFrost * scale; cgp.rim = cfg.glassRim;
        cgp.saturation = cfg.glassSaturation; cgp.glassPad = 10.f * scale; cgp.shadowAmt = cfg.glassShadow; cgp.opacity = e;
        g_glassEngine.drawGlassCard(cgp, fbW, fbH);

        float calInk = g_glassEngine.adaptiveInk("cal_panel", px, calY, pw, calH, fbW, fbH, npTint, cfg.glassTint);
        g_glassEngine.setQuadBlur((1.0f - e) * 5.5f * scale);

        std::time_t nowT = std::time(nullptr);
        std::tm todayTm{};
        localtime_r(&nowT, &todayTm);

        std::tm targetTm = todayTm;
        targetTm.tm_mday = 1;
        targetTm.tm_hour = 12;
        targetTm.tm_isdst = -1;
        targetTm.tm_mon += m_calMonthOffset;
        std::mktime(&targetTm);

        char monthBuf[48];
        std::strftime(monthBuf, sizeof(monthBuf), "%B %Y", &targetTm);
        SGLTex mHdr = g_texCache.getText(monthBuf, "SF Pro Text Bold 12", 1, 1, 1, 0.96f, false);
        float mHdrX = px + 18.f * scale;
        float mHdrY = calY + 14.f * scale;
        if (mHdr.id) {
            if (isHov(mHdrX - 6.f * scale, mHdrY - 4.f * scale, mHdr.w + 12.f * scale, mHdr.h + 8.f * scale)) {
                SGLTex mh = g_texCache.getSolidPill(static_cast<int>(mHdr.w + 12.f * scale), static_cast<int>(mHdr.h + 8.f * scale), 8.f * scale, 1, 1, 1, 0.14f);
                if (mh.id) g_glassEngine.drawTextureQuad(mh.id, mHdrX - 6.f * scale, mHdrY - 4.f * scale, mHdr.w + 12.f * scale, mHdr.h + 8.f * scale, fbW, fbH, e, calInk);
            }
            g_glassEngine.drawTextureQuad(mHdr.id, mHdrX, mHdrY, (float)mHdr.w, (float)mHdr.h, fbW, fbH, e, calInk);
            m_panelHits.push_back({mHdrX - 6.f * scale, mHdrY - 4.f * scale, mHdr.w + 12.f * scale, mHdr.h + 8.f * scale, 3, 0});
        }

        const float navS = 24.f * scale;
        const float nextX = px + pw - 16.f * scale - navS;
        const float prevX = nextX - navS - 6.f * scale;
        const float navY = calY + 13.f * scale;

        if (m_calMonthOffset != 0) {
            SGLTex tdTxt = g_texCache.getText("Today", "SF Pro Text Medium 8", 1, 1, 1, 0.94f, false);
            float tw = (tdTxt.id ? tdTxt.w : 34.f) + 16.f * scale;
            float tx = prevX - tw - 8.f * scale;
            bool hovTd = isHov(tx, navY, tw, navS);
            SGLTex tdBg = g_texCache.getSolidPill(static_cast<int>(tw), static_cast<int>(navS), navS * 0.5f, 1, 1, 1, hovTd ? 0.22f : 0.12f, 0.14f);
            if (tdBg.id) g_glassEngine.drawTextureQuad(tdBg.id, tx, navY, tw, navS, fbW, fbH, e, calInk);
            if (tdTxt.id) g_glassEngine.drawTextureQuad(tdTxt.id, tx + (tw - tdTxt.w) * 0.5f, navY + (navS - tdTxt.h) * 0.5f, (float)tdTxt.w, (float)tdTxt.h, fbW, fbH, e, calInk);
            m_panelHits.push_back({tx, navY, tw, navS, 3, 0});
        }

        for (int b = 0; b < 2; ++b) {
            float bxBtn = (b == 0) ? prevX : nextX;
            bool hovB = isHov(bxBtn, navY, navS, navS);
            SGLTex bBg = g_texCache.getSolidPill(static_cast<int>(navS), static_cast<int>(navS), navS * 0.5f, 1, 1, 1, hovB ? 0.22f : 0.11f, 0.12f);
            SGLTex bIco = g_texCache.getCCGlyph(b == 0 ? 16 : 46, static_cast<int>(12.f * scale), 1, 1, 1, 0.94f);
            if (bBg.id) g_glassEngine.drawTextureQuad(bBg.id, bxBtn, navY, navS, navS, fbW, fbH, e, calInk);
            if (bIco.id) g_glassEngine.drawTextureQuad(bIco.id, bxBtn + (navS - 12.f * scale) * 0.5f, navY + (navS - 12.f * scale) * 0.5f, 12.f * scale, 12.f * scale, fbW, fbH, e, calInk);
            m_panelHits.push_back({bxBtn, navY, navS, navS, b == 0 ? 1 : 2, 0});
        }

        const float gx0 = px + 16.f * scale;
        const float gridW = pw - 32.f * scale;
        const float cellW = gridW / 7.0f;
        const float hdrY = calY + 46.f * scale;
        const char* wdaysSun[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
        const char* wdaysMon[] = {"Mo", "Tu", "We", "Th", "Fr", "Sa", "Su"};
        const char** wdays = cfg.weekStartsMonday ? wdaysMon : wdaysSun;
        for (int c = 0; c < 7; ++c) {
            SGLTex wt = g_texCache.getText(wdays[c], "SF Pro Text Bold 8", 1, 1, 1, 0.52f, false);
            if (wt.id) g_glassEngine.drawTextureQuad(wt.id, gx0 + c * cellW + (cellW - wt.w) * 0.5f, hdrY, (float)wt.w, (float)wt.h, fbW, fbH, e, calInk);
        }

        static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
        auto daysInMonth = [&](int y, int m) {
            return mdays[m] + ((m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) ? 1 : 0);
        };
        int curY = targetTm.tm_year + 1900, curM = targetTm.tm_mon;
        int curDays = daysInMonth(curY, curM);
        int prevM = (curM == 0) ? 11 : (curM - 1);
        int prevY = (curM == 0) ? (curY - 1) : curY;
        int prevDays = daysInMonth(prevY, prevM);
        int startWday = cfg.weekStartsMonday ? ((targetTm.tm_wday + 6) % 7) : targetTm.tm_wday;

        float slideOff = (1.0f - easeOutCubic(m_calSlideT)) * m_calSlideDir * 24.0f * scale;
        const float gridTop = hdrY + 20.f * scale;
        const float rowH = 26.f * scale;
        const float pillS = 24.f * scale;

        g_glassEngine.pushClip(static_cast<int>(px + 8.f * scale), static_cast<int>(gridTop - 2.f * scale),
                               static_cast<int>(pw - 16.f * scale), static_cast<int>(6 * rowH + 4.f * scale));
        g_glassEngine.setQuadBlur(std::max((1.0f - e) * 5.5f, (1.0f - easeOutCubic(m_calSlideT)) * 3.0f) * scale);
        for (int slot = 0; slot < 42; ++slot) {
            int row = slot / 7, col = slot % 7;
            float cx = gx0 + col * cellW + slideOff;
            float cy = gridTop + row * rowH;
            int dayNum = 0;
            bool inMonth = false;
            if (slot < startWday) {
                dayNum = prevDays - startWday + 1 + slot;
            } else if (slot - startWday < curDays) {
                dayNum = slot - startWday + 1;
                inMonth = true;
            } else {
                dayNum = slot - startWday - curDays + 1;
            }

            bool isToday = inMonth && (curY == todayTm.tm_year + 1900) && (curM == todayTm.tm_mon) && (dayNum == todayTm.tm_mday);
            if (isToday) {
                SGLTex tCirc = g_texCache.getSolidPill(static_cast<int>(pillS), static_cast<int>(pillS), pillS * 0.5f, acc[0], acc[1], acc[2], 0.96f);
                if (tCirc.id) g_glassEngine.drawTextureQuad(tCirc.id, cx + (cellW - pillS) * 0.5f, cy + (rowH - pillS) * 0.5f, pillS, pillS, fbW, fbH, e);
            } else if (inMonth && isHov(cx, cy, cellW, rowH)) {
                SGLTex hCirc = g_texCache.getSolidPill(static_cast<int>(pillS), static_cast<int>(pillS), pillS * 0.5f, 1, 1, 1, 0.14f);
                if (hCirc.id) g_glassEngine.drawTextureQuad(hCirc.id, cx + (cellW - pillS) * 0.5f, cy + (rowH - pillS) * 0.5f, pillS, pillS, fbW, fbH, e, calInk);
            }
            SGLTex dtTex = g_texCache.getText(std::to_string(dayNum), isToday ? "SF Pro Text Bold 9" : "SF Pro Text 9",
                                             1, 1, 1, isToday ? 1.0f : (inMonth ? 0.94f : 0.28f), false);
            if (dtTex.id) {
                g_glassEngine.drawTextureQuad(dtTex.id, cx + (cellW - dtTex.w) * 0.5f, cy + (rowH - dtTex.h) * 0.5f,
                                              (float)dtTex.w, (float)dtTex.h, fbW, fbH, e, isToday ? 0.0f : calInk);
            }
        }
        g_glassEngine.popClip();
        g_glassEngine.setQuadBlur((1.0f - e) * 5.5f * scale);
    }

    auto items = daemon.snapshot();
    const int count = static_cast<int>(items.size());
    m_hadNotifs = (count > 0);

    const float cardH = 82.0f * scale;
    const float cardGap = 8.0f * scale;
    const float headerH = 92.0f * scale;
    const float listContentH = count > 0 ? (count * cardH + (count - 1) * cardGap) : 0.0f;
    const float maxListViewH = std::clamp(static_cast<float>(fbH) - (py + headerH + 100.0f * scale), 120.0f * scale, 360.0f * scale);
    const float listViewH = (count == 0 && m_exiting.empty()) ? 70.0f * scale : std::min(maxListViewH, std::max(70.0f * scale, listContentH));
    m_maxScroll = std::max(0.0f, listContentH - maxListViewH);
    m_scrollTargetY = std::clamp(m_scrollTargetY, 0.0f, m_maxScroll);
    m_scrollY = std::clamp(m_scrollY, 0.0f, m_maxScroll);

    const float targetH = headerH + listViewH + 14.0f * scale;
    if (!m_listHInit) {
        m_listHCur = targetH;
        m_listHInit = true;
    } else {
        m_listHCur += (targetH - m_listHCur) * (1.0f - std::exp(-16.0f * m_lastDt));
        if (std::abs(m_listHCur - targetH) > 0.5f) m_animating = true;
        else m_listHCur = targetH;
    }

    m_panelX = px; m_panelY = calY; m_panelW = pw; m_panelH = (py + m_listHCur) - calY;

    // Unified Notifications Liquid Glass card
    SGlassParams gp;
    gp.x = px; gp.y = py; gp.w = pw; gp.h = m_listHCur;
    gp.radii = {26.f * scale, 26.f * scale, 26.f * scale, 26.f * scale};
    gp.tintColor = npTint;
    gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
    gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
    gp.saturation = cfg.glassSaturation; gp.glassPad = 10.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = e;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);

    float ink = g_glassEngine.adaptiveInk("notif_panel", px, py, pw, m_listHCur, fbW, fbH, npTint, cfg.glassTint);

    // Header: "Notifications" + "Clear All" pill
    SGLTex nHdr = g_texCache.getText("Notifications", "SF Pro Text Bold 12", 1, 1, 1, 0.96f, false);
    if (nHdr.id) g_glassEngine.drawTextureQuad(nHdr.id, px + 18.f * scale, py + 15.f * scale, (float)nHdr.w, (float)nHdr.h, fbW, fbH, e, ink);

    if (count > 0) {
        SGLTex clrTxt = g_texCache.getText("Clear All", "SF Pro Text Medium 8", 1, 1, 1, 0.92f, false);
        float cw = (clrTxt.id ? clrTxt.w : 44.f) + 20.f * scale;
        float ch = 24.f * scale;
        float cx = px + pw - cw - 16.f * scale;
        float cy = py + 14.f * scale;
        bool hovClr = isHov(cx, cy, cw, ch);
        SGLTex clrPill = g_texCache.getSolidPill(static_cast<int>(cw), static_cast<int>(ch), 12.f * scale, 1, 1, 1, hovClr ? 0.24f : 0.14f, 0.14f);
        if (clrPill.id) g_glassEngine.drawTextureQuad(clrPill.id, cx, cy, cw, ch, fbW, fbH, e, ink);
        if (clrTxt.id) g_glassEngine.drawTextureQuad(clrTxt.id, cx + (cw - clrTxt.w) * 0.5f, cy + (ch - clrTxt.h) * 0.5f, (float)clrTxt.w, (float)clrTxt.h, fbW, fbH, e, ink);
        m_panelHits.push_back({cx, cy, cw, ch, 5, 0});
    }

    // Do Not Disturb row
    const float dndX = px + 12.f * scale;
    const float dndY = py + 46.f * scale;
    const float dndW = pw - 24.f * scale;
    const float dndH = 36.f * scale;
    bool hovDnd = isHov(dndX, dndY, dndW, dndH);
    SGLTex dndRowBg = g_texCache.getSolidPill(static_cast<int>(dndW), static_cast<int>(dndH), 12.f * scale, 1, 1, 1, hovDnd ? 0.15f : 0.08f, 0.10f);
    if (dndRowBg.id) g_glassEngine.drawTextureQuad(dndRowBg.id, dndX, dndY, dndW, dndH, fbW, fbH, e, ink);
    SGLTex moonIco = g_texCache.getCCGlyph(3, static_cast<int>(15.f * scale), 1, 1, 1, 0.92f);
    if (moonIco.id) g_glassEngine.drawTextureQuad(moonIco.id, dndX + 12.f * scale, dndY + (dndH - 15.f * scale) * 0.5f, 15.f * scale, 15.f * scale, fbW, fbH, e, ink);
    SGLTex dndLbl = g_texCache.getText("Do Not Disturb", "SF Pro Text Medium 10", 1, 1, 1, 0.94f, false);
    if (dndLbl.id) g_glassEngine.drawTextureQuad(dndLbl.id, dndX + 34.f * scale, dndY + (dndH - dndLbl.h) * 0.5f, (float)dndLbl.w, (float)dndLbl.h, fbW, fbH, e, ink);

    const float targetKnob = cfg.notifDnd ? 1.0f : 0.0f;
    m_dndKnobT += (targetKnob - m_dndKnobT) * (1.0f - std::exp(-20.0f * m_lastDt));
    if (std::abs(m_dndKnobT - targetKnob) > 0.003f) m_animating = true;
    else m_dndKnobT = targetKnob;

    const float swW = 36.f * scale, swH = 20.f * scale;
    const float swX = dndX + dndW - swW - 10.f * scale;
    const float swY = dndY + (dndH - swH) * 0.5f;
    SGLTex swBg = g_texCache.getSolidPill(static_cast<int>(swW), static_cast<int>(swH), swH * 0.5f,
        cfg.notifDnd ? acc[0] : 0.4f, cfg.notifDnd ? acc[1] : 0.4f, cfg.notifDnd ? acc[2] : 0.44f, cfg.notifDnd ? 0.92f : 0.45f);
    SGLTex swKnob = g_texCache.getSolidPill(static_cast<int>(swH - 4.f * scale), static_cast<int>(swH - 4.f * scale), (swH - 4.f * scale) * 0.5f, 1, 1, 1, 0.98f);
    if (swBg.id) g_glassEngine.drawTextureQuad(swBg.id, swX, swY, swW, swH, fbW, fbH, e);
    if (swKnob.id) {
        float kx = swX + 2.f * scale + m_dndKnobT * (swW - swH);
        g_glassEngine.drawTextureQuad(swKnob.id, kx, swY + 2.f * scale, swH - 4.f * scale, swH - 4.f * scale, fbW, fbH, e);
    }
    m_panelHits.push_back({dndX, dndY, dndW, dndH, 4, 0});

    // Notification Cards List
    const float listTop = py + headerH;
    const float cardW = pw - 24.f * scale;
    SGLTex cardBg = g_texCache.getSolidPill(static_cast<int>(cardW), static_cast<int>(cardH), 18.f * scale, 1, 1, 1, 0.08f, 0.10f);

    for (auto it = m_cardY.begin(); it != m_cardY.end();) {
        bool found = false;
        for (const auto& item : items) if (item.id == it->first) { found = true; break; }
        it = found ? std::next(it) : m_cardY.erase(it);
    }

    g_glassEngine.pushClip(static_cast<int>(px), static_cast<int>(listTop), static_cast<int>(pw), static_cast<int>(std::max(1.0f, m_listHCur - headerH - 8.f * scale)));
    for (int i = 0; i < count; ++i) {
        const auto& n = items[i];
        float targetY = i * (cardH + cardGap);
        auto itY = m_cardY.find(n.id);
        float relY = (itY == m_cardY.end()) ? targetY : itY->second;
        relY += (targetY - relY) * (1.0f - std::exp(-18.0f * m_lastDt));
        if (std::abs(targetY - relY) > 0.5f) m_animating = true;
        else relY = targetY;
        m_cardY[n.id] = relY;

        float ny = listTop + relY - m_scrollY;
        if (ny + cardH < listTop - 10.f || ny > py + m_listHCur) continue;
        if (cardBg.id) g_glassEngine.drawTextureQuad(cardBg.id, px + 12.f * scale, ny, cardW, cardH, fbW, fbH, e, ink);
        bool hov = (m_mouseX >= px + 12.f * scale && m_mouseX <= px + 12.f * scale + cardW && m_mouseY >= ny && m_mouseY <= ny + cardH);
        drawNotifCard(n, px + 12.f * scale, ny, cardW, cardH, scale, fbW, fbH, e, ink, hov, true);
        m_panelHits.push_back({px + 12.f * scale + cardW - 36.f * scale, ny + 6.f * scale, 30.f * scale, 30.f * scale, 6, n.id});
    }

    for (const auto& ex : m_exiting) {
        float u = std::clamp(ex.t, 0.0f, 1.0f);
        float slide = u * u * (3.0f - 2.0f * u);
        float alpha = e * (1.0f - easeOutCubic(u));
        if (alpha <= 0.005f) continue;
        float dx = -slide * (pw * 0.45f);
        float ny = listTop + ex.y - m_scrollY;
        if (cardBg.id) g_glassEngine.drawTextureQuad(cardBg.id, px + 12.f * scale + dx, ny, cardW, cardH, fbW, fbH, alpha, ink);
        drawNotifCard(ex.notif, px + 12.f * scale + dx, ny, cardW, cardH, scale, fbW, fbH, alpha, ink, false, true);
    }
    g_glassEngine.popClip();

    if (count == 0 && m_exiting.empty()) {
        float ee = easeOutCubic(m_emptyAnimT);
        float ey = listTop + 24.f * scale + (1.0f - ee) * 12.f * scale;
        SGLTex emptyT = g_texCache.getText("No Notifications", "SF Pro Text 10", 1, 1, 1, 0.50f, false);
        if (emptyT.id) g_glassEngine.drawTextureQuad(emptyT.id, px + (pw - emptyT.w) * 0.5f, ey, (float)emptyT.w, (float)emptyT.h, fbW, fbH, e * ee, ink);
    }
    g_glassEngine.setQuadBlur(0.0f);
}

bool CNotifPanel::onMouseMove(float mx, float my) {
    m_mouseX = mx;
    m_mouseY = my;
    return m_open && mx >= m_panelX && mx <= m_panelX + m_panelW && my >= m_panelY && my <= m_panelY + m_panelH;
}

bool CNotifPanel::onMouseAxis(float mx, float my, float delta) {
    if (!m_open) return false;
    if (mx < m_panelX || mx > m_panelX + m_panelW || my < m_panelY || my > m_panelY + m_panelH) return false;
    m_scrollTargetY = std::clamp(m_scrollTargetY + delta * 28.0f * m_lastScale, 0.0f, m_maxScroll);
    return true;
}

bool CNotifPanel::onMouseButton(SShellConfig& cfg, CNotifDaemon& daemon, float mx, float my, bool pressed) {
    if (!pressed) return m_open;

    for (const auto& h : m_toastHits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            daemon.dismissToast(h.id);
            return true;
        }
    }

    if (!m_open) return false;

    if (mx < m_panelX || mx > m_panelX + m_panelW || my < m_panelY || my > m_panelY + m_panelH) {
        close();
        return true;
    }

    for (const auto& h : m_panelHits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            if (h.kind == 1) {
                --m_calMonthOffset;
                m_calSlideDir = -1;
                m_calSlideT = 0.0f;
            } else if (h.kind == 2) {
                ++m_calMonthOffset;
                m_calSlideDir = 1;
                m_calSlideT = 0.0f;
            } else if (h.kind == 3) {
                if (m_calMonthOffset != 0) {
                    m_calSlideDir = (m_calMonthOffset > 0) ? -1 : 1;
                    m_calMonthOffset = 0;
                    m_calSlideT = 0.0f;
                }
            } else if (h.kind == 4) {
                cfg.notifDnd = !cfg.notifDnd;
                cfg.save();
                daemon.setOptions(cfg.notifDnd, cfg.notifSound, cfg.notifBanners);
            } else if (h.kind == 5) {
                auto snapItems = daemon.snapshot();
                int n = std::min<int>(static_cast<int>(snapItems.size()), 6);
                for (int i = 0; i < n; ++i) {
                    float ry = m_cardY.count(snapItems[i].id) ? m_cardY[snapItems[i].id] : (i * 82.f * m_lastScale);
                    m_exiting.push_back({snapItems[i], 0.0f, i * 0.035f, ry});
                }
                m_emptyAnimT = 0.0f;
                daemon.clearAll();
            } else if (h.kind == 6) {
                auto snapItems = daemon.snapshot();
                for (size_t i = 0; i < snapItems.size(); ++i) {
                    if (snapItems[i].id == h.id) {
                        float ry = m_cardY.count(h.id) ? m_cardY[h.id] : (i * 82.f * m_lastScale);
                        m_exiting.push_back({snapItems[i], 0.0f, 0.0f, ry});
                        break;
                    }
                }
                daemon.removeNotification(h.id);
            }
            return true;
        }
    }
    return true;
}

bool CNotifPanel::isHoveringInteractive(float mx, float my) const {
    for (const auto& h : m_toastHits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) return true;
    }
    if (!m_open) return false;
    for (const auto& h : m_panelHits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) return true;
    }
    return false;
}
