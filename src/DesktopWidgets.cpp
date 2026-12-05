#include "DesktopWidgets.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

void CDesktopWidgets::draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale, float alpha) {
    m_hits.clear();
    if (alpha <= 0.01f) return;

    auto drawGlass = [&](float x, float y, float w, float h, float rad) {
        SGlassParams gp;
        gp.x = x; gp.y = y; gp.w = w; gp.h = h;
        gp.radii = {rad, rad, rad, rad};
        gp.tintColor = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
        gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
        gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
        gp.saturation = cfg.glassSaturation; gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = alpha;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
    };

    const float colW = 248.0f * scale;
    const float lx = 28.0f * scale;
    const float rx = fbW - colW - 28.0f * scale;
    const float topY = 48.0f * scale;
    const float gap = 14.0f * scale;

    const std::array<float, 4> wTint = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};

    // 1. Left-Top: Clock & Date Widget
    const float clkH = 116.0f * scale;
    drawGlass(lx, topY, colW, clkH, 22.f * scale);
    float clkInk = g_glassEngine.adaptiveInk("wid_clk", lx, topY, colW, clkH, fbW, fbH, wTint, cfg.glassTint);
    SGLTex bigT = g_texCache.getText(snap.timeBigStr, "SF Pro Display Bold 28", 1, 1, 1, 0.98f, false);
    SGLTex dateT = g_texCache.getText(snap.dateFullStr, "SF Pro Text Medium 11", 1, 1, 1, 0.80f, false);
    SGLTex upT = g_texCache.getText("Up " + snap.uptimeStr, "SF Pro Text 8", 1, 1, 1, 0.56f, false);
    if (bigT.id) g_glassEngine.drawTextureQuad(bigT.id, lx + 18.f * scale, topY + 14.f * scale, (float)bigT.w, (float)bigT.h, fbW, fbH, alpha, clkInk);
    if (dateT.id) g_glassEngine.drawTextureQuad(dateT.id, lx + 18.f * scale, topY + 60.f * scale, (float)dateT.w, (float)dateT.h, fbW, fbH, alpha, clkInk);
    if (upT.id) g_glassEngine.drawTextureQuad(upT.id, lx + 18.f * scale, topY + 86.f * scale, (float)upT.w, (float)upT.h, fbW, fbH, alpha, clkInk);

    // 2. Left-Bottom: Calendar Widget
    const float calY = topY + clkH + gap;
    const float calH = 204.0f * scale;
    drawGlass(lx, calY, colW, calH, 22.f * scale);
    float calInk = g_glassEngine.adaptiveInk("wid_cal", lx, calY, colW, calH, fbW, fbH, wTint, cfg.glassTint);
    std::time_t nowT = std::time(nullptr);
    std::tm nowTm{};
    localtime_r(&nowT, &nowTm);
    std::tm first = nowTm;
    first.tm_mday = 1;
    std::mktime(&first);
    int startWday = first.tm_wday;
    static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int y = nowTm.tm_year + 1900, m = nowTm.tm_mon;
    int daysInM = mdays[m] + ((m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) ? 1 : 0);

    char mBuf[32];
    std::strftime(mBuf, sizeof(mBuf), "%B %Y", &nowTm);
    SGLTex mTitle = g_texCache.getText(mBuf, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
    if (mTitle.id) g_glassEngine.drawTextureQuad(mTitle.id, lx + 16.f * scale, calY + 14.f * scale, (float)mTitle.w, (float)mTitle.h, fbW, fbH, alpha, calInk);

    const char* wdays[] = {"S", "M", "T", "W", "T", "F", "S"};
    const float cellW = (colW - 24.f * scale) / 7.0f;
    for (int c = 0; c < 7; ++c) {
        SGLTex wt = g_texCache.getText(wdays[c], "SF Pro Text Bold 8", 1, 1, 1, 0.48f, false);
        if (wt.id) g_glassEngine.drawTextureQuad(wt.id, lx + 12.f * scale + c * cellW + (cellW - wt.w) * 0.5f, calY + 38.f * scale, (float)wt.w, (float)wt.h, fbW, fbH, alpha, calInk);
    }
    SGLTex todayCirc = g_texCache.getSolidPill(22, 22, 11.f, 0.04f, 0.52f, 1.0f, 0.95f);
    for (int d = 1; d <= daysInM; ++d) {
        int slot = startWday + (d - 1);
        int row = slot / 7, col = slot % 7;
        float cx = lx + 12.f * scale + col * cellW;
        float cy = calY + 58.f * scale + row * 22.f * scale;
        bool isToday = (d == nowTm.tm_mday);
        if (isToday && todayCirc.id) {
            g_glassEngine.drawTextureQuad(todayCirc.id, cx + (cellW - 20.f * scale) * 0.5f, cy - 2.f * scale, 20.f * scale, 20.f * scale, fbW, fbH, alpha);
        }
        SGLTex dtTex = g_texCache.getText(std::to_string(d), isToday ? "SF Pro Text Bold 8" : "SF Pro Text 8", 1, 1, 1, isToday ? 1.0f : 0.86f, false);
        if (dtTex.id) g_glassEngine.drawTextureQuad(dtTex.id, cx + (cellW - dtTex.w) * 0.5f, cy + (16.f * scale - dtTex.h) * 0.5f, (float)dtTex.w, (float)dtTex.h, fbW, fbH, alpha, isToday ? 0.0f : calInk);
    }

    // 3. Right-Top: Weather Widget
    const float wH = 112.0f * scale;
    drawGlass(rx, topY, colW, wH, 22.f * scale);
    float wInk = g_glassEngine.adaptiveInk("wid_weather", rx, topY, colW, wH, fbW, fbH, wTint, cfg.glassTint);
    SGLTex cityT = g_texCache.getText(snap.weatherCity, "SF Pro Text Bold 11", 1, 1, 1, 0.96f, false);
    SGLTex tempT = g_texCache.getText(snap.weatherTemp, "SF Pro Display Bold 26", 1, 1, 1, 0.98f, false);
    SGLTex descT = g_texCache.getText(snap.weatherDesc, "SF Pro Text Medium 10", 1, 1, 1, 0.80f, false);
    SGLTex feelT = snap.weatherFeels.empty() ? SGLTex{} : g_texCache.getText(snap.weatherFeels, "SF Pro Text 8", 1, 1, 1, 0.60f, false);
    if (cityT.id) g_glassEngine.drawTextureQuad(cityT.id, rx + 18.f * scale, topY + 14.f * scale, (float)cityT.w, (float)cityT.h, fbW, fbH, alpha, wInk);
    if (tempT.id) g_glassEngine.drawTextureQuad(tempT.id, rx + 18.f * scale, topY + 40.f * scale, (float)tempT.w, (float)tempT.h, fbW, fbH, alpha, wInk);
    if (descT.id) g_glassEngine.drawTextureQuad(descT.id, rx + 18.f * scale, topY + 80.f * scale, (float)descT.w, (float)descT.h, fbW, fbH, alpha, wInk);
    if (feelT.id) g_glassEngine.drawTextureQuad(feelT.id, rx + colW - feelT.w - 18.f * scale, topY + 82.f * scale, (float)feelT.w, (float)feelT.h, fbW, fbH, alpha, wInk);

    // 4. Right-Middle: System Usage Widget
    const float sysY = topY + wH + gap;
    const float sysH = 122.0f * scale;
    drawGlass(rx, sysY, colW, sysH, 22.f * scale);
    float sysInk = g_glassEngine.adaptiveInk("wid_sys", rx, sysY, colW, sysH, fbW, fbH, wTint, cfg.glassTint);
    SGLTex sysHdr = g_texCache.getText("System", "SF Pro Text Bold 11", 1, 1, 1, 0.96f, false);
    if (sysHdr.id) g_glassEngine.drawTextureQuad(sysHdr.id, rx + 18.f * scale, sysY + 14.f * scale, (float)sysHdr.w, (float)sysHdr.h, fbW, fbH, alpha, sysInk);

    const float barW = colW - 36.f * scale;
    SGLTex barBg = g_texCache.getSolidPill(static_cast<int>(barW), 6, 3.f, 0, 0, 0, 0.35f);
    SGLTex barFg = g_texCache.getSolidPill(64, 6, 3.f, 0.04f, 0.52f, 1.0f, 0.95f);

    SGLTex cpuLbl = g_texCache.getText("CPU  " + std::to_string(snap.cpuPct) + "%", "SF Pro Text 9", 1, 1, 1, 0.85f, false);
    if (cpuLbl.id) g_glassEngine.drawTextureQuad(cpuLbl.id, rx + 18.f * scale, sysY + 40.f * scale, (float)cpuLbl.w, (float)cpuLbl.h, fbW, fbH, alpha, sysInk);
    if (barBg.id) g_glassEngine.drawTextureQuad(barBg.id, rx + 18.f * scale, sysY + 58.f * scale, barW, 6.f * scale, fbW, fbH, alpha);
    if (barFg.id) g_glassEngine.drawTextureQuad(barFg.id, rx + 18.f * scale, sysY + 58.f * scale, std::max(6.f * scale, barW * snap.cpuPct / 100.f), 6.f * scale, fbW, fbH, alpha);

    char ramBuf[48];
    std::snprintf(ramBuf, sizeof(ramBuf), "RAM  %.1f / %.0f GB", snap.ramUsedGb, snap.ramTotalGb);
    SGLTex ramLbl = g_texCache.getText(ramBuf, "SF Pro Text 9", 1, 1, 1, 0.85f, false);
    if (ramLbl.id) g_glassEngine.drawTextureQuad(ramLbl.id, rx + 18.f * scale, sysY + 76.f * scale, (float)ramLbl.w, (float)ramLbl.h, fbW, fbH, alpha, sysInk);
    if (barBg.id) g_glassEngine.drawTextureQuad(barBg.id, rx + 18.f * scale, sysY + 94.f * scale, barW, 6.f * scale, fbW, fbH, alpha);
    if (barFg.id) g_glassEngine.drawTextureQuad(barFg.id, rx + 18.f * scale, sysY + 94.f * scale, std::max(6.f * scale, barW * snap.ramPct / 100.f), 6.f * scale, fbW, fbH, alpha);

    // 5. Right-Bottom: Media Widget
    const float medY = sysY + sysH + gap;
    const float medH = 104.0f * scale;
    drawGlass(rx, medY, colW, medH, 22.f * scale);
    float medInk = g_glassEngine.adaptiveInk("wid_media", rx, medY, colW, medH, fbW, fbH, wTint, cfg.glassTint);
    SGLTex medTitle = g_texCache.getText(snap.mediaTitle, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
    SGLTex mArt = snap.mediaArtist.empty() ? SGLTex{} : g_texCache.getText(snap.mediaArtist, "SF Pro Text 8", 1, 1, 1, 0.70f, false);
    if (medTitle.id) g_glassEngine.drawTextureQuad(medTitle.id, rx + 18.f * scale, medY + 14.f * scale, std::min(colW - 36.f * scale, (float)medTitle.w), (float)medTitle.h, fbW, fbH, alpha, medInk);
    if (mArt.id) g_glassEngine.drawTextureQuad(mArt.id, rx + 18.f * scale, medY + 34.f * scale, std::min(colW - 36.f * scale, (float)mArt.w), (float)mArt.h, fbW, fbH, alpha, medInk);

    SGLTex prevI = g_texCache.getSvgTinted("/usr/share/icons/MacTahoe/actions/16/media-skip-backward.svg", 16, 16, 1, 1, 1, 0.95f);
    SGLTex playI = g_texCache.getSvgTinted(snap.mediaPlaying ? "/usr/share/icons/MacTahoe/actions/16/media-playback-pause.svg" : "/usr/share/icons/MacTahoe/actions/16/media-playback-start.svg", 18, 18, 1, 1, 1, 0.98f);
    SGLTex nextI = g_texCache.getSvgTinted("/usr/share/icons/MacTahoe/actions/16/media-skip-forward.svg", 16, 16, 1, 1, 1, 0.95f);
    if (prevI.id) { g_glassEngine.drawTextureQuad(prevI.id, rx + 44.f * scale, medY + 66.f * scale, 16, 16, fbW, fbH, alpha, medInk); m_hits.push_back({rx + 36.f * scale, medY + 58.f * scale, 32, 32, "playerctl previous"}); }
    if (playI.id) { g_glassEngine.drawTextureQuad(playI.id, rx + colW * 0.5f - 9.f, medY + 65.f * scale, 18, 18, fbW, fbH, alpha, medInk); m_hits.push_back({rx + colW * 0.5f - 16.f, medY + 58.f * scale, 32, 32, "playerctl play-pause"}); }
    if (nextI.id) { g_glassEngine.drawTextureQuad(nextI.id, rx + colW - 60.f * scale, medY + 66.f * scale, 16, 16, fbW, fbH, alpha, medInk); m_hits.push_back({rx + colW - 68.f * scale, medY + 58.f * scale, 32, 32, "playerctl next"}); }
}

bool CDesktopWidgets::onMouseButton(float mx, float my, bool pressed) {
    if (!pressed) return false;
    for (const auto& h : m_hits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            CSystemState::spawnDetached(h.cmd);
            return true;
        }
    }
    return false;
}
