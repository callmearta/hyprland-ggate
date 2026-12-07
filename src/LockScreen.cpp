#include "LockScreen.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <security/pam_appl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <pwd.h>
#include <strings.h>
#include <thread>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
float easeOutCubic(float t) {
    float u = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - u * u * u;
}

int pamConvFunc(int num_msg, const struct pam_message** msg, struct pam_response** resp, void* appdata_ptr) {
    if (num_msg <= 0 || !appdata_ptr) return PAM_CONV_ERR;
    auto* replies = static_cast<struct pam_response*>(std::calloc(static_cast<size_t>(num_msg), sizeof(struct pam_response)));
    if (!replies) return PAM_BUF_ERR;
    const char* pw = static_cast<const char*>(appdata_ptr);
    for (int i = 0; i < num_msg; ++i) {
        if (msg[i]->msg_style == PAM_PROMPT_ECHO_OFF || msg[i]->msg_style == PAM_PROMPT_ECHO_ON) {
            replies[i].resp = strdup(pw);
        } else {
            replies[i].resp = nullptr;
        }
        replies[i].resp_retcode = 0;
    }
    *resp = replies;
    return PAM_SUCCESS;
}
} // namespace

void CLockScreen::lock() {
    if (m_locked.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(m_pwMtx);
        explicit_bzero(m_password.data(), m_password.size());
        m_password.clear();
        m_pwCharCount = 0;
    }
    m_authError = false;
    m_authBusy.store(false);
    m_shakeT = 0.0f;
    m_confirmPower = 0;

    if (!m_userInfoLoaded) {
        m_userInfoLoaded = true;
        if (struct passwd* pw = getpwuid(getuid())) {
            m_userName = pw->pw_name ? pw->pw_name : "user";
            std::string gecos = pw->pw_gecos ? pw->pw_gecos : "";
            auto comma = gecos.find(',');
            if (comma != std::string::npos) gecos = gecos.substr(0, comma);
            m_userFullName = gecos.empty() ? m_userName : gecos;
        } else {
            m_userName = "user";
            m_userFullName = "User";
        }
        m_avatarPath = resolveAvatarPath();
    }

    if (g_pSeatManager) g_pSeatManager->setKeyboardFocus(nullptr);
    if (auto m = Desktop::focusState()->monitor(); m && g_pHyprRenderer) g_pHyprRenderer->damageMonitor(m);
}

void CLockScreen::unlock() {
    if (!m_locked.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lk(m_pwMtx);
        explicit_bzero(m_password.data(), m_password.size());
        m_password.clear();
        m_pwCharCount = 0;
    }
    m_authError = false;
    m_authBusy.store(false);
    m_confirmPower = 0;
    if (g_pInputManager) g_pInputManager->refocus();
    if (auto m = Desktop::focusState()->monitor(); m && g_pHyprRenderer) g_pHyprRenderer->damageMonitor(m);
}

std::string CLockScreen::resolveWallpaperPath(const SShellConfig& cfg) const {
    std::error_code ec;
    const std::string cached = CSystemState::homeDir() + "/.cache/goldengate/current-wallpaper.jpg";
    if (std::filesystem::exists(cached, ec)) return cached;
    if (!cfg.wallpaperPath.empty() && std::filesystem::exists(cfg.wallpaperPath, ec)) {
        std::string ext = std::filesystem::path(cfg.wallpaperPath).extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg") return cfg.wallpaperPath;
    }
    return SShellConfig::defaultWallpaper();
}

std::string CLockScreen::resolveAvatarPath() const {
    std::error_code ec;
    const std::string h = CSystemState::homeDir();
    for (const auto& p : {
             h + "/.face",
             h + "/.face.icon",
             std::string("/var/lib/AccountsService/icons/") + m_userName,
         }) {
        if (std::filesystem::exists(p, ec)) return p;
    }
    return "";
}

void CLockScreen::tick(float dt) {
    float prev = m_animT;
    if (m_locked.load()) m_animT = std::min(1.0f, m_animT + dt / 0.26f);
    else m_animT = std::max(0.0f, m_animT - dt / 0.20f);

    bool anim = (std::abs(m_animT - prev) > 0.0005f);
    if (m_shakeT > 0.0f) {
        m_shakeT = std::max(0.0f, m_shakeT - dt);
        anim = true;
    }
    if (m_authBusy.load()) anim = true;
    m_animating = anim;
}

void CLockScreen::submitPassword() {
    if (m_authBusy.load()) return;
    std::string pwCopy;
    {
        std::lock_guard<std::mutex> lk(m_pwMtx);
        if (m_password.empty()) return;
        pwCopy = m_password;
    }

    m_authBusy.store(true);
    m_authError = false;
    std::string user = m_userName;

    std::thread([this, user, pw = std::move(pwCopy)]() mutable {
        struct pam_conv conv{pamConvFunc, pw.data()};
        pam_handle_t* pamh = nullptr;
        int rc = pam_start("swaylock", user.c_str(), &conv, &pamh);
        if (rc != PAM_SUCCESS || !pamh) {
            rc = pam_start("login", user.c_str(), &conv, &pamh);
        }
        bool ok = false;
        if (rc == PAM_SUCCESS && pamh) {
            rc = pam_authenticate(pamh, 0);
            if (rc == PAM_SUCCESS) {
                pam_acct_mgmt(pamh, 0);
                ok = true;
            }
            pam_end(pamh, rc);
        }
        explicit_bzero(pw.data(), pw.size());
        pw.clear();

        if (g_pEventLoopManager) {
            g_pEventLoopManager->doLater([this, ok]() {
                m_authBusy.store(false);
                if (ok) {
                    unlock();
                } else {
                    {
                        std::lock_guard<std::mutex> lk(m_pwMtx);
                        explicit_bzero(m_password.data(), m_password.size());
                        m_password.clear();
                        m_pwCharCount = 0;
                    }
                    m_authError = true;
                    m_shakeT = 0.45f;
                    if (auto m = Desktop::focusState()->monitor(); m && g_pHyprRenderer) g_pHyprRenderer->damageMonitor(m);
                }
            });
        } else {
            m_authBusy.store(false);
        }
    }).detach();
}

void CLockScreen::draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale) {
    m_hits.clear();
    if (m_animT <= 0.005f) return;

    const float ease = easeOutCubic(m_animT);

    // 1. Opaque Wallpaper Backdrop (never leaks window contents)
    g_glassEngine.drawSolidRect(0.f, 0.f, static_cast<float>(fbW), static_cast<float>(fbH), 0.04f, 0.05f, 0.08f, ease, fbW, fbH);
    const std::string wpPath = resolveWallpaperPath(cfg);
    if (!wpPath.empty()) {
        SGLTex bg = g_texCache.getImageBoxCover(wpPath, fbW, fbH);
        if (bg.id) {
            g_glassEngine.drawTextureQuad(bg.id, 0.f, 0.f, static_cast<float>(fbW), static_cast<float>(fbH), fbW, fbH, ease * 0.92f);
        }
    }
    // Subtle dark vignette for crisp contrast
    g_glassEngine.drawSolidRect(0.f, 0.f, static_cast<float>(fbW), static_cast<float>(fbH), 0.02f, 0.03f, 0.06f, 0.34f * ease, fbW, fbH);

    // 2. Upper Center Date, Giant Clock & Weather Pill
    const float topY = fbH * 0.14f;
    SGLTex dateTex = g_texCache.getText(snap.dateFullStr, "SF Pro Display Medium 18", 1.f, 1.f, 1.f, 0.88f, true);
    if (dateTex.id) {
        g_glassEngine.drawTextureQuad(dateTex.id, (fbW - dateTex.w) * 0.5f, topY, (float)dateTex.w, (float)dateTex.h, fbW, fbH, ease);
    }

    SGLTex clockTex = g_texCache.getText(snap.timeBigStr, "SF Pro Display Bold 82", 1.f, 1.f, 1.f, 0.98f, true);
    if (clockTex.id) {
        g_glassEngine.drawTextureQuad(clockTex.id, (fbW - clockTex.w) * 0.5f, topY + 26.f * scale, (float)clockTex.w, (float)clockTex.h, fbW, fbH, ease);
    }

    if (snap.weatherTemp != "--°") {
        std::string wStr = snap.weatherTemp + (snap.weatherDesc.empty() ? "" : ("  ·  " + snap.weatherDesc));
        SGLTex wTxt = g_texCache.getText(wStr, "SF Pro Text Medium 10", 1.f, 1.f, 1.f, 0.90f, false);
        if (wTxt.id) {
            const float pw = wTxt.w + 26.f * scale, ph = 26.f * scale;
            const float wx = (fbW - pw) * 0.5f, wy = topY + 132.f * scale;
            SGLTex wBg = g_texCache.getSolidPill(static_cast<int>(pw), static_cast<int>(ph), ph * 0.5f, 1.f, 1.f, 1.f, 0.14f, 0.18f);
            if (wBg.id) g_glassEngine.drawTextureQuad(wBg.id, wx, wy, pw, ph, fbW, fbH, ease);
            g_glassEngine.drawTextureQuad(wTxt.id, wx + (pw - wTxt.w) * 0.5f, wy + (ph - wTxt.h) * 0.5f, (float)wTxt.w, (float)wTxt.h, fbW, fbH, ease);
        }
    }

    // 3. Lower Center Auth Capsule
    const float authY = fbH * 0.57f;
    const float avS = 84.f * scale;
    const float avX = (fbW - avS) * 0.5f;
    SGLTex avRing = g_texCache.getSolidPill(static_cast<int>(avS + 4.f * scale), static_cast<int>(avS + 4.f * scale), (avS + 4.f * scale) * 0.5f, 1.f, 1.f, 1.f, 0.16f, 0.32f);
    if (avRing.id) g_glassEngine.drawTextureQuad(avRing.id, avX - 2.f * scale, authY - 2.f * scale, avS + 4.f * scale, avS + 4.f * scale, fbW, fbH, ease);

    SGLTex avImg = m_avatarPath.empty() ? SGLTex{} : g_texCache.getImageBox(m_avatarPath, static_cast<int>(avS), static_cast<int>(avS), avS * 0.5f);
    if (avImg.id) {
        g_glassEngine.drawTextureQuad(avImg.id, avX, authY, avS, avS, fbW, fbH, ease);
    } else {
        SGLTex monoBg = g_texCache.getSolidPill(static_cast<int>(avS), static_cast<int>(avS), avS * 0.5f, 0.04f, 0.52f, 1.0f, 0.72f);
        if (monoBg.id) g_glassEngine.drawTextureQuad(monoBg.id, avX, authY, avS, avS, fbW, fbH, ease);
        std::string initCh = m_userFullName.empty() ? "U" : std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(m_userFullName[0]))));
        SGLTex initTex = g_texCache.getText(initCh, "SF Pro Display Bold 28", 1.f, 1.f, 1.f, 0.98f, false);
        if (initTex.id) g_glassEngine.drawTextureQuad(initTex.id, avX + (avS - initTex.w) * 0.5f, authY + (avS - initTex.h) * 0.5f, (float)initTex.w, (float)initTex.h, fbW, fbH, ease);
    }

    SGLTex nameTex = g_texCache.getText(m_userFullName, "SF Pro Display Semibold 15", 1.f, 1.f, 1.f, 0.96f, true);
    if (nameTex.id) {
        g_glassEngine.drawTextureQuad(nameTex.id, (fbW - nameTex.w) * 0.5f, authY + avS + 12.f * scale, (float)nameTex.w, (float)nameTex.h, fbW, fbH, ease);
    }

    // Password Pill with Shake Animation
    const float shakeOffset = (m_shakeT > 0.0f) ? (std::sin((0.45f - m_shakeT) * 38.0f) * std::exp(-(0.45f - m_shakeT) * 5.0f) * 14.0f * scale) : 0.0f;
    const float fieldW = 276.f * scale, fieldH = 42.f * scale;
    const float fieldX = (fbW - fieldW) * 0.5f + shakeOffset;
    const float fieldY = authY + avS + 46.f * scale;

    SGLTex fieldBg = g_texCache.getSolidPill(static_cast<int>(fieldW), static_cast<int>(fieldH), fieldH * 0.5f,
        m_authError ? 0.92f : 1.f, m_authError ? 0.25f : 1.f, m_authError ? 0.25f : 1.f,
        m_authError ? 0.22f : 0.18f, m_authError ? 0.72f : 0.34f);
    if (fieldBg.id) g_glassEngine.drawTextureQuad(fieldBg.id, fieldX, fieldY, fieldW, fieldH, fbW, fbH, ease);

    int dotCount = 0;
    {
        std::lock_guard<std::mutex> lk(m_pwMtx);
        dotCount = m_pwCharCount;
    }

    if (m_authBusy.load()) {
        SGLTex busyTex = g_texCache.getText("Authenticating...", "SF Pro Text Medium 10", 1.f, 1.f, 1.f, 0.85f, false);
        if (busyTex.id) g_glassEngine.drawTextureQuad(busyTex.id, fieldX + 18.f * scale, fieldY + (fieldH - busyTex.h) * 0.5f, (float)busyTex.w, (float)busyTex.h, fbW, fbH, ease);
    } else if (dotCount == 0) {
        const char* ph = m_authError ? "Incorrect Password" : "Enter Password";
        SGLTex phTex = g_texCache.getText(ph, "SF Pro Text 10", 1.f, m_authError ? 0.55f : 1.f, m_authError ? 0.55f : 1.f, 0.68f, false);
        if (phTex.id) g_glassEngine.drawTextureQuad(phTex.id, fieldX + 18.f * scale, fieldY + (fieldH - phTex.h) * 0.5f, (float)phTex.w, (float)phTex.h, fbW, fbH, ease);
    } else {
        std::string dots;
        int show = std::min(dotCount, 22);
        for (int i = 0; i < show; ++i) dots += "• ";
        SGLTex dTex = g_texCache.getText(dots, "SF Pro Text Bold 11", 1.f, 1.f, 1.f, 0.96f, false, static_cast<int>(fieldW - 58.f * scale), 1);
        if (dTex.id) g_glassEngine.drawTextureQuad(dTex.id, fieldX + 18.f * scale, fieldY + (fieldH - dTex.h) * 0.5f, (float)dTex.w, (float)dTex.h, fbW, fbH, ease);
    }

    // Submit Circle Button
    const float subS = 30.f * scale;
    const float subX = fieldX + fieldW - subS - 6.f * scale;
    const float subY = fieldY + (fieldH - subS) * 0.5f;
    SGLTex subBg = g_texCache.getSolidPill(static_cast<int>(subS), static_cast<int>(subS), subS * 0.5f,
        dotCount > 0 ? 0.04f : 1.f, dotCount > 0 ? 0.52f : 1.f, 1.f, dotCount > 0 ? 0.92f : 0.16f);
    SGLTex subArr = g_texCache.getText("→", "SF Pro Text Bold 11", 1.f, 1.f, 1.f, 0.96f, false);
    if (subBg.id) g_glassEngine.drawTextureQuad(subBg.id, subX, subY, subS, subS, fbW, fbH, ease);
    if (subArr.id) g_glassEngine.drawTextureQuad(subArr.id, subX + (subS - subArr.w) * 0.5f, subY + (subS - subArr.h) * 0.5f, (float)subArr.w, (float)subArr.h, fbW, fbH, ease);
    m_hits.push_back({subX, subY, subS, subS, 0});

    // Keyboard Layout & CapsLock Row
    const float stY = fieldY + fieldH + 14.f * scale;
    const float kbW = 46.f * scale, kbH = 22.f * scale;
    const float kbX = (fbW - kbW) * 0.5f - (m_capsLock ? 56.f * scale : 0.f);
    SGLTex kbBg = g_texCache.getSolidPill(static_cast<int>(kbW), static_cast<int>(kbH), kbH * 0.5f, 1, 1, 1, 0.14f, 0.18f);
    SGLTex kbTxt = g_texCache.getText(snap.kbLayout, "SF Pro Text Bold 8", 1, 1, 1, 0.92f, false);
    if (kbBg.id) g_glassEngine.drawTextureQuad(kbBg.id, kbX, stY, kbW, kbH, fbW, fbH, ease);
    if (kbTxt.id) g_glassEngine.drawTextureQuad(kbTxt.id, kbX + (kbW - kbTxt.w) * 0.5f, stY + (kbH - kbTxt.h) * 0.5f, (float)kbTxt.w, (float)kbTxt.h, fbW, fbH, ease);
    m_hits.push_back({kbX, stY, kbW, kbH, 1});

    if (m_capsLock) {
        const float cw = 104.f * scale;
        const float cx = kbX + kbW + 8.f * scale;
        SGLTex cBg = g_texCache.getSolidPill(static_cast<int>(cw), static_cast<int>(kbH), kbH * 0.5f, 0.96f, 0.65f, 0.14f, 0.30f, 0.50f);
        SGLTex cTxt = g_texCache.getText("Caps Lock On", "SF Pro Text Bold 8", 1.f, 0.90f, 0.65f, 0.98f, false);
        if (cBg.id) g_glassEngine.drawTextureQuad(cBg.id, cx, stY, cw, kbH, fbW, fbH, ease);
        if (cTxt.id) g_glassEngine.drawTextureQuad(cTxt.id, cx + (cw - cTxt.w) * 0.5f, stY + (kbH - cTxt.h) * 0.5f, (float)cTxt.w, (float)cTxt.h, fbW, fbH, ease);
    }

    // 4. Bottom Power Bar (Sleep | Restart | Shut Down)
    const float btnW = 114.f * scale, btnH = 34.f * scale, gap = 12.f * scale;
    const float totalW = btnW * 3.f + gap * 2.f;
    const float bx0 = (fbW - totalW) * 0.5f;
    const float by0 = fbH - btnH - 28.f * scale;

    struct SPwrBtn { int iconKind; const char* label; int hitKind; bool warn; };
    const SPwrBtn pwrBtns[3] = {
        {1, "Sleep", 2, false},
        {3, m_confirmPower == 1 ? "Confirm?" : "Restart", 3, m_confirmPower == 1},
        {4, m_confirmPower == 2 ? "Confirm?" : "Shut Down", 4, m_confirmPower == 2},
    };
    for (int i = 0; i < 3; ++i) {
        float bx = bx0 + i * (btnW + gap);
        SGLTex bBg = g_texCache.getSolidPill(static_cast<int>(btnW), static_cast<int>(btnH), btnH * 0.5f,
            pwrBtns[i].warn ? 0.92f : 1.f, pwrBtns[i].warn ? 0.24f : 1.f, pwrBtns[i].warn ? 0.24f : 1.f,
            pwrBtns[i].warn ? 0.72f : 0.14f, 0.20f);
        if (bBg.id) g_glassEngine.drawTextureQuad(bBg.id, bx, by0, btnW, btnH, fbW, fbH, ease);
        const int is = static_cast<int>(15.f * scale);
        SGLTex ico = g_texCache.getPowerIcon(pwrBtns[i].iconKind, is);
        SGLTex lbl = g_texCache.getText(pwrBtns[i].label, "SF Pro Text Medium 9", 1, 1, 1, 0.94f, false);
        float contentW = is + 7.f * scale + (lbl.id ? lbl.w : 0.f);
        float sx = bx + (btnW - contentW) * 0.5f;
        if (ico.id) g_glassEngine.drawTextureQuad(ico.id, sx, by0 + (btnH - is) * 0.5f, (float)is, (float)is, fbW, fbH, ease);
        if (lbl.id) g_glassEngine.drawTextureQuad(lbl.id, sx + is + 7.f * scale, by0 + (btnH - lbl.h) * 0.5f, (float)lbl.w, (float)lbl.h, fbW, fbH, ease);
        m_hits.push_back({bx, by0, btnW, btnH, pwrBtns[i].hitKind});
    }
}

bool CLockScreen::onMouseMove(float, float) {
    return m_locked.load();
}

bool CLockScreen::onMouseButton(float mx, float my, bool pressed) {
    if (!m_locked.load()) return false;
    if (!pressed) return true;

    for (const auto& h : m_hits) {
        if (mx >= h.x && mx <= h.x + h.w && my >= h.y && my <= h.y + h.h) {
            if (h.kind == 0) {
                submitPassword();
            } else if (h.kind == 1) {
                CSystemState::hyprDispatch("switchxkblayout", "all next");
            } else if (h.kind == 2) {
                m_confirmPower = 0;
                CSystemState::spawnDetached("systemctl suspend");
            } else if (h.kind == 3) {
                if (m_confirmPower == 1) CSystemState::spawnDetached("systemctl reboot");
                else m_confirmPower = 1;
            } else if (h.kind == 4) {
                if (m_confirmPower == 2) CSystemState::spawnDetached("systemctl poweroff");
                else m_confirmPower = 2;
            }
            return true;
        }
    }
    m_confirmPower = 0;
    return true;
}

bool CLockScreen::onKeyUtf8(uint32_t xkbSym, const std::string& utf8, bool ctrlHeld, bool superHeld, bool capsLockOn) {
    if (!m_locked.load()) return false;
    m_capsLock = capsLockOn;

    if (superHeld && xkbSym == XKB_KEY_space) {
        CSystemState::hyprDispatch("switchxkblayout", "all next");
        return true;
    }
    if (xkbSym == XKB_KEY_Return || xkbSym == XKB_KEY_KP_Enter) {
        submitPassword();
        return true;
    }
    if (xkbSym == XKB_KEY_Escape || (ctrlHeld && (xkbSym == XKB_KEY_u || xkbSym == XKB_KEY_U || xkbSym == XKB_KEY_BackSpace))) {
        std::lock_guard<std::mutex> lk(m_pwMtx);
        explicit_bzero(m_password.data(), m_password.size());
        m_password.clear();
        m_pwCharCount = 0;
        m_authError = false;
        return true;
    }
    if (xkbSym == XKB_KEY_BackSpace) {
        std::lock_guard<std::mutex> lk(m_pwMtx);
        if (!m_password.empty()) {
            while (!m_password.empty() && (static_cast<unsigned char>(m_password.back()) & 0xC0) == 0x80) {
                m_password.pop_back();
            }
            if (!m_password.empty()) m_password.pop_back();
            m_pwCharCount = std::max(0, m_pwCharCount - 1);
        }
        m_authError = false;
        return true;
    }
    if (!ctrlHeld && !superHeld && !utf8.empty()) {
        unsigned char c0 = static_cast<unsigned char>(utf8[0]);
        if (c0 >= 0x20 && c0 != 0x7F) {
            std::lock_guard<std::mutex> lk(m_pwMtx);
            if (m_password.size() + utf8.size() <= 128) {
                m_password += utf8;
                m_pwCharCount++;
                m_authError = false;
            }
        }
    }
    return true;
}
