#include "CaptureOverlay.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <png.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

bool writePngRgba(const std::string& path, const uint8_t* rgba, int w, int h) {
    const std::string tmpPath = path + ".part";
    FILE* fp = std::fopen(tmpPath.c_str(), "wb");
    if (!fp) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) { std::fclose(fp); std::remove(tmpPath.c_str()); return false; }
    png_infop info = png_create_info_struct(png);
    if (!info || setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, info ? &info : nullptr);
        std::fclose(fp);
        std::remove(tmpPath.c_str());
        return false;
    }
    png_init_io(png, fp);
    png_set_IHDR(png, info, static_cast<png_uint_32>(w), static_cast<png_uint_32>(h),
                 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_compression_level(png, 1);
    png_write_info(png, info);
    std::vector<png_bytep> rows(static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        rows[y] = const_cast<png_bytep>(rgba + static_cast<size_t>(y) * w * 4);
    }
    png_write_image(png, rows.data());
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    if (std::rename(tmpPath.c_str(), path.c_str()) != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
    return true;
}

void rgbToHsl(int r, int g, int b, int& hOut, int& sOut, int& lOut) {
    float rn = r / 255.f, gn = g / 255.f, bn = b / 255.f;
    float mx = std::max({rn, gn, bn}), mn = std::min({rn, gn, bn});
    float l = (mx + mn) * 0.5f, h = 0.f, s = 0.f;
    if (mx != mn) {
        float d = mx - mn;
        s = l > 0.5f ? d / (2.f - mx - mn) : d / (mx + mn);
        if (mx == rn) h = (gn - bn) / d + (gn < bn ? 6.f : 0.f);
        else if (mx == gn) h = (bn - rn) / d + 2.f;
        else h = (rn - gn) / d + 4.f;
        h *= 60.f;
    }
    hOut = static_cast<int>(std::round(h));
    sOut = static_cast<int>(std::round(s * 100.f));
    lOut = static_cast<int>(std::round(l * 100.f));
}
} // namespace

void CCaptureOverlay::loadPrefs() {
    const std::string cdir = CSystemState::homeDir() + "/.cache/goldengate/screenshot";
    const std::string sdir = CSystemState::homeDir() + "/.local/state/goldengate/screenshot";
    std::error_code ec;
    std::filesystem::create_directories(cdir, ec);
    std::filesystem::create_directories(sdir, ec);

    {
        std::ifstream f(sdir + "/audio_prefs");
        std::string line;
        if (std::getline(f, line) && !line.empty()) {
            std::istringstream ss(line);
            std::string tok;
            std::vector<std::string> p;
            while (std::getline(ss, tok, ',')) p.push_back(tok);
            try {
                if (p.size() >= 1 && !p[0].empty()) m_deskVol = std::clamp(std::stof(p[0]), 0.f, 1.f);
                if (p.size() >= 2) m_deskMute = (p[1] == "true");
                if (p.size() >= 3 && !p[2].empty()) m_micVol = std::clamp(std::stof(p[2]), 0.f, 1.f);
                if (p.size() >= 4) m_micMute = (p[3] == "true");
                if (p.size() >= 5) m_micDevice = p[4];
            } catch (...) {}
        }
    }
    {
        std::ifstream f(cdir + "/video_backend");
        std::string v;
        if (std::getline(f, v) && (v == "gpu-screen-recorder" || v == "wf-recorder" || v == "recordly")) {
            m_videoBackend = v;
        }
    }
    {
        std::ifstream f(cdir + "/color_format");
        int cf = 0;
        if (f >> cf && cf >= 0 && cf <= 2) m_colorFormat = cf;
    }
    {
        std::ifstream f(cdir + (m_isVideoMode ? "/geometry_video" : "/geometry"));
        std::string g;
        if (std::getline(f, g) && !g.empty()) {
            float x = 0, y = 0, w = 0, h = 0;
            if (std::sscanf(g.c_str(), "%f,%f,%f,%f", &x, &y, &w, &h) == 4 && w > 10.f && h > 10.f) {
                m_startX = x; m_startY = y; m_endX = x + w; m_endY = y + h;
                m_hasSelection = true;
            }
        }
    }
}

void CCaptureOverlay::savePrefs() const {
    const std::string cdir = CSystemState::homeDir() + "/.cache/goldengate/screenshot";
    const std::string sdir = CSystemState::homeDir() + "/.local/state/goldengate/screenshot";
    std::error_code ec;
    std::filesystem::create_directories(cdir, ec);
    std::filesystem::create_directories(sdir, ec);
    {
        std::ofstream f(sdir + "/audio_prefs");
        if (f.is_open()) f << m_deskVol << "," << (m_deskMute ? "true" : "false") << "," << m_micVol << "," << (m_micMute ? "true" : "false") << "," << m_micDevice << "\n";
    }
    {
        std::ofstream f(cdir + "/video_backend");
        if (f.is_open()) f << m_videoBackend << "\n";
    }
    {
        std::ofstream f(cdir + "/color_format");
        if (f.is_open()) f << m_colorFormat << "\n";
    }
}

void CCaptureOverlay::saveGeometry() const {
    if (!m_hasSelection) return;
    if (m_isVideoMode && m_videoBackend != "wf-recorder") return;
    const std::string cdir = CSystemState::homeDir() + "/.cache/goldengate/screenshot";
    std::ofstream f(cdir + (m_isVideoMode ? "/geometry_video" : "/geometry"));
    if (f.is_open()) {
        float sx = std::min(m_startX, m_endX), sy = std::min(m_startY, m_endY);
        float sw = std::abs(m_endX - m_startX), sh = std::abs(m_endY - m_startY);
        f << static_cast<int>(sx) << "," << static_cast<int>(sy) << "," << static_cast<int>(sw) << "," << static_cast<int>(sh) << "\n";
    }
}

void CCaptureOverlay::open(ECaptureStartMode mode, int fbW, int fbH, float scale, const std::string& monName) {
    m_fbW = fbW; m_fbH = fbH; m_scale = scale; m_monName = monName;
    m_isVideoMode = (mode == ECaptureStartMode::Video);
    m_isEditMode = (mode == ECaptureStartMode::PhotoEdit);
    m_isColorPicker = (mode == ECaptureStartMode::ColorPicker);
    m_standalonePicker = m_isColorPicker;
    m_isMaximized = false;
    m_isSelecting = false;
    m_hasSelection = false;
    m_showBackendMenu = false;
    m_showMicMenu = false;
    m_showDeskSlider = false;
    m_showMicSlider = false;
    m_dragAudioSlider = 0;
    m_scanningQr = false;
    m_showQrPopup = false;
    m_qrItems.clear();
    m_copiedFlashT = 0.0f;
    m_curX = fbW * 0.5f;
    m_curY = fbH * 0.5f;

    loadPrefs();
    if (m_isVideoMode && m_videoBackend != "wf-recorder") {
        m_startX = 0; m_startY = 0; m_endX = static_cast<float>(fbW); m_endY = static_cast<float>(fbH);
        m_hasSelection = true;
    }

    m_pendingFreeze = !m_isVideoMode;
    m_pendingColorPixels = false;
    m_pendingCrop = {};
    std::vector<uint8_t>().swap(m_frozenRgba);
    m_freezeSaved.store(false);
    m_open = true;
}

void CCaptureOverlay::close() {
    m_open = false;
    m_pendingFreeze = false;
    m_pendingColorPixels = false;
    m_isSelecting = false;
    m_isColorPicker = false;
    m_showBackendMenu = false;
    m_showMicMenu = false;
    m_scanningQr = false;
    m_showQrPopup = false;
    std::vector<uint8_t>().swap(m_frozenRgba);
}

void CCaptureOverlay::onFreezeCaptured(GLuint frozenTex, int fbW, int fbH) {
    m_pendingFreeze = false;
    m_frozenTex = frozenTex;
    m_fbW = fbW;
    m_fbH = fbH;
    if (m_isColorPicker && frozenTex != 0) {
        m_pendingColorPixels = true;
    }
}

void CCaptureOverlay::onColorPixelsCaptured(std::vector<uint8_t>&& rgba) {
    m_pendingColorPixels = false;
    m_frozenRgba = std::move(rgba);
}

void CCaptureOverlay::processPendingCrop(CLiquidGlassEngine& engine) {
    if (!m_pendingCrop.active) return;
    SPendingCrop job = std::move(m_pendingCrop);
    m_pendingCrop = {};

    std::vector<uint8_t> rgba;
    if (engine.readFrozenRegion(job.x, job.y, job.w, job.h, rgba)) {
        static std::atomic<uint64_t> s_seq{0};
        uint64_t seq = s_seq.fetch_add(1, std::memory_order_relaxed);
        const std::string runDir = CSystemState::homeDir() + "/.cache/goldengate/screenshot";
        std::error_code ec;
        std::filesystem::create_directories(runDir, ec);
        const std::string readyPath = runDir + "/crop_" + std::to_string(getpid()) + "_" + std::to_string(seq) + ".png";
        const std::string binPath = CSystemState::homeDir() + "/.local/bin/goldengate-capture";

        auto copyPtr = std::make_shared<std::vector<uint8_t>>(std::move(rgba));
        std::thread([copyPtr, readyPath, binPath, job]() {
            if (!writePngRgba(readyPath, copyPtr->data(), job.w, job.h)) return;
            std::string cmd = binPath + " --ready-img '" + readyPath + "'";
            if (job.kind == 1) cmd += " --edit";
            else if (job.kind == 2) cmd += " --scan-qr --out '" + job.qrOutPath + "'";
            else if (job.kind == 3) cmd += " --ocr";
            CSystemState::spawnDetached(cmd);
        }).detach();
        return;
    }

    // Fallback if frozen framebuffer is unavailable
    std::string geom = std::to_string(job.x) + "," + std::to_string(job.y) + " " + std::to_string(job.w) + "x" + std::to_string(job.h);
    std::string cmd = CSystemState::homeDir() + "/.local/bin/goldengate-capture --geometry '" + geom + "'";
    if (job.kind == 1) cmd += " --edit";
    else if (job.kind == 2) cmd += " --scan-qr --out '" + job.qrOutPath + "'";
    else if (job.kind == 3) cmd += " --ocr";
    CSystemState::spawnDetached(cmd);
}

void CCaptureOverlay::tick(float dt) {
    float prev = m_animT;
    if (m_open) m_animT = std::min(1.0f, m_animT + dt / 0.16f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.12f);

    bool anim = (std::abs(m_animT - prev) > 0.0005f);
    if (m_copiedFlashT > 0.0f) {
        m_copiedFlashT = std::max(0.0f, m_copiedFlashT - dt);
        anim = true;
    }
    if (m_scanningQr) {
        m_qrPollTimer += dt;
        if (m_qrPollTimer >= 0.15f) {
            m_qrPollTimer = 0.0f;
            pollQrResult();
        }
        anim = true;
    }
    m_animating = anim;
}

void CCaptureOverlay::pollQrResult() {
    if (m_qrResultPath.empty()) return;
    std::ifstream f(m_qrResultPath);
    if (!f.is_open()) return;
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (content.empty()) return;
    m_scanningQr = false;
    std::error_code ec;
    std::filesystem::remove(m_qrResultPath, ec);
    m_qrItems.clear();

    float selX = std::min(m_startX, m_endX), selY = std::min(m_startY, m_endY);
    std::istringstream ss(content);
    std::string line;
    while (std::getline(ss, line)) {
        auto sep = line.find("|||");
        if (sep == std::string::npos) continue;
        std::string coords = line.substr(0, sep);
        std::string txt = line.substr(sep + 3);
        float qx = 0, qy = 0, qw = 0, qh = 0;
        if (std::sscanf(coords.c_str(), "%f,%f,%f,%f", &qx, &qy, &qw, &qh) == 4) {
            bool ok = (txt != "NOT_FOUND" && txt.rfind("ERROR:", 0) != 0);
            if (ok && txt.rfind("QR-Code:", 0) == 0) txt = txt.substr(8);
            if (txt == "NOT_FOUND") txt = "No QR code found";
            m_qrItems.push_back({selX + qx, selY + qy, qw, qh, txt, ok});
        }
    }
    if (m_qrItems.empty()) m_qrItems.push_back({selX, selY, 0, 0, "No QR code found", false});
    m_showQrPopup = true;
}

void CCaptureOverlay::draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale) {
    m_hits.clear();
    if (m_animT <= 0.005f) return;
    const float ease = easeOutCubic(m_animT);

    // 1. Frozen backdrop (Photo/ColorPicker mode)
    if (!m_isVideoMode && m_frozenTex) {
        g_glassEngine.drawTextureQuadUV(m_frozenTex, 0.f, 0.f, static_cast<float>(fbW), static_cast<float>(fbH), 0.f, 0.f, 1.f, 1.f, fbW, fbH, ease);
    }

    // 2. Color Picker Mode
    if (m_isColorPicker) {
        int px = std::clamp(static_cast<int>(m_curX), 0, std::max(0, fbW - 1));
        int py = std::clamp(static_cast<int>(m_curY), 0, std::max(0, fbH - 1));
        int r = 0, g = 0, b = 0;
        if (m_frozenRgba.size() >= static_cast<size_t>(fbW) * fbH * 4) {
            size_t idx = (static_cast<size_t>(py) * fbW + px) * 4;
            r = m_frozenRgba[idx + 0]; g = m_frozenRgba[idx + 1]; b = m_frozenRgba[idx + 2];
        }
        int h = 0, s = 0, l = 0;
        rgbToHsl(r, g, b, h, s, l);
        char hexBuf[16], rgbBuf[32], hslBuf[32];
        std::snprintf(hexBuf, sizeof(hexBuf), "#%02X%02X%02X", r, g, b);
        std::snprintf(rgbBuf, sizeof(rgbBuf), "rgb(%d, %d, %d)", r, g, b);
        std::snprintf(hslBuf, sizeof(hslBuf), "hsl(%d, %d%%, %d%%)", h, s, l);
        const char* primary = (m_colorFormat == 1) ? rgbBuf : ((m_colorFormat == 2) ? hslBuf : hexBuf);
        const char* secondary = (m_colorFormat == 0) ? rgbBuf : hexBuf;

        // 11x11 Zoomed Pixel Loupe
        const float loupeS = 134.f * scale;
        const float lx = m_curX - loupeS * 0.5f;
        const float ly = m_curY - loupeS * 0.5f;
        SGLTex ring = g_texCache.getSolidPill(static_cast<int>(loupeS), static_cast<int>(loupeS), loupeS * 0.5f,
            r / 255.f, g / 255.f, b / 255.f, 0.96f, 0.55f);
        if (ring.id) g_glassEngine.drawTextureQuad(ring.id, lx, ly, loupeS, loupeS, fbW, fbH, ease);

        const float innerS = loupeS - 8.f * scale;
        const float ix = m_curX - innerS * 0.5f, iy = m_curY - innerS * 0.5f;
        if (m_frozenTex && fbW > 0 && fbH > 0) {
            float half = 5.5f;
            float u0 = std::clamp((px - half) / fbW, 0.f, 1.f), u1 = std::clamp((px + half) / fbW, 0.f, 1.f);
            float v0 = std::clamp((py - half) / fbH, 0.f, 1.f), v1 = std::clamp((py + half) / fbH, 0.f, 1.f);
            g_glassEngine.drawTextureQuadUV(m_frozenTex, ix, iy, innerS, innerS, u0, v0, u1, v1, fbW, fbH, ease);
        }
        // Center pixel crosshair box
        float cell = innerS / 11.f;
        float cx0 = m_curX - cell * 0.5f, cy0 = m_curY - cell * 0.5f;
        g_glassEngine.drawSolidRect(cx0, cy0, cell, 1.5f, 1, 1, 1, 0.95f * ease, fbW, fbH);
        g_glassEngine.drawSolidRect(cx0, cy0 + cell - 1.5f, cell, 1.5f, 1, 1, 1, 0.95f * ease, fbW, fbH);
        g_glassEngine.drawSolidRect(cx0, cy0, 1.5f, cell, 1, 1, 1, 0.95f * ease, fbW, fbH);
        g_glassEngine.drawSolidRect(cx0 + cell - 1.5f, cy0, 1.5f, cell, 1, 1, 1, 0.95f * ease, fbW, fbH);

        // Readout Pill
        const float pw = 196.f * scale, ph = 82.f * scale;
        const float rx = std::clamp(m_curX - pw * 0.5f, 12.f * scale, fbW - pw - 12.f * scale);
        const bool fitsBelow = (m_curY + loupeS * 0.5f + 12.f * scale + ph + 12.f * scale) <= fbH;
        const float ry = fitsBelow ? (m_curY + loupeS * 0.5f + 12.f * scale) : std::max(12.f * scale, m_curY - loupeS * 0.5f - 12.f * scale - ph);

        SGlassParams gp;
        gp.x = rx; gp.y = ry; gp.w = pw; gp.h = ph;
        gp.radii = {16.f * scale, 16.f * scale, 16.f * scale, 16.f * scale};
        gp.tintColor = cfg.tintRgb(); gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale;
        gp.thickness = cfg.glassThickness * scale; gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion;
        gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim; gp.saturation = cfg.glassSaturation;
        gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = ease;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
        const float cpInk = g_glassEngine.adaptiveInk("cap_picker", rx, ry, pw, ph, fbW, fbH, gp.tintColor, cfg.glassTint);

        SGLTex sw = g_texCache.getSolidPill(26, 26, 7.f, m_copiedFlashT > 0.f ? 0.22f : r / 255.f, m_copiedFlashT > 0.f ? 0.78f : g / 255.f, m_copiedFlashT > 0.f ? 0.42f : b / 255.f, 1.f, 0.3f);
        if (sw.id) g_glassEngine.drawTextureQuad(sw.id, rx + 10.f * scale, ry + 10.f * scale, 26.f * scale, 26.f * scale, fbW, fbH, ease);
        SGLTex pTxt = g_texCache.getText(m_copiedFlashT > 0.f ? ("Copied " + m_copiedLabel) : primary, "SF Pro Text Bold 10", 1, 1, 1, 0.96f, false, static_cast<int>(pw - 54.f * scale), 1);
        SGLTex sTxt = g_texCache.getText(std::string(secondary) + " · " + std::to_string(px) + "," + std::to_string(py), "SF Pro Text 8", 1, 1, 1, 0.68f, false, static_cast<int>(pw - 54.f * scale), 1);
        if (pTxt.id) g_glassEngine.drawTextureQuad(pTxt.id, rx + 44.f * scale, ry + 9.f * scale, (float)pTxt.w, (float)pTxt.h, fbW, fbH, ease, cpInk);
        if (sTxt.id) g_glassEngine.drawTextureQuad(sTxt.id, rx + 44.f * scale, ry + 26.f * scale, (float)sTxt.w, (float)sTxt.h, fbW, fbH, ease, cpInk);

        const char* fmts[3] = {"HEX", "RGB", "HSL"};
        const float fw = (pw - 20.f * scale) / 3.f;
        for (int i = 0; i < 3; ++i) {
            float fx = rx + 10.f * scale + i * fw, fy = ry + 46.f * scale;
            if (m_colorFormat == i) {
                SGLTex fb = g_texCache.getSolidPill(static_cast<int>(fw), static_cast<int>(24.f * scale), 7.f * scale, 0.04f, 0.52f, 1.f, 0.92f);
                if (fb.id) g_glassEngine.drawTextureQuad(fb.id, fx, fy, fw, 24.f * scale, fbW, fbH, ease);
            }
            SGLTex ft = g_texCache.getText(fmts[i], "SF Pro Text Bold 8", 1, 1, 1, m_colorFormat == i ? 1.f : 0.72f, false);
            if (ft.id) g_glassEngine.drawTextureQuad(ft.id, fx + (fw - ft.w) * 0.5f, fy + (24.f * scale - ft.h) * 0.5f, (float)ft.w, (float)ft.h, fbW, fbH, ease, m_colorFormat == i ? 0.0f : cpInk);
            m_hits.push_back({fx, fy, fw, 24.f * scale, 20, i});
        }
        return;
    }

    // 3. Dim Overlay & Selection Frame
    const float selX = std::min(m_startX, m_endX), selY = std::min(m_startY, m_endY);
    const float selW = std::abs(m_endX - m_startX), selH = std::abs(m_endY - m_startY);
    const float dimA = 0.68f * ease;

    if (!m_isSelecting && !m_hasSelection) {
        g_glassEngine.drawSolidRect(0.f, 0.f, static_cast<float>(fbW), static_cast<float>(fbH), 0.f, 0.f, 0.f, dimA, fbW, fbH);
        const char* hint = m_isVideoMode ? "Select a region or press Return to record" : "Drag to select region · Esc to cancel";
        SGLTex hTxt = g_texCache.getText(hint, "SF Pro Display Semibold 18", 1, 1, 1, 0.90f, true);
        if (hTxt.id) g_glassEngine.drawTextureQuad(hTxt.id, (fbW - hTxt.w) * 0.5f, (fbH - hTxt.h) * 0.5f, (float)hTxt.w, (float)hTxt.h, fbW, fbH, ease);
        return;
    }

    // 4 dim rects around selection
    g_glassEngine.drawSolidRect(0.f, 0.f, static_cast<float>(fbW), selY, 0.f, 0.f, 0.f, dimA, fbW, fbH);
    g_glassEngine.drawSolidRect(0.f, selY + selH, static_cast<float>(fbW), fbH - (selY + selH), 0.f, 0.f, 0.f, dimA, fbW, fbH);
    g_glassEngine.drawSolidRect(0.f, selY, selX, selH, 0.f, 0.f, 0.f, dimA, fbW, fbH);
    g_glassEngine.drawSolidRect(selX + selW, selY, fbW - (selX + selW), selH, 0.f, 0.f, 0.f, dimA, fbW, fbH);

    // 2px Selection Border
    const float br = m_showQrPopup ? 0.22f : (m_isVideoMode ? 0.95f : 0.04f);
    const float bg = m_showQrPopup ? 0.82f : (m_isVideoMode ? 0.28f : 0.52f);
    const float bb = m_showQrPopup ? 0.45f : (m_isVideoMode ? 0.32f : 1.00f);
    const float bw = 2.0f * scale;
    g_glassEngine.drawSolidRect(selX, selY, selW, bw, br, bg, bb, ease, fbW, fbH);
    g_glassEngine.drawSolidRect(selX, selY + selH - bw, selW, bw, br, bg, bb, ease, fbW, fbH);
    g_glassEngine.drawSolidRect(selX, selY, bw, selH, br, bg, bb, ease, fbW, fbH);
    g_glassEngine.drawSolidRect(selX + selW - bw, selY, bw, selH, br, bg, bb, ease, fbW, fbH);

    // Dimension badge while dragging
    if (m_isSelecting && selW > 20.f && selH > 20.f) {
        std::string dimStr = std::to_string(static_cast<int>(selW)) + " × " + std::to_string(static_cast<int>(selH));
        SGLTex dTxt = g_texCache.getText(dimStr, "SF Pro Text Bold 9", 1, 1, 1, 0.96f, false);
        if (dTxt.id) {
            float dw = dTxt.w + 16.f * scale, dh = 22.f * scale;
            float dx = std::clamp(selX, 8.f * scale, fbW - dw - 8.f * scale);
            float dy = std::max(8.f * scale, selY - dh - 6.f * scale);
            SGLTex dBg = g_texCache.getSolidPill(static_cast<int>(dw), static_cast<int>(dh), 6.f * scale, 0.08f, 0.09f, 0.12f, 0.82f);
            if (dBg.id) g_glassEngine.drawTextureQuad(dBg.id, dx, dy, dw, dh, fbW, fbH, ease);
            g_glassEngine.drawTextureQuad(dTxt.id, dx + 8.f * scale, dy + (dh - dTxt.h) * 0.5f, (float)dTxt.w, (float)dTxt.h, fbW, fbH, ease);
        }
    }

    // 4. QR Popups
    if (m_showQrPopup && !m_qrItems.empty()) {
        for (size_t i = 0; i < m_qrItems.size(); ++i) {
            const auto& q = m_qrItems[i];
            if (q.success && q.w > 4.f && q.h > 4.f) {
                g_glassEngine.drawSolidRect(q.x, q.y, q.w, q.h, 0.22f, 0.82f, 0.45f, 0.22f * ease, fbW, fbH);
            }
            float pw = 290.f * scale, ph = 48.f * scale;
            float px = std::clamp(q.x + q.w * 0.5f - pw * 0.5f, 12.f * scale, fbW - pw - 12.f * scale);
            float py = std::clamp(q.y + q.h + 12.f * scale + static_cast<float>(i) * (ph + 8.f * scale), 12.f * scale, fbH - ph - 12.f * scale);
            SGlassParams gp;
            gp.x = px; gp.y = py; gp.w = pw; gp.h = ph;
            gp.radii = {14.f * scale, 14.f * scale, 14.f * scale, 14.f * scale};
            gp.tintColor = cfg.tintRgb(); gp.tintAmount = cfg.glassTint; gp.bezel = cfg.glassBezel * scale;
            gp.thickness = cfg.glassThickness * scale; gp.ior = cfg.glassIor; gp.dispersion = cfg.glassDispersion;
            gp.frost = cfg.glassFrost * scale; gp.rim = cfg.glassRim; gp.saturation = cfg.glassSaturation;
            gp.glassPad = 8.f * scale; gp.shadowAmt = cfg.glassShadow; gp.opacity = ease;
            g_glassEngine.drawGlassCard(gp, fbW, fbH);
            const float qrInk = g_glassEngine.adaptiveInk("cap_qr_" + std::to_string(i), px, py, pw, ph, fbW, fbH, gp.tintColor, cfg.glassTint);

            SGLTex qt = g_texCache.getText(q.text, "SF Pro Text Medium 10", 1, q.success ? 1.f : 0.45f, q.success ? 1.f : 0.45f, 0.96f, false, static_cast<int>(pw - 110.f * scale), 1);
            if (qt.id) g_glassEngine.drawTextureQuad(qt.id, px + 14.f * scale, py + (ph - qt.h) * 0.5f, (float)qt.w, (float)qt.h, fbW, fbH, ease, q.success ? qrInk : 0.0f);

            float bx = px + pw - 38.f * scale;
            SGLTex clBg = g_texCache.getSolidPill(28, 28, 8.f, 0.92f, 0.28f, 0.30f, 0.90f);
            SGLTex clIco = g_texCache.getCaptureToolIcon(8, 14);
            if (clBg.id) g_glassEngine.drawTextureQuad(clBg.id, bx, py + 10.f * scale, 28.f * scale, 28.f * scale, fbW, fbH, ease);
            if (clIco.id) g_glassEngine.drawTextureQuad(clIco.id, bx + 7.f * scale, py + 17.f * scale, 14.f * scale, 14.f * scale, fbW, fbH, ease);
            m_hits.push_back({bx, py + 10.f * scale, 28.f * scale, 28.f * scale, 19, static_cast<int>(i)});

            if (q.success) {
                bx -= 34.f * scale;
                SGLTex cpBg = g_texCache.getSolidPill(28, 28, 8.f, 1, 1, 1, 0.16f);
                SGLTex cpIco = g_texCache.getCaptureToolIcon(16, 14);
                if (cpBg.id) g_glassEngine.drawTextureQuad(cpBg.id, bx, py + 10.f * scale, 28.f * scale, 28.f * scale, fbW, fbH, ease, qrInk);
                if (cpIco.id) g_glassEngine.drawTextureQuad(cpIco.id, bx + 7.f * scale, py + 17.f * scale, 14.f * scale, 14.f * scale, fbW, fbH, ease, qrInk);
                m_hits.push_back({bx, py + 10.f * scale, 28.f * scale, 28.f * scale, 17, static_cast<int>(i)});

                if (q.text.rfind("http://", 0) == 0 || q.text.rfind("https://", 0) == 0) {
                    bx -= 34.f * scale;
                    SGLTex lkIco = g_texCache.getCaptureToolIcon(17, 14);
                    if (cpBg.id) g_glassEngine.drawTextureQuad(cpBg.id, bx, py + 10.f * scale, 28.f * scale, 28.f * scale, fbW, fbH, ease, qrInk);
                    if (lkIco.id) g_glassEngine.drawTextureQuad(lkIco.id, bx + 7.f * scale, py + 17.f * scale, 14.f * scale, 14.f * scale, fbW, fbH, ease, qrInk);
                    m_hits.push_back({bx, py + 10.f * scale, 28.f * scale, 28.f * scale, 18, static_cast<int>(i)});
                }
            }
        }
        return;
    }

    if (m_isSelecting || !m_hasSelection || m_scanningQr) return;

    // 5. Floating Liquid Glass Two-Row Toolbar
    const float btnS = 36.f * scale, gap = 6.f * scale;
    float row1W = 104.f * scale + gap; // [Photo|Video] switch
    if (!m_isVideoMode) {
        row1W += 6.f * btnS + 5.f * gap; // Edit, QR, OCR, Picker, Max, Close
    } else {
        row1W += 144.f * scale + gap; // Backend dropdown
        row1W += (m_showDeskSlider ? 148.f * scale : btnS) + gap;
        row1W += (m_showMicSlider ? 186.f * scale : (btnS + 32.f * scale)) + gap;
        row1W += btnS; // Close
    }

    const float tbW = row1W + 24.f * scale;
    const float tbH = 116.f * scale;
    const bool fitsBottom = (selY + selH + tbH + 15.f * scale) <= fbH;
    const float tbX = std::clamp(selX + selW * 0.5f - tbW * 0.5f, 10.f * scale, fbW - tbW - 10.f * scale);
    const float tbY = fitsBottom ? (selY + selH + 15.f * scale) : ((selY - tbH - 15.f * scale) >= 0.f ? (selY - tbH - 15.f * scale) : (fbH - tbH - 15.f * scale));

    SGlassParams tgp;
    tgp.x = tbX; tgp.y = tbY; tgp.w = tbW; tgp.h = tbH;
    tgp.radii = {18.f * scale, 18.f * scale, 18.f * scale, 18.f * scale};
    tgp.tintColor = cfg.tintRgb(); tgp.tintAmount = cfg.glassTint; tgp.bezel = cfg.glassBezel * scale;
    tgp.thickness = cfg.glassThickness * scale; tgp.ior = cfg.glassIor; tgp.dispersion = cfg.glassDispersion;
    tgp.frost = cfg.glassFrost * scale; tgp.rim = cfg.glassRim; tgp.saturation = cfg.glassSaturation;
    tgp.glassPad = 10.f * scale; tgp.shadowAmt = cfg.glassShadow; tgp.opacity = ease;
    g_glassEngine.drawGlassCard(tgp, fbW, fbH);
    const float tbInk = g_glassEngine.adaptiveInk("cap_toolbar", tbX, tbY, tbW, tbH, fbW, fbH, tgp.tintColor, cfg.glassTint);

    float cx = tbX + 12.f * scale;
    const float r1y = tbY + 12.f * scale;

    // [Photo | Video] Switch
    SGLTex swBg = g_texCache.getSolidPill(static_cast<int>(104.f * scale), static_cast<int>(btnS), 10.f * scale, 1, 1, 1, 0.12f);
    if (swBg.id) g_glassEngine.drawTextureQuad(swBg.id, cx, r1y, 104.f * scale, btnS, fbW, fbH, ease, tbInk);
    SGLTex swAct = g_texCache.getSolidPill(static_cast<int>(50.f * scale), static_cast<int>(btnS - 4.f * scale), 8.f * scale,
        m_isVideoMode ? 0.92f : 0.04f, m_isVideoMode ? 0.26f : 0.52f, m_isVideoMode ? 0.30f : 1.0f, 0.94f);
    if (swAct.id) g_glassEngine.drawTextureQuad(swAct.id, cx + (m_isVideoMode ? 52.f * scale : 2.f * scale), r1y + 2.f * scale, 50.f * scale, btnS - 4.f * scale, fbW, fbH, ease);
    SGLTex phIco = g_texCache.getCaptureToolIcon(0, 18), vdIco = g_texCache.getCaptureToolIcon(1, 18);
    if (phIco.id) g_glassEngine.drawTextureQuad(phIco.id, cx + 16.f * scale, r1y + 9.f * scale, 18.f * scale, 18.f * scale, fbW, fbH, ease, m_isVideoMode ? tbInk : 0.0f);
    if (vdIco.id) g_glassEngine.drawTextureQuad(vdIco.id, cx + 68.f * scale, r1y + 9.f * scale, 18.f * scale, 18.f * scale, fbW, fbH, ease, m_isVideoMode ? 0.0f : tbInk);
    m_hits.push_back({cx, r1y, 52.f * scale, btnS, 0, 0});
    m_hits.push_back({cx + 52.f * scale, r1y, 52.f * scale, btnS, 1, 0});
    cx += 104.f * scale + gap;

    auto drawToolBtn = [&](int iconKind, int hitKind, bool active = false, bool danger = false) {
        SGLTex bg = g_texCache.getSolidPill(static_cast<int>(btnS), static_cast<int>(btnS), 10.f * scale,
            danger ? 0.92f : (active ? 0.04f : 1.f), danger ? 0.26f : (active ? 0.52f : 1.f), danger ? 0.30f : 1.f,
            danger ? 0.92f : (active ? 0.85f : 0.14f));
        SGLTex ico = g_texCache.getCaptureToolIcon(iconKind, 18);
        const float btnInk = (danger || active) ? 0.0f : tbInk;
        if (bg.id) g_glassEngine.drawTextureQuad(bg.id, cx, r1y, btnS, btnS, fbW, fbH, ease, btnInk);
        if (ico.id) g_glassEngine.drawTextureQuad(ico.id, cx + 9.f * scale, r1y + 9.f * scale, 18.f * scale, 18.f * scale, fbW, fbH, ease, btnInk);
        m_hits.push_back({cx, r1y, btnS, btnS, hitKind, 0});
        cx += btnS + gap;
    };

    if (!m_isVideoMode) {
        drawToolBtn(2, 2, m_isEditMode);
        drawToolBtn(3, 3);
        drawToolBtn(4, 4);
        drawToolBtn(5, 5);
        drawToolBtn(m_isMaximized ? 7 : 6, 6, m_isMaximized);
        drawToolBtn(8, 7, false, true);
    } else {
        // Backend Dropdown button
        const float bw = 144.f * scale;
        SGLTex bBg = g_texCache.getSolidPill(static_cast<int>(bw), static_cast<int>(btnS), 10.f * scale, 1, 1, 1, m_showBackendMenu ? 0.24f : 0.14f);
        const char* bName = (m_videoBackend == "wf-recorder") ? "WF-Recorder ⌄" : ((m_videoBackend == "recordly") ? "Recordly Studio ⌄" : "GPU Recorder ⌄");
        SGLTex bTxt = g_texCache.getText(bName, "SF Pro Text Bold 9", 1, 1, 1, 0.95f, false, static_cast<int>(bw - 12.f * scale), 1);
        if (bBg.id) g_glassEngine.drawTextureQuad(bBg.id, cx, r1y, bw, btnS, fbW, fbH, ease, tbInk);
        if (bTxt.id) g_glassEngine.drawTextureQuad(bTxt.id, cx + (bw - (float)bTxt.w) * 0.5f, r1y + (btnS - bTxt.h) * 0.5f, (float)bTxt.w, (float)bTxt.h, fbW, fbH, ease, tbInk);
        m_hits.push_back({cx, r1y, bw, btnS, 9, 0});
        if (m_showBackendMenu) {
            const char* opts[3] = {"GPU Recorder (60fps)", "WF-Recorder (Region)", "Recordly Studio"};
            float my = fitsBottom ? (tbY + tbH + 6.f * scale) : (tbY - 102.f * scale);
            SGLTex mBg = g_texCache.getSolidPill(static_cast<int>(190.f * scale), static_cast<int>(96.f * scale), 12.f * scale, 0.12f, 0.13f, 0.18f, 0.94f, 0.20f);
            if (mBg.id) g_glassEngine.drawTextureQuad(mBg.id, cx, my, 190.f * scale, 96.f * scale, fbW, fbH, ease);
            for (int i = 0; i < 3; ++i) {
                float oy = my + 6.f * scale + i * 28.f * scale;
                SGLTex ot = g_texCache.getText(opts[i], "SF Pro Text Medium 9", 1, 1, 1, 0.94f, false);
                if (ot.id) g_glassEngine.drawTextureQuad(ot.id, cx + 12.f * scale, oy + 6.f * scale, (float)ot.w, (float)ot.h, fbW, fbH, ease);
                m_hits.push_back({cx, oy, 190.f * scale, 28.f * scale, 13, i});
            }
        }
        cx += bw + gap;

        // Desktop Audio
        drawToolBtn(m_deskMute ? 10 : 9, 10, !m_deskMute, m_deskMute);
        if (m_showDeskSlider) {
            float sx = cx - gap, sw = 112.f * scale;
            SGLTex tr = g_texCache.getSolidPill(static_cast<int>(sw), 6, 3.f, 1, 1, 1, 0.20f);
            SGLTex fg = g_texCache.getSolidPill(static_cast<int>(std::max(6.f, sw * m_deskVol)), 6, 3.f, 0.04f, 0.52f, 1.f, 0.95f);
            if (tr.id) g_glassEngine.drawTextureQuad(tr.id, sx, r1y + 15.f * scale, sw, 6.f * scale, fbW, fbH, ease, tbInk);
            if (fg.id) g_glassEngine.drawTextureQuad(fg.id, sx, r1y + 15.f * scale, std::max(6.f, sw * m_deskVol), 6.f * scale, fbW, fbH, ease);
            m_hits.push_back({sx, r1y, sw, btnS, 15, 0});
            cx += sw + gap;
        }

        // Mic Audio + Slider + Dropdown
        drawToolBtn(m_micMute ? 12 : 11, 11, !m_micMute, m_micMute);
        if (m_showMicSlider) {
            float sx = cx - gap, sw = 112.f * scale;
            SGLTex tr = g_texCache.getSolidPill(static_cast<int>(sw), 6, 3.f, 1, 1, 1, 0.20f);
            SGLTex fg = g_texCache.getSolidPill(static_cast<int>(std::max(6.f, sw * m_micVol)), 6, 3.f, 0.04f, 0.52f, 1.f, 0.95f);
            if (tr.id) g_glassEngine.drawTextureQuad(tr.id, sx, r1y + 15.f * scale, sw, 6.f * scale, fbW, fbH, ease, tbInk);
            if (fg.id) g_glassEngine.drawTextureQuad(fg.id, sx, r1y + 15.f * scale, std::max(6.f, sw * m_micVol), 6.f * scale, fbW, fbH, ease);
            m_hits.push_back({sx, r1y, sw, btnS, 16, 0});
            cx += sw + gap;
        }
        SGLTex mdBg = g_texCache.getSolidPill(26, static_cast<int>(btnS), 8.f * scale, 1, 1, 1, 0.14f);
        SGLTex mdTxt = g_texCache.getText("⌄", "SF Pro Text Bold 10", 1, 1, 1, 0.90f, false);
        if (mdBg.id) g_glassEngine.drawTextureQuad(mdBg.id, cx - gap + 2.f * scale, r1y, 26.f * scale, btnS, fbW, fbH, ease, tbInk);
        if (mdTxt.id) g_glassEngine.drawTextureQuad(mdTxt.id, cx - gap + 9.f * scale, r1y + 9.f * scale, (float)mdTxt.w, (float)mdTxt.h, fbW, fbH, ease, tbInk);
        m_hits.push_back({cx - gap + 2.f * scale, r1y, 26.f * scale, btnS, 12, 0});
        if (m_showMicMenu && !snap.audioSources.empty()) {
            size_t cnt = std::min<size_t>(5, snap.audioSources.size());
            float mh = cnt * 28.f * scale + 12.f * scale;
            float my = fitsBottom ? (tbY + tbH + 6.f * scale) : (tbY - mh - 6.f * scale);
            SGLTex mBg = g_texCache.getSolidPill(240, static_cast<int>(mh), 12.f * scale, 0.12f, 0.13f, 0.18f, 0.94f, 0.20f);
            if (mBg.id) g_glassEngine.drawTextureQuad(mBg.id, cx - 80.f * scale, my, 240.f * scale, mh, fbW, fbH, ease);
            for (size_t i = 0; i < cnt; ++i) {
                float oy = my + 6.f * scale + i * 28.f * scale;
                SGLTex ot = g_texCache.getText(snap.audioSources[i].desc, "SF Pro Text Medium 9", 1, 1, 1, 0.94f, false, static_cast<int>(216.f * scale), 1);
                if (ot.id) g_glassEngine.drawTextureQuad(ot.id, cx - 68.f * scale, oy + 6.f * scale, (float)ot.w, (float)ot.h, fbW, fbH, ease);
                m_hits.push_back({cx - 80.f * scale, oy, 240.f * scale, 28.f * scale, 14, static_cast<int>(i)});
            }
        }
        cx += 30.f * scale + gap;

        drawToolBtn(8, 7, false, true);
    }

    // Row 2: Centered Shutter / Record Button with Flanking Lines
    const float r2y = tbY + 62.f * scale;
    const float shS = 38.f * scale;
    const float shX = tbX + (tbW - shS) * 0.5f;
    const float shY = r2y + (42.f * scale - shS) * 0.5f;
    const float lineC = 1.0f - tbInk;
    const float lineA = (0.14f + 0.08f * tbInk) * ease;
    g_glassEngine.drawSolidRect(tbX + 20.f * scale, shY + shS * 0.5f - 1.5f, (shX - tbX) - 34.f * scale, 3.f, lineC, lineC, lineC, lineA, fbW, fbH);
    g_glassEngine.drawSolidRect(shX + shS + 14.f * scale, shY + shS * 0.5f - 1.5f, (tbX + tbW - 20.f * scale) - (shX + shS + 14.f * scale), 3.f, lineC, lineC, lineC, lineA, fbW, fbH);

    SGLTex shBtn = g_texCache.getSolidPill(static_cast<int>(shS), static_cast<int>(shS), shS * 0.5f,
        m_isVideoMode ? 0.95f : 0.04f, m_isVideoMode ? 0.25f : 0.52f, m_isVideoMode ? 0.28f : 1.0f, 0.98f, 0.35f);
    if (shBtn.id) g_glassEngine.drawTextureQuad(shBtn.id, shX, shY, shS, shS, fbW, fbH, ease);
    m_hits.push_back({shX - 8.f * scale, shY - 6.f * scale, shS + 16.f * scale, shS + 12.f * scale, 8, 0});
}

int CCaptureOverlay::hitInteractionMode(float mx, float my, bool shiftHeld) const {
    if (!m_hasSelection) return 1;
    if (shiftHeld) return 2;
    float sx = std::min(m_startX, m_endX), sy = std::min(m_startY, m_endY);
    float sw = std::abs(m_endX - m_startX), sh = std::abs(m_endY - m_startY);
    float margin = 22.f * m_scale;
    bool onL = std::abs(mx - sx) <= margin, onR = std::abs(mx - (sx + sw)) <= margin;
    bool onT = std::abs(my - sy) <= margin, onB = std::abs(my - (sy + sh)) <= margin;
    bool inW = mx >= sx - margin && mx <= sx + sw + margin;
    bool inH = my >= sy - margin && my <= sy + sh + margin;
    if (onT && onL) return 3;
    if (onT && onR) return 5;
    if (onB && onL) return 8;
    if (onB && onR) return 10;
    if (onT && inW) return 4;
    if (onB && inW) return 9;
    if (onL && inH) return 6;
    if (onR && inH) return 7;
    return 1;
}

bool CCaptureOverlay::onMouseMove(float mx, float my) {
    if (!m_open) return false;
    m_curX = mx; m_curY = my;
    if (m_dragAudioSlider != 0) {
        for (const auto& h : m_hits) {
            if ((m_dragAudioSlider == 1 && h.kind == 15) || (m_dragAudioSlider == 2 && h.kind == 16)) {
                float v = std::clamp((mx - h.x) / std::max(1.f, h.w), 0.f, 1.f);
                if (m_dragAudioSlider == 1) m_deskVol = v;
                else m_micVol = v;
                savePrefs();
                return true;
            }
        }
    }
    if (m_isSelecting) {
        float dx = mx - m_anchorX, dy = my - m_anchorY;
        if (m_interactionMode == 1) {
            m_endX = std::clamp(mx, 0.f, static_cast<float>(m_fbW));
            m_endY = std::clamp(my, 0.f, static_cast<float>(m_fbH));
        } else if (m_interactionMode == 2) {
            float tx = std::clamp(m_initX + dx, 0.f, m_fbW - m_initW);
            float ty = std::clamp(m_initY + dy, 0.f, m_fbH - m_initH);
            m_startX = tx; m_startY = ty; m_endX = tx + m_initW; m_endY = ty + m_initH;
        } else {
            float nx = m_initX, ny = m_initY, nw = m_initW, nh = m_initH;
            if (m_interactionMode == 3 || m_interactionMode == 6 || m_interactionMode == 8) {
                nx = std::clamp(m_initX + dx, 0.f, m_initX + m_initW - 10.f);
                nw = m_initW + (m_initX - nx);
            }
            if (m_interactionMode == 5 || m_interactionMode == 7 || m_interactionMode == 10) {
                nw = std::clamp(m_initW + dx, 10.f, m_fbW - m_initX);
            }
            if (m_interactionMode == 3 || m_interactionMode == 4 || m_interactionMode == 5) {
                ny = std::clamp(m_initY + dy, 0.f, m_initY + m_initH - 10.f);
                nh = m_initH + (m_initY - ny);
            }
            if (m_interactionMode == 8 || m_interactionMode == 9 || m_interactionMode == 10) {
                nh = std::clamp(m_initH + dy, 10.f, m_fbH - m_initY);
            }
            m_startX = nx; m_startY = ny; m_endX = nx + nw; m_endY = ny + nh;
        }
    }
    return true;
}

bool CCaptureOverlay::onMouseButton(const SSystemSnapshot& snap, float mx, float my, int button, bool pressed, bool shiftHeld) {
    if (!m_open) return false;
    if (!pressed) {
        m_dragAudioSlider = 0;
        if (m_isSelecting) {
            m_isSelecting = false;
            float sw = std::abs(m_endX - m_startX), sh = std::abs(m_endY - m_startY);
            if (sw > 10.f && sh > 10.f) {
                m_hasSelection = true;
                saveGeometry();
            } else if (m_interactionMode == 1) {
                float lx = std::clamp(m_startX - 20.f, 0.f, std::max(0.f, m_fbW - 40.f));
                float ty = std::clamp(m_startY - 20.f, 0.f, std::max(0.f, m_fbH - 40.f));
                m_startX = lx; m_startY = ty; m_endX = lx + 40.f; m_endY = ty + 40.f;
                m_hasSelection = true;
                saveGeometry();
            } else {
                m_hasSelection = false;
            }
        }
        return true;
    }

    if (button == 273) { // Right-click: check audio mute first, else close/back
        for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
            if (mx >= it->x && mx <= it->x + it->w && my >= it->y && my <= it->y + it->h) {
                if (it->kind == 10) { m_deskMute = !m_deskMute; savePrefs(); return true; }
                if (it->kind == 11) { m_micMute = !m_micMute; savePrefs(); return true; }
            }
        }
        if (m_isColorPicker && !m_standalonePicker) m_isColorPicker = false;
        else close();
        return true;
    }

    // Check UI hits first
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        if (mx >= it->x && mx <= it->x + it->w && my >= it->y && my <= it->y + it->h) {
            int k = it->kind, idx = it->idx;
            if (k == 20) { m_colorFormat = idx; savePrefs(); return true; }
            if (k == 0 || k == 1) {
                bool nextV = (k == 1);
                if (m_isVideoMode != nextV) {
                    m_isVideoMode = nextV;
                    if (m_isVideoMode && m_videoBackend != "wf-recorder") {
                        m_startX = 0; m_startY = 0; m_endX = static_cast<float>(m_fbW); m_endY = static_cast<float>(m_fbH);
                        m_hasSelection = true;
                    } else if (!m_isVideoMode && !m_frozenTex) {
                        m_pendingFreeze = true;
                    }
                }
                return true;
            }
            if (k == 2) { executeCapture(true, false); return true; }
            if (k == 3) { performQrScan(); return true; }
            if (k == 4) { performOcr(); return true; }
            if (k == 5) {
                m_isColorPicker = true;
                if (m_frozenRgba.empty() && m_frozenTex != 0) m_pendingColorPixels = true;
                return true;
            }
            if (k == 6) {
                if (!m_isMaximized) {
                    m_preStartX = m_startX; m_preStartY = m_startY; m_preEndX = m_endX; m_preEndY = m_endY;
                    m_startX = 0; m_startY = 0; m_endX = static_cast<float>(m_fbW); m_endY = static_cast<float>(m_fbH);
                    m_isMaximized = true;
                } else {
                    m_startX = m_preStartX; m_startY = m_preStartY; m_endX = m_preEndX; m_endY = m_preEndY;
                    m_isMaximized = false;
                }
                return true;
            }
            if (k == 7) { close(); return true; }
            if (k == 8) { executeCapture(false, m_isVideoMode); return true; }
            if (k == 9) { m_showBackendMenu = !m_showBackendMenu; m_showMicMenu = false; return true; }
            if (k == 10) { m_showDeskSlider = !m_showDeskSlider; return true; }
            if (k == 11) { m_showMicSlider = !m_showMicSlider; return true; }
            if (k == 12) { m_showMicMenu = !m_showMicMenu; m_showBackendMenu = false; return true; }
            if (k == 13) {
                const char* bks[3] = {"gpu-screen-recorder", "wf-recorder", "recordly"};
                m_videoBackend = bks[std::clamp(idx, 0, 2)];
                m_showBackendMenu = false;
                if (m_videoBackend != "wf-recorder") {
                    m_startX = 0; m_startY = 0; m_endX = static_cast<float>(m_fbW); m_endY = static_cast<float>(m_fbH);
                    m_hasSelection = true;
                }
                savePrefs();
                return true;
            }
            if (k == 14 && static_cast<size_t>(idx) < snap.audioSources.size()) {
                m_micDevice = snap.audioSources[idx].name;
                m_showMicMenu = false;
                savePrefs();
                return true;
            }
            if (k == 15) { m_dragAudioSlider = 1; m_deskVol = std::clamp((mx - it->x) / std::max(1.f, it->w), 0.f, 1.f); savePrefs(); return true; }
            if (k == 16) { m_dragAudioSlider = 2; m_micVol = std::clamp((mx - it->x) / std::max(1.f, it->w), 0.f, 1.f); savePrefs(); return true; }
            if (k == 17 && static_cast<size_t>(idx) < m_qrItems.size()) {
                CSystemState::spawnDetached("printf '%s' '" + m_qrItems[idx].text + "' | wl-copy");
                m_showQrPopup = false;
                return true;
            }
            if (k == 18 && static_cast<size_t>(idx) < m_qrItems.size()) {
                CSystemState::spawnDetached("xdg-open '" + m_qrItems[idx].text + "'");
                close();
                return true;
            }
            if (k == 19) { m_showQrPopup = false; return true; }
        }
    }

    if (m_isColorPicker) {
        pickColor(shiftHeld || button == 274);
        return true;
    }

    if (m_isVideoMode && m_videoBackend != "wf-recorder") return true;

    m_showBackendMenu = false;
    m_showMicMenu = false;
    m_showQrPopup = false;
    m_interactionMode = hitInteractionMode(mx, my, shiftHeld);
    m_isSelecting = true;
    m_anchorX = mx; m_anchorY = my;
    m_initX = std::min(m_startX, m_endX); m_initY = std::min(m_startY, m_endY);
    m_initW = std::abs(m_endX - m_startX); m_initH = std::abs(m_endY - m_startY);
    if (m_interactionMode == 1) {
        m_startX = mx; m_startY = my; m_endX = mx; m_endY = my;
        m_hasSelection = false; m_isMaximized = false;
    }
    return true;
}

bool CCaptureOverlay::onMouseAxis(float delta) {
    if (!m_open) return false;
    if (m_isColorPicker) {
        m_colorFormat = (m_colorFormat + (delta > 0 ? 1 : 2)) % 3;
        savePrefs();
    }
    return true;
}

bool CCaptureOverlay::onKey(uint32_t xkbSym) {
    if (!m_open) return false;
    if (xkbSym == XKB_KEY_Escape) {
        if (m_isColorPicker && !m_standalonePicker) m_isColorPicker = false;
        else close();
        return true;
    }
    if (xkbSym == XKB_KEY_Return || xkbSym == XKB_KEY_KP_Enter) {
        if (m_isColorPicker) pickColor(false);
        else if (m_hasSelection) executeCapture(m_isEditMode && !m_isVideoMode, m_isVideoMode);
        return true;
    }
    if (xkbSym == XKB_KEY_space && m_isColorPicker) {
        pickColor(false);
        return true;
    }
    if (xkbSym == XKB_KEY_Tab || xkbSym == XKB_KEY_ISO_Left_Tab || xkbSym == XKB_KEY_Left || xkbSym == XKB_KEY_Right) {
        if (m_isColorPicker) {
            m_colorFormat = (m_colorFormat + (xkbSym == XKB_KEY_Left ? 2 : 1)) % 3;
            savePrefs();
        } else {
            m_isVideoMode = (xkbSym == XKB_KEY_Right) ? true : ((xkbSym == XKB_KEY_Left) ? false : !m_isVideoMode);
            if (!m_isVideoMode && !m_frozenTex) m_pendingFreeze = true;
        }
        return true;
    }
    if (xkbSym == XKB_KEY_F11 && !m_isColorPicker && !m_isVideoMode) {
        if (!m_isMaximized) {
            m_preStartX = m_startX; m_preStartY = m_startY; m_preEndX = m_endX; m_preEndY = m_endY;
            m_startX = 0; m_startY = 0; m_endX = static_cast<float>(m_fbW); m_endY = static_cast<float>(m_fbH);
            m_isMaximized = true;
        } else {
            m_startX = m_preStartX; m_startY = m_preStartY; m_endX = m_preEndX; m_endY = m_preEndY;
            m_isMaximized = false;
        }
        return true;
    }
    if ((xkbSym == XKB_KEY_c || xkbSym == XKB_KEY_C) && !m_isVideoMode && !m_isColorPicker) {
        m_isColorPicker = true;
        if (m_frozenRgba.empty() && m_frozenTex != 0) m_pendingColorPixels = true;
        return true;
    }
    return true;
}

void CCaptureOverlay::pickColor(bool keepOpen) {
    int px = std::clamp(static_cast<int>(m_curX), 0, std::max(0, m_fbW - 1));
    int py = std::clamp(static_cast<int>(m_curY), 0, std::max(0, m_fbH - 1));
    int r = 0, g = 0, b = 0;
    if (m_frozenRgba.size() >= static_cast<size_t>(m_fbW) * m_fbH * 4) {
        size_t idx = (static_cast<size_t>(py) * m_fbW + px) * 4;
        r = m_frozenRgba[idx + 0]; g = m_frozenRgba[idx + 1]; b = m_frozenRgba[idx + 2];
    }
    int h = 0, s = 0, l = 0;
    rgbToHsl(r, g, b, h, s, l);
    char hexBuf[16], rgbBuf[32], hslBuf[32];
    std::snprintf(hexBuf, sizeof(hexBuf), "#%02X%02X%02X", r, g, b);
    std::snprintf(rgbBuf, sizeof(rgbBuf), "rgb(%d, %d, %d)", r, g, b);
    std::snprintf(hslBuf, sizeof(hslBuf), "hsl(%d, %d%%, %d%%)", h, s, l);
    std::string fmt = (m_colorFormat == 1) ? rgbBuf : ((m_colorFormat == 2) ? hslBuf : hexBuf);
    std::string cmd = CSystemState::homeDir() + "/.local/bin/goldengate-capture --copy-color '" + fmt + "' --hex '" + hexBuf + "' --rgb '" + rgbBuf + "' --hsl '" + hslBuf + "'";
    if (keepOpen) cmd += " --quiet";
    CSystemState::spawnDetached(cmd);
    if (keepOpen) {
        m_copiedLabel = fmt;
        m_copiedFlashT = 1.1f;
    } else {
        close();
    }
}

void CCaptureOverlay::performQrScan() {
    float sx = std::min(m_startX, m_endX), sy = std::min(m_startY, m_endY);
    float sw = std::abs(m_endX - m_startX), sh = std::abs(m_endY - m_startY);
    m_qrResultPath = CSystemState::homeDir() + "/.cache/goldengate/screenshot/qr_result";
    std::error_code ec;
    std::filesystem::remove(m_qrResultPath, ec);
    m_pendingCrop = {true, static_cast<int>(sx), static_cast<int>(sy), std::max(1, static_cast<int>(sw)), std::max(1, static_cast<int>(sh)), 2, m_qrResultPath};
    m_scanningQr = true;
    m_qrPollTimer = 0.0f;
}

void CCaptureOverlay::performOcr() {
    float sx = std::min(m_startX, m_endX), sy = std::min(m_startY, m_endY);
    float sw = std::abs(m_endX - m_startX), sh = std::abs(m_endY - m_startY);
    m_pendingCrop = {true, static_cast<int>(sx), static_cast<int>(sy), std::max(1, static_cast<int>(sw)), std::max(1, static_cast<int>(sh)), 3, ""};
    close();
}

void CCaptureOverlay::executeCapture(bool editMode, bool isRecord) {
    float sx = std::min(m_startX, m_endX), sy = std::min(m_startY, m_endY);
    float sw = std::abs(m_endX - m_startX), sh = std::abs(m_endY - m_startY);
    if (isRecord) {
        std::string cmd = CSystemState::homeDir() + "/.local/bin/goldengate-capture";
        cmd += " --record --backend '" + m_videoBackend + "' --monitor '" + m_monName + "'";
        if (m_videoBackend == "wf-recorder" && sw > 10.f && sh > 10.f) {
            cmd += " --geometry '" + std::to_string(static_cast<int>(sx)) + "," + std::to_string(static_cast<int>(sy)) + " " + std::to_string(static_cast<int>(sw)) + "x" + std::to_string(static_cast<int>(sh)) + "'";
        }
        cmd += " --desk-vol " + std::to_string(m_deskVol) + " --desk-mute " + (m_deskMute ? "true" : "false");
        cmd += " --mic-vol " + std::to_string(m_micVol) + " --mic-mute " + (m_micMute ? "true" : "false");
        if (!m_micDevice.empty()) cmd += " --mic-dev '" + m_micDevice + "'";
        close();
        CSystemState::spawnDetached(cmd);
        g_sysState.triggerPoll();
        return;
    }
    m_pendingCrop = {true, static_cast<int>(sx), static_cast<int>(sy), std::max(1, static_cast<int>(sw)), std::max(1, static_cast<int>(sh)), editMode ? 1 : 0, ""};
    close();
}
