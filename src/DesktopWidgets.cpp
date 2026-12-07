#include "DesktopWidgets.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace {
std::string fmtTemp(float tempC, bool fahrenheit) {
    float v = fahrenheit ? (tempC * 9.0f / 5.0f + 32.0f) : tempC;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%.0f°", v);
    return buf;
}

std::string fmtSec(float sec) {
    int s = std::max(0, static_cast<int>(std::round(sec)));
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
    return buf;
}

std::string widgetsConfPath() {
    return CSystemState::homeDir() + "/.config/goldengate/widgets.conf";
}
} // namespace

CDesktopWidgets::CDesktopWidgets() {
    load();
}

void CDesktopWidgets::resetDefaults() {
    m_widgets = {
        {"w1", "clock", 0, 0.f, 0.f, ""},
        {"w2", "calendar", 0, 1.f, 0.f, ""},
        {"w3", "weather", 1, 0.f, 1.f, ""},
        {"w4", "player", 1, 0.f, 2.f, ""},
    };
    m_nextId = 5;
    save();
}

void CDesktopWidgets::load() {
    std::ifstream f(widgetsConfPath());
    if (!f.is_open()) {
        resetDefaults();
        return;
    }
    m_widgets.clear();
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> p;
        std::istringstream ss(line);
        std::string tok;
        while (std::getline(ss, tok, '|')) p.push_back(tok);
        if (p.size() >= 5) {
            SDesktopWidget w;
            w.id = p[0];
            w.type = p[1];
            try { w.size = std::clamp(std::stoi(p[2]), 0, 2); } catch (...) {}
            try { w.gx = std::stof(p[3]); } catch (...) {}
            try { w.gy = std::stof(p[4]); } catch (...) {}
            if (p.size() >= 6) w.extra = p[5];
            m_widgets.push_back(std::move(w));
            m_nextId++;
        }
    }
    if (m_widgets.empty()) resetDefaults();
}

void CDesktopWidgets::save() const {
    std::error_code ec;
    std::filesystem::path p(widgetsConfPath());
    std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream f(p);
    if (!f.is_open()) return;
    for (const auto& w : m_widgets) {
        f << w.id << "|" << w.type << "|" << w.size << "|" << w.gx << "|" << w.gy << "|" << w.extra << "\n";
    }
}

void CDesktopWidgets::addWidget(const std::string& type, int size, const std::string& extra) {
    float gx = 0.f, gy = 0.f;
    for (const auto& w : m_widgets) {
        float h = (w.size == 2) ? 2.f : 1.f;
        gy = std::max(gy, w.gy + h);
    }
    if (gy > 3.5f) { gx = 2.f; gy = 0.f; }
    SDesktopWidget nw;
    nw.id = "w" + std::to_string(m_nextId++);
    nw.type = type;
    nw.size = std::clamp(size, 0, 2);
    nw.gx = gx;
    nw.gy = gy;
    nw.extra = extra;
    m_widgets.push_back(std::move(nw));
    save();
}

void CDesktopWidgets::removeWidget(const std::string& id) {
    m_widgets.erase(std::remove_if(m_widgets.begin(), m_widgets.end(), [&](const SDesktopWidget& w) { return w.id == id; }), m_widgets.end());
    save();
}

void CDesktopWidgets::removeOneByType(const std::string& type) {
    for (auto it = m_widgets.rbegin(); it != m_widgets.rend(); ++it) {
        if (it->type == type) {
            m_widgets.erase(std::next(it).base());
            save();
            return;
        }
    }
}

void CDesktopWidgets::clearWidgets() {
    m_widgets.clear();
    save();
}

void CDesktopWidgets::draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale, float alpha) {
    m_hits.clear();
    if (alpha <= 0.01f) return;

    const float s = scale * cfg.widgetScale;
    const float unit = 168.0f * s;
    const float gap = 18.0f * s;
    const float medW = unit * 2.0f + gap;
    const float rad = 28.0f * s;
    const float ox = 28.0f * scale;
    const float oy = 48.0f * scale;
    m_lastScale = scale;
    m_lastUnit = unit;
    m_lastGap = gap;

    const std::array<float, 4> wTint = cfg.darkMode ? std::array<float, 4>{0.18f, 0.20f, 0.26f, 1.f} : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.f};
    auto acc = cfg.accentRgb();

    auto drawGlass = [&](float x, float y, float w, float h) {
        SGlassParams gp;
        gp.x = x; gp.y = y; gp.w = w; gp.h = h;
        gp.radii = {rad, rad, rad, rad};
        gp.tintColor = wTint;
        gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale; gp.thickness = cfg.glassThickness * scale;
        gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion; gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim;
        gp.saturation = cfg.glassSaturation; gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = alpha;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
    };

    std::time_t nowT = std::time(nullptr);
    std::tm nowTm{};
    localtime_r(&nowT, &nowTm);

    for (const auto& w : m_widgets) {
        const float ww = (w.size == 0) ? unit : medW;
        const float wh = (w.size == 2) ? medW : unit;
        float wx = ox + w.gx * (unit + gap);
        float wy = oy + w.gy * (unit + gap);
        if (m_dragId == w.id) {
            wx = m_dragCurX;
            wy = m_dragCurY;
        }

        if (w.type == "clock") {
            drawGlass(wx, wy, ww, wh);
            float ink = g_glassEngine.adaptiveInk("wid_" + w.id, wx, wy, ww, wh, fbW, fbH, wTint, cfg.glassTint);
            if (w.size <= 1) {
                float ringW = (w.size == 0) ? ww : unit;
                SGLTex ring = g_texCache.getClockTickRing(static_cast<int>(ringW), static_cast<int>(wh), rad, nowTm.tm_min, cfg.darkMode);
                if (ring.id) g_glassEngine.drawTextureQuad(ring.id, wx, wy, ringW, wh, fbW, fbH, alpha);

                char tzBuf[16] = "LOC";
                std::strftime(tzBuf, sizeof(tzBuf), "%Z", &nowTm);
                std::string tzStr(tzBuf);
                if (tzStr.size() > 3) tzStr = tzStr.substr(0, 3);
                for (char& c : tzStr) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                SGLTex tzT = g_texCache.getText(tzStr, "SF Pro Text Bold 9", 1, 1, 1, 0.72f, false);
                if (tzT.id) g_glassEngine.drawTextureQuad(tzT.id, wx + (ringW - tzT.w) * 0.5f, wy + 22.f * s, (float)tzT.w, (float)tzT.h, fbW, fbH, alpha, ink);

                char tBuf[16];
                if (cfg.clock24h) std::strftime(tBuf, sizeof(tBuf), "%H:%M", &nowTm);
                else {
                    int h12 = nowTm.tm_hour % 12; if (h12 == 0) h12 = 12;
                    std::snprintf(tBuf, sizeof(tBuf), "%d:%02d", h12, nowTm.tm_min);
                }
                SGLTex bigT = g_texCache.getText(tBuf, "SF Pro Display Bold 36", 1, 1, 1, 0.98f, false);
                if (bigT.id) g_glassEngine.drawTextureQuad(bigT.id, wx + (ringW - bigT.w) * 0.5f, wy + (wh - bigT.h) * 0.5f + 6.f * s, (float)bigT.w, (float)bigT.h, fbW, fbH, alpha, ink);

                if (w.size == 1) {
                    SGLTex dateT = g_texCache.getText(snap.dateFullStr, "SF Pro Text Bold 11", 1, 1, 1, 0.92f, false, static_cast<int>(unit - 16.f * s), 1);
                    SGLTex upT = g_texCache.getText("Uptime " + snap.uptimeStr, "SF Pro Text 9", 1, 1, 1, 0.65f, false);
                    if (dateT.id) g_glassEngine.drawTextureQuad(dateT.id, wx + unit + 12.f * s, wy + 52.f * s, (float)dateT.w, (float)dateT.h, fbW, fbH, alpha, ink);
                    if (upT.id) g_glassEngine.drawTextureQuad(upT.id, wx + unit + 12.f * s, wy + 78.f * s, (float)upT.w, (float)upT.h, fbW, fbH, alpha, ink);
                }
            } else {
                SGLTex ring = g_texCache.getClockTickRing(static_cast<int>(ww), static_cast<int>(wh), rad, nowTm.tm_min, cfg.darkMode);
                if (ring.id) g_glassEngine.drawTextureQuad(ring.id, wx, wy, ww, wh, fbW, fbH, alpha);
                char tBuf[16];
                std::strftime(tBuf, sizeof(tBuf), cfg.clock24h ? "%H:%M:%S" : "%I:%M:%S", &nowTm);
                SGLTex bigT = g_texCache.getText(tBuf, "SF Pro Display Bold 42", 1, 1, 1, 0.98f, false);
                SGLTex dateT = g_texCache.getText(snap.dateFullStr, "SF Pro Text Medium 13", 1, 1, 1, 0.78f, false);
                if (bigT.id) g_glassEngine.drawTextureQuad(bigT.id, wx + (ww - bigT.w) * 0.5f, wy + wh * 0.5f - bigT.h * 0.6f, (float)bigT.w, (float)bigT.h, fbW, fbH, alpha, ink);
                if (dateT.id) g_glassEngine.drawTextureQuad(dateT.id, wx + (ww - dateT.w) * 0.5f, wy + wh * 0.5f + 24.f * s, (float)dateT.w, (float)dateT.h, fbW, fbH, alpha, ink);
            }
        } else if (w.type == "calendar") {
            drawGlass(wx, wy, ww, wh);
            float ink = g_glassEngine.adaptiveInk("wid_" + w.id, wx, wy, ww, wh, fbW, fbH, wTint, cfg.glassTint);
            char mBuf[32];
            std::strftime(mBuf, sizeof(mBuf), "%B", &nowTm);
            for (char* p = mBuf; *p; ++p) *p = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));

            std::tm first = nowTm;
            first.tm_mday = 1;
            std::mktime(&first);
            int startWday = cfg.weekStartsMonday ? ((first.tm_wday + 6) % 7) : first.tm_wday;
            static const int mdays[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
            int y = nowTm.tm_year + 1900, m = nowTm.tm_mon;
            int daysInM = mdays[m] + ((m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) ? 1 : 0);

            float gx0 = wx + 14.f * s;
            float gy0 = wy + 12.f * s;
            float gridW = ww - 28.f * s;
            if (w.size == 1) {
                char wdBuf[16]; std::strftime(wdBuf, sizeof(wdBuf), "%A", &nowTm);
                SGLTex wdT = g_texCache.getText(wdBuf, "SF Pro Text Bold 10", 1.0f, 0.27f, 0.23f, 0.98f, false);
                SGLTex dayT = g_texCache.getText(std::to_string(nowTm.tm_mday), "SF Pro Display Bold 40", 1, 1, 1, 0.98f, false);
                SGLTex moT = g_texCache.getText(mBuf, "SF Pro Text Medium 10", 1, 1, 1, 0.72f, false);
                if (wdT.id) g_glassEngine.drawTextureQuad(wdT.id, wx + 20.f * s, wy + 22.f * s, (float)wdT.w, (float)wdT.h, fbW, fbH, alpha);
                if (dayT.id) g_glassEngine.drawTextureQuad(dayT.id, wx + 20.f * s, wy + 44.f * s, (float)dayT.w, (float)dayT.h, fbW, fbH, alpha, ink);
                if (moT.id) g_glassEngine.drawTextureQuad(moT.id, wx + 20.f * s, wy + 110.f * s, (float)moT.w, (float)moT.h, fbW, fbH, alpha, ink);
                gx0 = wx + unit * 0.85f;
                gridW = ww - unit * 0.85f - 14.f * s;
            } else {
                SGLTex mTitle = g_texCache.getText(mBuf, "SF Pro Text Bold 9", 1.0f, 0.27f, 0.23f, 0.98f, false);
                if (mTitle.id) g_glassEngine.drawTextureQuad(mTitle.id, gx0, gy0, (float)mTitle.w, (float)mTitle.h, fbW, fbH, alpha);
            }

            const char* wdaysSun[] = {"S", "M", "T", "W", "T", "F", "S"};
            const char* wdaysMon[] = {"M", "T", "W", "T", "F", "S", "S"};
            const char** wdays = cfg.weekStartsMonday ? wdaysMon : wdaysSun;
            const float cellW = gridW / 7.0f;
            const float rowH = (w.size == 2) ? 38.f * s : 19.f * s;
            const float hdrY = (w.size == 1) ? wy + 18.f * s : wy + 30.f * s;
            for (int c = 0; c < 7; ++c) {
                SGLTex wt = g_texCache.getText(wdays[c], "SF Pro Text Bold 7", 1, 1, 1, 0.50f, false);
                if (wt.id) g_glassEngine.drawTextureQuad(wt.id, gx0 + c * cellW + (cellW - wt.w) * 0.5f, hdrY, (float)wt.w, (float)wt.h, fbW, fbH, alpha, ink);
            }
            SGLTex todayCirc = g_texCache.getSolidPill(20, 20, 10.f, 1.0f, 0.27f, 0.23f, 0.96f);
            for (int d = 1; d <= daysInM; ++d) {
                int slot = startWday + (d - 1);
                int row = slot / 7, col = slot % 7;
                float cx = gx0 + col * cellW;
                float cy = hdrY + 16.f * s + row * rowH;
                bool isToday = (d == nowTm.tm_mday);
                if (isToday && todayCirc.id) {
                    g_glassEngine.drawTextureQuad(todayCirc.id, cx + (cellW - 18.f * s) * 0.5f, cy - 2.f * s, 18.f * s, 18.f * s, fbW, fbH, alpha);
                }
                SGLTex dtTex = g_texCache.getText(std::to_string(d), isToday ? "SF Pro Text Bold 8" : "SF Pro Text 8", 1, 1, 1, isToday ? 1.0f : 0.88f, false);
                if (dtTex.id) g_glassEngine.drawTextureQuad(dtTex.id, cx + (cellW - dtTex.w) * 0.5f, cy + (14.f * s - dtTex.h) * 0.5f, (float)dtTex.w, (float)dtTex.h, fbW, fbH, alpha, isToday ? 0.0f : ink);
            }
        } else if (w.type == "weather") {
            drawGlass(wx, wy, ww, wh);
            float ink = g_glassEngine.adaptiveInk("wid_" + w.id, wx, wy, ww, wh, fbW, fbH, wTint, cfg.glassTint);
            std::string curT = fmtTemp(snap.weatherTempC, cfg.weatherFahrenheit);
            std::string hlStr = "H:" + fmtTemp(snap.weatherHighC, cfg.weatherFahrenheit) + " L:" + fmtTemp(snap.weatherLowC, cfg.weatherFahrenheit);

            SGLTex cityT = g_texCache.getText(snap.weatherCity + " ↗", "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false, static_cast<int>(130.f * s), 1);
            SGLTex tempT = g_texCache.getText(curT, "SF Pro Display Bold 28", 1, 1, 1, 0.98f, false);
            SGLTex wIco = g_texCache.getWeatherIcon(snap.weatherCode, snap.weatherIsDay, static_cast<int>(20.f * s));
            SGLTex descT = g_texCache.getText(snap.weatherDesc, "SF Pro Text Medium 9", 1, 1, 1, 0.86f, false);
            SGLTex hlT = g_texCache.getText(hlStr, "SF Pro Text 8", 1, 1, 1, 0.72f, false);

            if (cityT.id) g_glassEngine.drawTextureQuad(cityT.id, wx + 18.f * s, wy + 14.f * s, (float)cityT.w, (float)cityT.h, fbW, fbH, alpha, ink);
            if (tempT.id) g_glassEngine.drawTextureQuad(tempT.id, wx + 18.f * s, wy + 34.f * s, (float)tempT.w, (float)tempT.h, fbW, fbH, alpha, ink);
            if (wIco.id) g_glassEngine.drawTextureQuad(wIco.id, wx + 18.f * s, wy + 80.f * s, 20.f * s, 20.f * s, fbW, fbH, alpha);
            if (descT.id) g_glassEngine.drawTextureQuad(descT.id, wx + 18.f * s, wy + 104.f * s, (float)descT.w, (float)descT.h, fbW, fbH, alpha, ink);
            if (hlT.id) g_glassEngine.drawTextureQuad(hlT.id, wx + 18.f * s, wy + 124.f * s, (float)hlT.w, (float)hlT.h, fbW, fbH, alpha, ink);

            if (w.size >= 1 && !snap.weatherHourly.empty()) {
                float divX = wx + unit * 0.88f;
                g_glassEngine.drawSolidRect(divX, wy + 22.f * s, 1.f, (w.size == 1 ? wh - 44.f * s : 120.f * s), 1, 1, 1, 0.14f * alpha, fbW, fbH);
                int nHr = std::min<int>(4, static_cast<int>(snap.weatherHourly.size()));
                float colW = (ww - (divX - wx) - 18.f * s) / std::max(1, nHr);
                for (int i = 0; i < nHr; ++i) {
                    const auto& h = snap.weatherHourly[i];
                    float hx = divX + 8.f * s + i * colW;
                    SGLTex hLbl = g_texCache.getText(h.label, "SF Pro Text Medium 8", 1, 1, 1, 0.72f, false);
                    SGLTex hIco = g_texCache.getWeatherIcon(h.code, h.isDay, static_cast<int>(20.f * s));
                    SGLTex hTmp = g_texCache.getText(fmtTemp(h.tempC, cfg.weatherFahrenheit), "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false);
                    if (hLbl.id) g_glassEngine.drawTextureQuad(hLbl.id, hx + (colW - hLbl.w) * 0.5f, wy + 40.f * s, (float)hLbl.w, (float)hLbl.h, fbW, fbH, alpha, ink);
                    if (hIco.id) g_glassEngine.drawTextureQuad(hIco.id, hx + (colW - 20.f * s) * 0.5f, wy + 68.f * s, 20.f * s, 20.f * s, fbW, fbH, alpha);
                    if (hTmp.id) g_glassEngine.drawTextureQuad(hTmp.id, hx + (colW - hTmp.w) * 0.5f, wy + 100.f * s, (float)hTmp.w, (float)hTmp.h, fbW, fbH, alpha, ink);
                }
            }
            if (w.size == 2 && !snap.weatherDaily.empty()) {
                float dy0 = wy + 166.f * s;
                g_glassEngine.drawSolidRect(wx + 18.f * s, dy0 - 8.f * s, ww - 36.f * s, 1.f, 1, 1, 1, 0.14f * alpha, fbW, fbH);
                for (size_t i = 0; i < snap.weatherDaily.size() && i < 5; ++i) {
                    const auto& d = snap.weatherDaily[i];
                    float ry = dy0 + i * 32.f * s;
                    SGLTex dName = g_texCache.getText(d.dayName, "SF Pro Text Medium 9", 1, 1, 1, 0.92f, false);
                    SGLTex dIco = g_texCache.getWeatherIcon(d.code, true, static_cast<int>(18.f * s));
                    SGLTex dLo = g_texCache.getText(fmtTemp(d.lowC, cfg.weatherFahrenheit), "SF Pro Text 9", 1, 1, 1, 0.62f, false);
                    SGLTex dHi = g_texCache.getText(fmtTemp(d.highC, cfg.weatherFahrenheit), "SF Pro Text Bold 9", 1, 1, 1, 0.96f, false);
                    if (dName.id) g_glassEngine.drawTextureQuad(dName.id, wx + 20.f * s, ry, (float)dName.w, (float)dName.h, fbW, fbH, alpha, ink);
                    if (dIco.id) g_glassEngine.drawTextureQuad(dIco.id, wx + 96.f * s, ry - 2.f * s, 18.f * s, 18.f * s, fbW, fbH, alpha);
                    if (dLo.id) g_glassEngine.drawTextureQuad(dLo.id, wx + ww - 84.f * s, ry, (float)dLo.w, (float)dLo.h, fbW, fbH, alpha, ink);
                    if (dHi.id) g_glassEngine.drawTextureQuad(dHi.id, wx + ww - 42.f * s, ry, (float)dHi.w, (float)dHi.h, fbW, fbH, alpha, ink);
                }
            }
        } else if (w.type == "player") {
            // Album-art-tinted gradient card (MacShell PlayerWidget)
            float r0 = cfg.darkMode ? 0.22f : 0.91f, g0 = cfg.darkMode ? 0.22f : 0.92f, b0 = cfg.darkMode ? 0.24f : 0.93f;
            float r1 = cfg.darkMode ? 0.14f : 0.84f, g1 = cfg.darkMode ? 0.15f : 0.85f, b1 = cfg.darkMode ? 0.16f : 0.86f;
            if (snap.mediaHasPlayer && snap.mediaArtHasTint) {
                float mul = cfg.darkMode ? 0.42f : 0.85f;
                r0 = std::clamp(snap.mediaArtTintR * mul + (cfg.darkMode ? 0.08f : 0.40f), 0.f, 1.f);
                g0 = std::clamp(snap.mediaArtTintG * mul + (cfg.darkMode ? 0.08f : 0.40f), 0.f, 1.f);
                b0 = std::clamp(snap.mediaArtTintB * mul + (cfg.darkMode ? 0.08f : 0.40f), 0.f, 1.f);
                r1 = r0 * 0.65f; g1 = g0 * 0.65f; b1 = b0 * 0.65f;
            }
            SGLTex card = g_texCache.getGradientCard(static_cast<int>(ww), static_cast<int>(wh), rad, r0, g0, b0, r1, g1, b1, 0.94f, 0.16f);
            if (card.id) g_glassEngine.drawTextureQuad(card.id, wx, wy, ww, wh, fbW, fbH, alpha);
            float ink = cfg.darkMode ? 0.0f : (snap.mediaArtHasTint ? 0.0f : 1.0f);

            float artS = (w.size == 0) ? 54.f * s : 62.f * s;
            SGLTex art = (!snap.mediaArtPath.empty()) ? g_texCache.getImageBox(snap.mediaArtPath, static_cast<int>(artS), static_cast<int>(artS), 12.f * s) : SGLTex{};
            if (art.id) {
                g_glassEngine.drawTextureQuad(art.id, wx + 16.f * s, wy + 16.f * s, artS, artS, fbW, fbH, alpha);
            } else {
                SGLTex artBg = g_texCache.getSolidPill(static_cast<int>(artS), static_cast<int>(artS), 12.f * s, 1, 1, 1, 0.14f);
                SGLTex note = g_texCache.getCCGlyph(10, static_cast<int>(24.f * s), 1, 1, 1, 0.80f);
                if (artBg.id) g_glassEngine.drawTextureQuad(artBg.id, wx + 16.f * s, wy + 16.f * s, artS, artS, fbW, fbH, alpha, ink);
                if (note.id) g_glassEngine.drawTextureQuad(note.id, wx + 16.f * s + (artS - 24.f * s) * 0.5f, wy + 16.f * s + (artS - 24.f * s) * 0.5f, 24.f * s, 24.f * s, fbW, fbH, alpha, ink);
            }

            // Interpolate live playback position
            float curPos = snap.mediaPositionSec;
            if (snap.mediaPlaying && snap.mediaPosSyncedAt != std::chrono::steady_clock::time_point{}) {
                curPos += std::chrono::duration<float>(std::chrono::steady_clock::now() - snap.mediaPosSyncedAt).count();
            }
            if (snap.mediaLengthSec > 0.f) curPos = std::clamp(curPos, 0.f, snap.mediaLengthSec);

            if (w.size == 0) {
                SGLTex playI = g_texCache.getCCGlyph(snap.mediaPlaying ? 23 : 22, static_cast<int>(20.f * s), 1, 1, 1, 0.96f);
                if (playI.id) {
                    g_glassEngine.drawTextureQuad(playI.id, wx + ww - 36.f * s, wy + 22.f * s, 20.f * s, 20.f * s, fbW, fbH, alpha, ink);
                    m_hits.push_back({wx + ww - 44.f * s, wy + 14.f * s, 36.f * s, 36.f * s, 0, "playerctl play-pause", w.id});
                }
                SGLTex t1 = g_texCache.getText(snap.mediaTitle, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false, static_cast<int>(ww - 32.f * s), 1);
                SGLTex t2 = g_texCache.getText(snap.mediaHasPlayer ? snap.mediaArtist : "Open a music app", "SF Pro Text 8", 1, 1, 1, 0.70f, false, static_cast<int>(ww - 32.f * s), 1);
                if (t1.id) g_glassEngine.drawTextureQuad(t1.id, wx + 16.f * s, wy + 86.f * s, (float)t1.w, (float)t1.h, fbW, fbH, alpha, ink);
                if (t2.id) g_glassEngine.drawTextureQuad(t2.id, wx + 16.f * s, wy + 106.f * s, (float)t2.w, (float)t2.h, fbW, fbH, alpha, ink);
            } else {
                // Lyrics toggle button (top-right)
                float lyrX = wx + ww - 40.f * s, lyrY = wy + 16.f * s;
                SGLTex lyrBg = g_texCache.getSolidPill(26, 26, 13.f, 1, 1, 1, m_lyricsOpen ? 0.28f : 0.12f);
                SGLTex lyrIco = g_texCache.getCCGlyph(17, static_cast<int>(14.f * s), 1, 1, 1, 0.94f);
                if (lyrBg.id) g_glassEngine.drawTextureQuad(lyrBg.id, lyrX, lyrY, 26.f * s, 26.f * s, fbW, fbH, alpha, ink);
                if (lyrIco.id) g_glassEngine.drawTextureQuad(lyrIco.id, lyrX + 6.f * s, lyrY + 6.f * s, 14.f * s, 14.f * s, fbW, fbH, alpha, ink);
                m_hits.push_back({lyrX - 4.f * s, lyrY - 4.f * s, 34.f * s, 34.f * s, 1, "", w.id});

                std::string sub = snap.mediaHasPlayer
                    ? (snap.mediaArtist + (snap.mediaAlbum.empty() ? "" : (" — " + snap.mediaAlbum)))
                    : "Open a music app";
                float tx = wx + 16.f * s + artS + 14.f * s;
                float twMax = std::max(40.f, ww - (tx - wx) - 48.f * s);
                SGLTex t1 = g_texCache.getText(snap.mediaTitle, "SF Pro Text Bold 11", 1, 1, 1, 0.98f, false, static_cast<int>(twMax), 1);
                SGLTex t2 = g_texCache.getText(sub, "SF Pro Text 9", 1, 1, 1, 0.72f, false, static_cast<int>(twMax), 1);
                if (t1.id) g_glassEngine.drawTextureQuad(t1.id, tx, wy + 24.f * s, (float)t1.w, (float)t1.h, fbW, fbH, alpha, ink);
                if (t2.id) g_glassEngine.drawTextureQuad(t2.id, tx, wy + 46.f * s, (float)t2.w, (float)t2.h, fbW, fbH, alpha, ink);

                // Synced Lyrics overlay when toggled (or in Large mode)
                if ((m_lyricsOpen || w.size == 2) && snap.mediaHasPlayer) {
                    float lyTop = wy + 86.f * s;
                    float lyH = (w.size == 2) ? (wh - 160.f * s) : 34.f * s;
                    if (snap.mediaLyricsState == "loading") {
                        SGLTex lt = g_texCache.getText("Loading lyrics…", "SF Pro Text 9", 1, 1, 1, 0.60f, false);
                        if (lt.id) g_glassEngine.drawTextureQuad(lt.id, wx + 16.f * s, lyTop, (float)lt.w, (float)lt.h, fbW, fbH, alpha, ink);
                    } else if (snap.mediaLyrics.empty()) {
                        if (m_lyricsOpen) {
                            SGLTex lt = g_texCache.getText("No lyrics found", "SF Pro Text 9", 1, 1, 1, 0.55f, false);
                            if (lt.id) g_glassEngine.drawTextureQuad(lt.id, wx + 16.f * s, lyTop, (float)lt.w, (float)lt.h, fbW, fbH, alpha, ink);
                        }
                    } else {
                        int activeIdx = 0;
                        if (snap.mediaLyricsSynced) {
                            for (int i = 0; i < static_cast<int>(snap.mediaLyrics.size()); ++i) {
                                if (snap.mediaLyrics[i].timeSec <= curPos + 0.25f) activeIdx = i;
                                else break;
                            }
                        }
                        int maxLines = (w.size == 2) ? 6 : 2;
                        int startIdx = std::max(0, activeIdx - (maxLines / 2));
                        for (int i = 0; i < maxLines && startIdx + i < static_cast<int>(snap.mediaLyrics.size()); ++i) {
                            int idx = startIdx + i;
                            bool isAct = (idx == activeIdx);
                            SGLTex lt = g_texCache.getText(snap.mediaLyrics[idx].text, isAct ? "SF Pro Text Bold 10" : "SF Pro Text 9", 1, 1, 1, isAct ? 0.98f : 0.48f, false, static_cast<int>(ww - 32.f * s), 1);
                            if (lt.id) g_glassEngine.drawTextureQuad(lt.id, wx + 16.f * s, lyTop + i * 20.f * s, (float)lt.w, (float)lt.h, fbW, fbH, alpha, ink);
                            if (lyTop + (i + 1) * 20.f * s > lyTop + lyH) break;
                        }
                    }
                }

                // Progress / Seek bar
                float barY = wy + wh - 66.f * s;
                float barX = wx + 16.f * s;
                float barW = ww - 32.f * s;
                float frac = (snap.mediaLengthSec > 0.5f) ? std::clamp(curPos / snap.mediaLengthSec, 0.f, 1.f) : 0.f;
                SGLTex pBg = g_texCache.getSolidPill(static_cast<int>(barW), 4, 2.f, 1, 1, 1, 0.20f);
                SGLTex pFg = g_texCache.getSolidPill(64, 4, 2.f, 1, 1, 1, 0.92f);
                if (pBg.id) g_glassEngine.drawTextureQuad(pBg.id, barX, barY, barW, 4.f * s, fbW, fbH, alpha, ink);
                if (pFg.id && frac > 0.005f) g_glassEngine.drawTextureQuad(pFg.id, barX, barY, std::max(4.f * s, barW * frac), 4.f * s, fbW, fbH, alpha, ink);
                if (snap.mediaLengthSec > 0.5f) {
                    m_seekX = barX; m_seekW = barW; m_seekLen = snap.mediaLengthSec;
                    m_hits.push_back({barX, barY - 8.f * s, barW, 20.f * s, 2, "", w.id});
                    SGLTex elT = g_texCache.getText(fmtSec(curPos), "SF Pro Text 7", 1, 1, 1, 0.65f, false);
                    SGLTex rmT = g_texCache.getText("-" + fmtSec(std::max(0.f, snap.mediaLengthSec - curPos)), "SF Pro Text 7", 1, 1, 1, 0.65f, false);
                    if (elT.id) g_glassEngine.drawTextureQuad(elT.id, barX, barY + 7.f * s, (float)elT.w, (float)elT.h, fbW, fbH, alpha, ink);
                    if (rmT.id) g_glassEngine.drawTextureQuad(rmT.id, barX + barW - rmT.w, barY + 7.f * s, (float)rmT.w, (float)rmT.h, fbW, fbH, alpha, ink);
                }

                // 5-button transport: Shuffle | Prev | Play/Pause | Next | Repeat
                float tyBtn = wy + wh - 36.f * s;
                float cx = wx + ww * 0.5f;
                SGLTex shufI = g_texCache.getCCGlyph(18, static_cast<int>(15.f * s), snap.mediaShuffle ? acc[0] : 1.f, snap.mediaShuffle ? acc[1] : 1.f, snap.mediaShuffle ? acc[2] : 1.f, snap.mediaShuffle ? 1.f : 0.62f);
                SGLTex prevI = g_texCache.getCCGlyph(21, static_cast<int>(18.f * s), 1, 1, 1, 0.94f);
                SGLTex playI = g_texCache.getCCGlyph(snap.mediaPlaying ? 23 : 22, static_cast<int>(22.f * s), 1, 1, 1, 0.98f);
                SGLTex nextI = g_texCache.getCCGlyph(24, static_cast<int>(18.f * s), 1, 1, 1, 0.94f);
                SGLTex repI = g_texCache.getCCGlyph(snap.mediaLoop == 1 ? 20 : 19, static_cast<int>(15.f * s), snap.mediaLoop > 0 ? acc[0] : 1.f, snap.mediaLoop > 0 ? acc[1] : 1.f, snap.mediaLoop > 0 ? acc[2] : 1.f, snap.mediaLoop > 0 ? 1.f : 0.62f);
                std::string nextLoop = (snap.mediaLoop == 0) ? "Playlist" : (snap.mediaLoop == 2 ? "Track" : "None");

                if (shufI.id) { g_glassEngine.drawTextureQuad(shufI.id, wx + 22.f * s, tyBtn, 15.f * s, 15.f * s, fbW, fbH, alpha, snap.mediaShuffle ? 0.0f : ink); m_hits.push_back({wx + 14.f * s, tyBtn - 6.f * s, 30.f * s, 28.f * s, 0, "playerctl shuffle Toggle", w.id}); }
                if (prevI.id) { g_glassEngine.drawTextureQuad(prevI.id, cx - 64.f * s, tyBtn - 1.f * s, 18.f * s, 18.f * s, fbW, fbH, alpha, ink); m_hits.push_back({cx - 72.f * s, tyBtn - 6.f * s, 32.f * s, 28.f * s, 0, "playerctl previous", w.id}); }
                if (playI.id) { g_glassEngine.drawTextureQuad(playI.id, cx - 11.f * s, tyBtn - 3.f * s, 22.f * s, 22.f * s, fbW, fbH, alpha, ink); m_hits.push_back({cx - 18.f * s, tyBtn - 8.f * s, 36.f * s, 32.f * s, 0, "playerctl play-pause", w.id}); }
                if (nextI.id) { g_glassEngine.drawTextureQuad(nextI.id, cx + 46.f * s, tyBtn - 1.f * s, 18.f * s, 18.f * s, fbW, fbH, alpha, ink); m_hits.push_back({cx + 38.f * s, tyBtn - 6.f * s, 32.f * s, 28.f * s, 0, "playerctl next", w.id}); }
                if (repI.id) { g_glassEngine.drawTextureQuad(repI.id, wx + ww - 37.f * s, tyBtn, 15.f * s, 15.f * s, fbW, fbH, alpha, snap.mediaLoop > 0 ? 0.0f : ink); m_hits.push_back({wx + ww - 44.f * s, tyBtn - 6.f * s, 30.f * s, 28.f * s, 0, "playerctl loop " + nextLoop, w.id}); }
            }
        } else if (w.type == "system") {
            drawGlass(wx, wy, ww, wh);
            float ink = g_glassEngine.adaptiveInk("wid_" + w.id, wx, wy, ww, wh, fbW, fbH, wTint, cfg.glassTint);
            SGLTex hdr = g_texCache.getText("System", "SF Pro Text Bold 11", 1, 1, 1, 0.96f, false);
            if (hdr.id) g_glassEngine.drawTextureQuad(hdr.id, wx + 18.f * s, wy + 14.f * s, (float)hdr.w, (float)hdr.h, fbW, fbH, alpha, ink);
            float barW = ww - 36.f * s;
            SGLTex barBg = g_texCache.getSolidPill(static_cast<int>(barW), 6, 3.f, 0, 0, 0, 0.35f);
            SGLTex barFg = g_texCache.getSolidPill(64, 6, 3.f, acc[0], acc[1], acc[2], 0.95f);
            SGLTex cpuLbl = g_texCache.getText("CPU  " + std::to_string(snap.cpuPct) + "%", "SF Pro Text 9", 1, 1, 1, 0.85f, false);
            if (cpuLbl.id) g_glassEngine.drawTextureQuad(cpuLbl.id, wx + 18.f * s, wy + 44.f * s, (float)cpuLbl.w, (float)cpuLbl.h, fbW, fbH, alpha, ink);
            if (barBg.id) g_glassEngine.drawTextureQuad(barBg.id, wx + 18.f * s, wy + 64.f * s, barW, 6.f * s, fbW, fbH, alpha);
            if (barFg.id) g_glassEngine.drawTextureQuad(barFg.id, wx + 18.f * s, wy + 64.f * s, std::max(6.f * s, barW * snap.cpuPct / 100.f), 6.f * s, fbW, fbH, alpha);
            char ramBuf[48];
            std::snprintf(ramBuf, sizeof(ramBuf), "RAM  %.1f / %.0f GB", snap.ramUsedGb, snap.ramTotalGb);
            SGLTex ramLbl = g_texCache.getText(ramBuf, "SF Pro Text 9", 1, 1, 1, 0.85f, false);
            if (ramLbl.id) g_glassEngine.drawTextureQuad(ramLbl.id, wx + 18.f * s, wy + 86.f * s, (float)ramLbl.w, (float)ramLbl.h, fbW, fbH, alpha, ink);
            if (barBg.id) g_glassEngine.drawTextureQuad(barBg.id, wx + 18.f * s, wy + 106.f * s, barW, 6.f * s, fbW, fbH, alpha);
            if (barFg.id) g_glassEngine.drawTextureQuad(barFg.id, wx + 18.f * s, wy + 106.f * s, std::max(6.f * s, barW * snap.ramPct / 100.f), 6.f * s, fbW, fbH, alpha);
        } else if (w.type == "image") {
            drawGlass(wx, wy, ww, wh);
            SGLTex img = (!w.extra.empty()) ? g_texCache.getImageBox(w.extra, static_cast<int>(ww), static_cast<int>(wh), rad) : SGLTex{};
            if (img.id) {
                g_glassEngine.drawTextureQuad(img.id, wx, wy, ww, wh, fbW, fbH, alpha);
            } else {
                SGLTex noImg = g_texCache.getText("No Image", "SF Pro Text 10", 1, 1, 1, 0.65f, false);
                if (noImg.id) g_glassEngine.drawTextureQuad(noImg.id, wx + (ww - noImg.w) * 0.5f, wy + (wh - noImg.h) * 0.5f, (float)noImg.w, (float)noImg.h, fbW, fbH, alpha);
            }
        }

        if (m_editMode) {
            SGLTex delBg = g_texCache.getSolidPill(24, 24, 12.f, 0.92f, 0.92f, 0.96f, 0.95f);
            SGLTex delIco = g_texCache.getCCGlyph(27, static_cast<int>(14.f * scale), 0.15f, 0.20f, 0.28f, 1.f);
            if (delBg.id) g_glassEngine.drawTextureQuad(delBg.id, wx - 6.f * scale, wy - 6.f * scale, 24.f * scale, 24.f * scale, fbW, fbH, alpha);
            if (delIco.id) g_glassEngine.drawTextureQuad(delIco.id, wx - 1.f * scale, wy - 1.f * scale, 14.f * scale, 14.f * scale, fbW, fbH, alpha);
            m_hits.push_back({wx - 8.f * scale, wy - 8.f * scale, 28.f * scale, 28.f * scale, 3, "", w.id});

            const char* szLbl = (w.size == 0) ? "S" : (w.size == 1 ? "M" : "L");
            SGLTex szBg = g_texCache.getSolidPill(24, 24, 12.f, acc[0], acc[1], acc[2], 0.95f);
            SGLTex szT = g_texCache.getText(szLbl, "SF Pro Text Bold 9", 1, 1, 1, 1.f, false);
            if (szBg.id) g_glassEngine.drawTextureQuad(szBg.id, wx + ww - 20.f * scale, wy + wh - 20.f * scale, 24.f * scale, 24.f * scale, fbW, fbH, alpha);
            if (szT.id) g_glassEngine.drawTextureQuad(szT.id, wx + ww - 20.f * scale + (24.f * scale - szT.w) * 0.5f, wy + wh - 20.f * scale + (24.f * scale - szT.h) * 0.5f, (float)szT.w, (float)szT.h, fbW, fbH, alpha);
            m_hits.push_back({wx + ww - 22.f * scale, wy + wh - 22.f * scale, 28.f * scale, 28.f * scale, 4, "", w.id});

            m_hits.push_back({wx, wy, ww, wh, 5, "", w.id});
        }
    }
}

bool CDesktopWidgets::onMouseMove(float mx, float my) {
    if (m_seeking && m_seekLen > 0.5f) {
        float t = std::clamp((mx - m_seekX) / std::max(1.f, m_seekW), 0.f, 1.f);
        CSystemState::spawnDetached("playerctl position " + std::to_string(t * m_seekLen));
        return true;
    }
    if (!m_dragId.empty()) {
        m_dragCurX = mx - m_dragOffX;
        m_dragCurY = my - m_dragOffY;
        return true;
    }
    return false;
}

bool CDesktopWidgets::onMouseButton(float mx, float my, bool pressed) {
    if (!pressed) {
        if (m_seeking) { m_seeking = false; return true; }
        if (!m_dragId.empty()) {
            const float ox = 28.0f * m_lastScale;
            const float oy = 48.0f * m_lastScale;
            const float step = std::max(1.f, m_lastUnit + m_lastGap);
            for (auto& w : m_widgets) {
                if (w.id == m_dragId) {
                    w.gx = std::max(0.0f, std::round((m_dragCurX - ox) / step));
                    w.gy = std::max(0.0f, std::round((m_dragCurY - oy) / step));
                    save();
                    break;
                }
            }
            m_dragId.clear();
            return true;
        }
        return false;
    }

    for (const auto& h : m_hits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            if (h.kind == 0) {
                CSystemState::spawnDetached(h.cmd);
                return true;
            } else if (h.kind == 1) {
                m_lyricsOpen = !m_lyricsOpen;
                return true;
            } else if (h.kind == 2 && m_seekLen > 0.5f) {
                m_seeking = true;
                float t = std::clamp((mx - m_seekX) / std::max(1.f, m_seekW), 0.f, 1.f);
                CSystemState::spawnDetached("playerctl position " + std::to_string(t * m_seekLen));
                return true;
            } else if (h.kind == 3) {
                removeWidget(h.widgetId);
                return true;
            } else if (h.kind == 4) {
                for (auto& w : m_widgets) {
                    if (w.id == h.widgetId) {
                        w.size = (w.size + 1) % 3;
                        save();
                        break;
                    }
                }
                return true;
            } else if (h.kind == 5) {
                m_dragId = h.widgetId;
                m_dragOffX = mx - h.x;
                m_dragOffY = my - h.y;
                m_dragCurX = h.x;
                m_dragCurY = h.y;
                return true;
            }
        }
    }
    return false;
}
