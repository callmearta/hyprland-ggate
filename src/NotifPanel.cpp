#include "NotifPanel.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

void drawGlassBox(const SShellConfig& cfg, float x, float y, float w, float h, float rad, float alpha, float scale) {
    SGlassParams gp;
    gp.x = x; gp.y = y; gp.w = w; gp.h = h;
    gp.radii = {rad, rad, rad, rad};
    gp.tintColor = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    gp.tintAmount = cfg.glassTint;
    gp.bezel = cfg.glassBezel * scale;
    gp.thickness = cfg.glassThickness * scale;
    gp.ior = cfg.glassIor;
    gp.dispersion = cfg.glassDispersion;
    gp.frost = cfg.glassFrost * scale;
    gp.rim = cfg.glassRim;
    gp.saturation = cfg.glassSaturation;
    gp.glassPad = 8.0f * scale;
    gp.shadowAmt = cfg.glassShadow;
    gp.opacity = alpha;
    g_glassEngine.drawGlassCard(gp, 0, 0); // overridden below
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
            else ex.t += dt / 0.25f;
        }
        m_exiting.erase(std::remove_if(m_exiting.begin(), m_exiting.end(),
            [](const SExitingNotif& e) { return e.t >= 1.0f; }), m_exiting.end());
        m_animating = true;
    }

    float prevCal = m_calSlideT;
    m_calSlideT = std::min(1.0f, m_calSlideT + dt / 0.18f);
    if (std::abs(m_calSlideT - prevCal) > 0.0005f) m_animating = true;

    float prevEmpty = m_emptyAnimT;
    if (!m_hadNotifs && m_exiting.empty()) {
        m_emptyAnimT = std::min(1.0f, m_emptyAnimT + dt / 0.28f);
    } else {
        m_emptyAnimT = 0.0f;
    }
    if (std::abs(m_emptyAnimT - prevEmpty) > 0.0005f) m_animating = true;
}

void CNotifPanel::drawToasts(const SShellConfig& cfg, CNotifDaemon& daemon, int fbW, int fbH, float scale) {
    m_toastHits.clear();
    auto items = daemon.snapshot();
    const float tw = 340.0f * scale;
    const float th = 76.0f * scale;
    const float txBase = fbW - tw - 14.0f * scale;
    float ty = 38.0f * scale;
    int shown = 0;

    for (const auto& n : items) {
        if (n.toastAnimT <= 0.005f) continue;
        if (shown >= 3) break;
        float e = easeOutCubic(n.toastAnimT);
        float tx = txBase + (1.0f - e) * 36.0f * scale;

        SGlassParams gp;
        gp.x = tx; gp.y = ty; gp.w = tw; gp.h = th;
        gp.radii = {18.f * scale, 18.f * scale, 18.f * scale, 18.f * scale};
        gp.tintColor = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
        gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
        gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
        gp.saturation = cfg.glassSaturation; gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = e;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
        float ink = g_glassEngine.adaptiveInk("toast_" + std::to_string(n.id), tx, ty, tw, th, fbW, fbH, gp.tintColor, cfg.glassTint);

        SGLTex appT = g_texCache.getText(n.appName, "SF Pro Text Bold 9", 1, 1, 1, 0.72f, false);
        SGLTex timeT = g_texCache.getText(n.timeStr, "SF Pro Text 8", 1, 1, 1, 0.55f, false);
        SGLTex sumT = g_texCache.getText(n.summary, "SF Pro Text Bold 10", 1, 1, 1, 0.98f, false);
        SGLTex bodyT = n.body.empty() ? SGLTex{} : g_texCache.getText(n.body, "SF Pro Text 9", 1, 1, 1, 0.80f, false);

        if (appT.id) g_glassEngine.drawTextureQuad(appT.id, tx + 14.f * scale, ty + 10.f * scale, std::min(tw - 80.f * scale, (float)appT.w), (float)appT.h, fbW, fbH, e, ink);
        if (timeT.id) g_glassEngine.drawTextureQuad(timeT.id, tx + tw - timeT.w - 14.f * scale, ty + 10.f * scale, (float)timeT.w, (float)timeT.h, fbW, fbH, e, ink);
        if (sumT.id) g_glassEngine.drawTextureQuad(sumT.id, tx + 14.f * scale, ty + 29.f * scale, std::min(tw - 28.f * scale, (float)sumT.w), (float)sumT.h, fbW, fbH, e, ink);
        if (bodyT.id) g_glassEngine.drawTextureQuad(bodyT.id, tx + 14.f * scale, ty + 49.f * scale, std::min(tw - 28.f * scale, (float)bodyT.w), (float)bodyT.h, fbW, fbH, e, ink);

        m_toastHits.push_back({tx, ty, tw, th, 0, n.id});
        ty += th + 8.0f * scale;
        shown++;
    }
}

void CNotifPanel::drawPanel(const SShellConfig& cfg, const SSystemSnapshot& snap, CNotifDaemon& daemon, int fbW, int fbH, float scale) {
    m_panelHits.clear();
    m_lastScale = scale;
    if (m_animT <= 0.005f) {
        m_listHInit = false;
        return;
    }

    const float pw = 360.0f * scale;
    const float px = fbW - pw - 14.0f * scale;
    const float by = 38.0f * scale;
    const float gap = 10.0f * scale;

    auto rowEase = [&](int row) -> float {
        float start = row * 0.09f;
        float u = std::clamp((m_animT - start) / 0.72f, 0.0f, 1.0f);
        return easeOutCubic(u);
    };

    auto drawGlass = [&](float x, float y, float w, float h, float rad, float re) {
        float sc = 0.94f + 0.06f * re;
        float sw = w * sc, sh = h * sc;
        SGlassParams gp;
        gp.x = x + (w - sw) * 0.5f; gp.y = y + (h - sh) * 0.5f; gp.w = sw; gp.h = sh;
        gp.radii = {rad * sc, rad * sc, rad * sc, rad * sc};
        gp.tintColor = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
        gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
        gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
        gp.saturation = cfg.glassSaturation; gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = re;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
    };

    m_panelX = px; m_panelY = by; m_panelW = pw; m_panelH = 610.0f * scale;

    // Row 0: Clock & Weather
    const std::array<float, 4> npTint = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    if (float r0 = rowEase(0); r0 > 0.005f) {
        float y0 = by - 14.f * scale * (1.0f - r0);
        drawGlass(px, y0, pw, 92.f * scale, 22.f * scale, r0);
        float ink0 = g_glassEngine.adaptiveInk("np_clock", px, y0, pw, 92.f * scale, fbW, fbH, npTint, cfg.glassTint);
        SGLTex bigT = g_texCache.getText(snap.timeBigStr, "SF Pro Display Bold 26", 1, 1, 1, 0.98f, false);
        SGLTex dateT = g_texCache.getText(snap.dateFullStr, "SF Pro Text Medium 11", 1, 1, 1, 0.78f, false);
        SGLTex wTemp = g_texCache.getText(snap.weatherTemp, "SF Pro Display Bold 20", 1, 1, 1, 0.96f, false);
        SGLTex wDesc = g_texCache.getText(snap.weatherDesc, "SF Pro Text 9", 1, 1, 1, 0.72f, false);
        if (bigT.id) g_glassEngine.drawTextureQuad(bigT.id, px + 18.f * scale, y0 + 14.f * scale, (float)bigT.w, (float)bigT.h, fbW, fbH, r0, ink0);
        if (dateT.id) g_glassEngine.drawTextureQuad(dateT.id, px + 18.f * scale, y0 + 58.f * scale, (float)dateT.w, (float)dateT.h, fbW, fbH, r0, ink0);
        if (wTemp.id) g_glassEngine.drawTextureQuad(wTemp.id, px + pw - wTemp.w - 18.f * scale, y0 + 18.f * scale, (float)wTemp.w, (float)wTemp.h, fbW, fbH, r0, ink0);
        if (wDesc.id) g_glassEngine.drawTextureQuad(wDesc.id, px + pw - wDesc.w - 18.f * scale, y0 + 54.f * scale, (float)wDesc.w, (float)wDesc.h, fbW, fbH, r0, ink0);
    }

    // Row 1: Interactive Calendar
    if (float r1 = rowEase(1); r1 > 0.005f) {
        float y1 = by + 92.f * scale + gap - 14.f * scale * (1.0f - r1);
        float calH = 214.f * scale;
        drawGlass(px, y1, pw, calH, 22.f * scale, r1);

        std::time_t nowT = std::time(nullptr);
        std::tm nowTm{};
        localtime_r(&nowT, &nowTm);
        int curY = nowTm.tm_year + 1900, curM = nowTm.tm_mon, curD = nowTm.tm_mday;

        int dispY = curY, dispM = curM + m_calMonthOffset;
        while (dispM < 0) { dispM += 12; dispY--; }
        while (dispM >= 12) { dispM -= 12; dispY++; }

        std::tm first{};
        first.tm_year = dispY - 1900; first.tm_mon = dispM; first.tm_mday = 1;
        std::mktime(&first);
        int startWday = first.tm_wday;
        static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
        int daysInM = mdays[dispM];
        if (dispM == 1 && ((dispY % 4 == 0 && dispY % 100 != 0) || (dispY % 400 == 0))) daysInM = 29;

        char mBuf[32];
        std::strftime(mBuf, sizeof(mBuf), "%B %Y", &first);
        const float calE = easeOutCubic(m_calSlideT);
        const float calDx = (1.0f - calE) * 18.f * scale * static_cast<float>(m_calSlideDir);
        const float calA = r1 * (0.35f + 0.65f * calE);
        SGLTex mTitle = g_texCache.getText(mBuf, "SF Pro Text Bold 11", 1, 1, 1, 0.96f, false);
        SGLTex prevA = g_texCache.getText("<", "SF Pro Text Bold 11", 1, 1, 1, 0.80f, false);
        SGLTex nextA = g_texCache.getText(">", "SF Pro Text Bold 11", 1, 1, 1, 0.80f, false);
        if (mTitle.id) g_glassEngine.drawTextureQuad(mTitle.id, px + 18.f * scale + calDx, y1 + 14.f * scale, (float)mTitle.w, (float)mTitle.h, fbW, fbH, calA);
        m_panelHits.push_back({px + 18.f * scale, y1 + 10.f * scale, 160.f * scale, 24.f * scale, 3, 0});
        if (prevA.id) g_glassEngine.drawTextureQuad(prevA.id, px + pw - 56.f * scale, y1 + 14.f * scale, (float)prevA.w, (float)prevA.h, fbW, fbH, r1);
        if (nextA.id) g_glassEngine.drawTextureQuad(nextA.id, px + pw - 28.f * scale, y1 + 14.f * scale, (float)nextA.w, (float)nextA.h, fbW, fbH, r1);
        m_panelHits.push_back({px + pw - 64.f * scale, y1 + 8.f * scale, 24.f * scale, 26.f * scale, 1, 0});
        m_panelHits.push_back({px + pw - 36.f * scale, y1 + 8.f * scale, 24.f * scale, 26.f * scale, 2, 0});

        const char* wdays[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
        const float cellW = (pw - 32.f * scale) / 7.0f;
        for (int c = 0; c < 7; ++c) {
            SGLTex wt = g_texCache.getText(wdays[c], "SF Pro Text Bold 8", 1, 1, 1, 0.50f, false);
            if (wt.id) g_glassEngine.drawTextureQuad(wt.id, px + 16.f * scale + c * cellW + (cellW - wt.w) * 0.5f, y1 + 42.f * scale, (float)wt.w, (float)wt.h, fbW, fbH, r1);
        }

        SGLTex todayCirc = g_texCache.getSolidPill(24, 24, 12.f, 0.04f, 0.52f, 1.0f, 0.95f);
        for (int d = 1; d <= daysInM; ++d) {
            int slot = startWday + (d - 1);
            int row = slot / 7, col = slot % 7;
            float cx = px + 16.f * scale + col * cellW + calDx;
            float cy = y1 + 64.f * scale + row * 24.f * scale;
            bool isToday = (dispY == curY && dispM == curM && d == curD);
            if (isToday && todayCirc.id) {
                g_glassEngine.drawTextureQuad(todayCirc.id, cx + (cellW - 22.f * scale) * 0.5f, cy - 2.f * scale, 22.f * scale, 22.f * scale, fbW, fbH, calA);
            }
            SGLTex dtTex = g_texCache.getText(std::to_string(d), isToday ? "SF Pro Text Bold 9" : "SF Pro Text 9", 1, 1, 1, isToday ? 1.0f : 0.88f, false);
            if (dtTex.id) g_glassEngine.drawTextureQuad(dtTex.id, cx + (cellW - dtTex.w) * 0.5f, cy + (18.f * scale - dtTex.h) * 0.5f, (float)dtTex.w, (float)dtTex.h, fbW, fbH, calA);
        }
    }

    // Row 2: Notifications List
    if (float r2 = rowEase(2); r2 > 0.005f) {
        auto items = daemon.snapshot();
        int count = std::min<int>(static_cast<int>(items.size()), 4);
        m_hadNotifs = (count > 0);
        float targetListH = std::max(110.f * scale, 56.f * scale + count * 64.f * scale);
        if (!m_listHInit) { m_listHCur = targetListH; m_listHInit = true; }
        else {
            m_listHCur += (targetListH - m_listHCur) * (1.0f - std::exp(-16.0f * m_lastDt));
            if (std::abs(m_listHCur - targetListH) > 0.5f) m_animating = true;
            else m_listHCur = targetListH;
        }
        float y2 = by + 92.f * scale + gap + 214.f * scale + gap - 14.f * scale * (1.0f - r2);
        drawGlass(px, y2, pw, m_listHCur, 22.f * scale, r2);
        m_panelH = (y2 + m_listHCur) - by;

        SGLTex nHdr = g_texCache.getText("Notifications", "SF Pro Text Bold 11", 1, 1, 1, 0.96f, false);
        if (nHdr.id) g_glassEngine.drawTextureQuad(nHdr.id, px + 18.f * scale, y2 + 14.f * scale, (float)nHdr.w, (float)nHdr.h, fbW, fbH, r2);

        SGLTex dndPill = g_texCache.getSolidPill(52, 22, 11.f, cfg.notifDnd ? 0.45f : 1.f, cfg.notifDnd ? 0.35f : 1.f, cfg.notifDnd ? 0.95f : 1.f, cfg.notifDnd ? 0.88f : 0.16f);
        SGLTex dndTxt = g_texCache.getText("DND", "SF Pro Text Bold 8", 1, 1, 1, 0.95f, false);
        float dndX = px + pw - 134.f * scale, dndY = y2 + 12.f * scale;
        if (dndPill.id) g_glassEngine.drawTextureQuad(dndPill.id, dndX, dndY, 52.f * scale, 22.f * scale, fbW, fbH, r2);
        if (dndTxt.id) g_glassEngine.drawTextureQuad(dndTxt.id, dndX + (52.f * scale - dndTxt.w) * 0.5f, dndY + (22.f * scale - dndTxt.h) * 0.5f, (float)dndTxt.w, (float)dndTxt.h, fbW, fbH, r2);
        m_panelHits.push_back({dndX, dndY, 52.f * scale, 22.f * scale, 4, 0});

        SGLTex clrPill = g_texCache.getSolidPill(60, 22, 11.f, 1, 1, 1, 0.16f);
        SGLTex clrTxt = g_texCache.getText("Clear", "SF Pro Text Medium 8", 1, 1, 1, 0.92f, false);
        float clrX = px + pw - 74.f * scale, clrY = y2 + 12.f * scale;
        if (clrPill.id) g_glassEngine.drawTextureQuad(clrPill.id, clrX, clrY, 60.f * scale, 22.f * scale, fbW, fbH, r2);
        if (clrTxt.id) g_glassEngine.drawTextureQuad(clrTxt.id, clrX + (60.f * scale - clrTxt.w) * 0.5f, clrY + (22.f * scale - clrTxt.h) * 0.5f, (float)clrTxt.w, (float)clrTxt.h, fbW, fbH, r2);
        m_panelHits.push_back({clrX, clrY, 60.f * scale, 22.f * scale, 5, 0});

        SGLTex cardBg = g_texCache.getSolidPill(static_cast<int>(pw - 24.f * scale), static_cast<int>(56.f * scale), 12.f * scale, 1, 1, 1, 0.08f);
        for (auto it = m_cardY.begin(); it != m_cardY.end();) {
            bool found = false;
            for (int i = 0; i < count; ++i) if (items[i].id == it->first) { found = true; break; }
            it = found ? std::next(it) : m_cardY.erase(it);
        }
        for (int i = 0; i < count; ++i) {
            const auto& n = items[i];
            float targetY = 44.f * scale + i * 62.f * scale;
            auto itY = m_cardY.find(n.id);
            float relY = (itY == m_cardY.end()) ? targetY : itY->second;
            relY += (targetY - relY) * (1.0f - std::exp(-18.0f * m_lastDt));
            if (std::abs(targetY - relY) > 0.5f) m_animating = true;
            else relY = targetY;
            m_cardY[n.id] = relY;

            float ny = y2 + relY;
            if (cardBg.id) g_glassEngine.drawTextureQuad(cardBg.id, px + 12.f * scale, ny, pw - 24.f * scale, 56.f * scale, fbW, fbH, r2);
            SGLTex aT = g_texCache.getText(n.appName + " · " + n.timeStr, "SF Pro Text 8", 1, 1, 1, 0.62f, false);
            SGLTex sT = g_texCache.getText(n.summary, "SF Pro Text Bold 9", 1, 1, 1, 0.96f, false);
            SGLTex xT = g_texCache.getText("×", "SF Pro Text Bold 10", 1, 1, 1, 0.65f, false);
            if (aT.id) g_glassEngine.drawTextureQuad(aT.id, px + 22.f * scale, ny + 8.f * scale, std::min(pw - 64.f * scale, (float)aT.w), (float)aT.h, fbW, fbH, r2);
            if (sT.id) g_glassEngine.drawTextureQuad(sT.id, px + 22.f * scale, ny + 26.f * scale, std::min(pw - 48.f * scale, (float)sT.w), (float)sT.h, fbW, fbH, r2);
            if (xT.id) g_glassEngine.drawTextureQuad(xT.id, px + pw - 32.f * scale, ny + 6.f * scale, (float)xT.w, (float)xT.h, fbW, fbH, r2);
            m_panelHits.push_back({px + pw - 38.f * scale, ny, 26.f * scale, 26.f * scale, 6, n.id});
        }
        for (const auto& ex : m_exiting) {
            float u = std::clamp(ex.t, 0.0f, 1.0f);
            float slide = u * u * (3.0f - 2.0f * u);
            float alpha = r2 * (1.0f - easeOutCubic(u));
            if (alpha <= 0.005f) continue;
            float dx = -slide * (pw * 0.45f);
            float ny = y2 + ex.y;
            if (cardBg.id) g_glassEngine.drawTextureQuad(cardBg.id, px + 12.f * scale + dx, ny, pw - 24.f * scale, 56.f * scale, fbW, fbH, alpha);
            SGLTex aT = g_texCache.getText(ex.notif.appName + " · " + ex.notif.timeStr, "SF Pro Text 8", 1, 1, 1, 0.62f, false);
            SGLTex sT = g_texCache.getText(ex.notif.summary, "SF Pro Text Bold 9", 1, 1, 1, 0.96f, false);
            if (aT.id) g_glassEngine.drawTextureQuad(aT.id, px + 22.f * scale + dx, ny + 8.f * scale, std::min(pw - 64.f * scale, (float)aT.w), (float)aT.h, fbW, fbH, alpha);
            if (sT.id) g_glassEngine.drawTextureQuad(sT.id, px + 22.f * scale + dx, ny + 26.f * scale, std::min(pw - 48.f * scale, (float)sT.w), (float)sT.h, fbW, fbH, alpha);
        }
        if (count == 0 && m_exiting.empty()) {
            float ee = easeOutCubic(m_emptyAnimT);
            float ey = y2 + 62.f * scale + (1.0f - ee) * 16.f * scale;
            SGLTex emptyT = g_texCache.getText("No Notifications", "SF Pro Text 10", 1, 1, 1, 0.50f, false);
            if (emptyT.id) g_glassEngine.drawTextureQuad(emptyT.id, px + (pw - emptyT.w) * 0.5f, ey, (float)emptyT.w, (float)emptyT.h, fbW, fbH, r2 * ee);
        }
    }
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
            if (h.kind == 1) { m_calMonthOffset--; m_calSlideT = 0.0f; m_calSlideDir = -1; }
            else if (h.kind == 2) { m_calMonthOffset++; m_calSlideT = 0.0f; m_calSlideDir = 1; }
            else if (h.kind == 3) {
                if (m_calMonthOffset != 0) {
                    m_calSlideDir = m_calMonthOffset > 0 ? -1 : 1;
                    m_calMonthOffset = 0;
                    m_calSlideT = 0.0f;
                }
            }
            else if (h.kind == 4) { cfg.notifDnd = !cfg.notifDnd; cfg.save(); daemon.setOptions(cfg.notifDnd, cfg.notifSound); }
            else if (h.kind == 5) {
                auto snapItems = daemon.snapshot();
                int n = std::min<int>(static_cast<int>(snapItems.size()), 4);
                for (int i = 0; i < n; ++i) {
                    float ry = m_cardY.count(snapItems[i].id) ? m_cardY[snapItems[i].id] : (44.f + i * 62.f) * m_lastScale;
                    m_exiting.push_back({snapItems[i], 0.0f, i * 0.045f, ry});
                }
                m_emptyAnimT = 0.0f;
                daemon.clearAll();
            }
            else if (h.kind == 6) {
                auto snapItems = daemon.snapshot();
                for (size_t i = 0; i < snapItems.size(); ++i) {
                    if (snapItems[i].id == h.id) {
                        float ry = m_cardY.count(h.id) ? m_cardY[h.id] : (44.f + i * 62.f) * m_lastScale;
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
