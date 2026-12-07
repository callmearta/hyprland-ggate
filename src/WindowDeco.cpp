#include "WindowDeco.hpp"
#include "CairoTex.hpp"
#include "LiquidGlassEngine.hpp"
#include "ShellOverlay.hpp"
#include "SystemState.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/ViewHitTester.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/pointer/cursor/CursorShapeOverrideController.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <linux/input-event-codes.h>
#include <algorithm>
#include <cctype>
#include <cmath>

namespace {

constexpr float kInsetY = 8.0f;
constexpr float kRestW = 54.0f;
constexpr float kRestH = 8.0f;
constexpr float kExpW = 98.0f;
constexpr float kExpH = 34.0f;
constexpr float kDotD = 16.5f;
constexpr float kDotGap = 11.0f;
constexpr float kStaggerSec = 0.035f;

bool stepSpring(float& x, float& v, float target, float response, float dampingRatio, float dt) {
    const float clampedDt = std::clamp(dt, 0.001f, 0.05f);
    const int steps = std::max(1, static_cast<int>(std::ceil(clampedDt / 0.002f)));
    const float h = clampedDt / static_cast<float>(steps);
    const float omega = 6.2831853f / std::max(0.05f, response);
    const float k = omega * omega;
    const float c = 2.0f * dampingRatio * omega;
    const float prevX = x;

    for (int i = 0; i < steps; ++i) {
        const float a = (target - x) * k - v * c;
        v += a * h;
        x += v * h;
    }

    if (std::abs(target - x) < 0.0015f && std::abs(v) < 0.004f) {
        x = target;
        v = 0.0f;
    }
    return std::abs(x - prevX) > 0.0005f;
}

bool isSpringActive(float x, float v, float target) {
    return std::abs(target - x) >= 0.0015f || std::abs(v) >= 0.004f;
}

void setPillPointerCursor(bool active) {
    if (Pointer::Cursor::overrideController) {
        if (active) {
            Pointer::Cursor::overrideController->setOverride("pointer", Pointer::Cursor::CURSOR_OVERRIDE_UNKNOWN);
        } else {
            Pointer::Cursor::overrideController->unsetOverride(Pointer::Cursor::CURSOR_OVERRIDE_UNKNOWN);
        }
    } else if (g_pHyprRenderer) {
        g_pHyprRenderer->setCursorFromName(active ? "pointer" : "left_ptr", true);
    }
}

} // namespace

std::vector<CGoldenGateDeco*> CGoldenGateDeco::s_instances;
bool CGoldenGateDeco::s_anyAnimating = false;
bool CGoldenGateDeco::s_pointerActive = false;

std::vector<UP<IPassElement>> CGGDecoPassElement::draw(Render::CRenderContext& ctx) {
    if (auto sp = m_deco.lock()) {
        if (auto* deco = dynamic_cast<CGoldenGateDeco*>(sp.get())) {
            deco->renderPass(ctx, ctx.m_data.pMonitor.lock(), m_alpha);
        }
    }
    return {};
}

std::optional<CBox> CGGDecoPassElement::boundingBox(Render::CRenderContext& ctx) {
    auto sp = m_deco.lock();
    if (!sp) return std::nullopt;
    auto* deco = dynamic_cast<CGoldenGateDeco*>(sp.get());
    if (!deco) return std::nullopt;
    auto mon = ctx.m_data.pMonitor.lock();
    if (!mon) return std::nullopt;
    CBox box = deco->maxPillBoxGlobal();
    if (box.w <= 0.0 || box.h <= 0.0) return std::nullopt;
    return box.translate(-mon->m_position).expand(52.0);
}

CGoldenGateDeco::CGoldenGateDeco(PHLWINDOW pWindow) : IHyprWindowDecoration(pWindow) {
    s_instances.push_back(this);
}

CGoldenGateDeco::~CGoldenGateDeco() {
    if (m_hovered && s_pointerActive) {
        setPillPointerCursor(false);
        s_pointerActive = false;
    }
    std::erase(s_instances, this);
}

SDecorationPositioningInfo CGoldenGateDeco::getPositioningInfo() {
    SDecorationPositioningInfo info;
    info.policy = DECORATION_POSITION_ABSOLUTE;
    info.reserved = false;
    info.priority = 100;
    info.desiredExtents = {{0.0, 0.0}, {0.0, 0.0}};
    return info;
}

void CGoldenGateDeco::onPositioningReply(const SDecorationPositioningReply&) {}

eDecorationType CGoldenGateDeco::getDecorationType() { return DECORATION_CUSTOM; }
eDecorationLayer CGoldenGateDeco::getDecorationLayer() { return DECORATION_LAYER_OVER; }
uint64_t CGoldenGateDeco::getDecorationFlags() { return DECORATION_ALLOWS_MOUSE_INPUT | DECORATION_NON_SOLID; }
std::string CGoldenGateDeco::getDisplayName() { return "GoldenGate27Pill"; }

void CGoldenGateDeco::updateWindow(PHLWINDOW) {
    damageEntire();
}

void CGoldenGateDeco::damageEntire() {
    if (!g_pHyprRenderer) return;
    CBox box = maxPillBoxGlobal();
    if (box.w > 0.0 && box.h > 0.0) {
        g_pHyprRenderer->damageBox(box.expand(52.0));
    }
}

bool CGoldenGateDeco::shouldShow(PHLWINDOW w) {
    if (!g_shellOverlay.m_cfg.winTrafficPill || !validMapped(w)) return false;
    if (!w->m_ruleApplicator || !w->m_ruleApplicator->decorate().valueOrDefault()) return false;
    if (Fullscreen::controller() && Fullscreen::controller()->isFullscreen(w, Fullscreen::FSMODE_FULLSCREEN)) return false;

    const CBox box = w->getWindowMainSurfaceBox();
    if (box.w < 140.0 || box.h < 72.0) return false;

    std::string cls = w->metadata().appID();
    for (char& c : cls) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (cls.find("vicinae") != std::string::npos || cls.find("rofi") != std::string::npos ||
        cls.find("wofi") != std::string::npos || cls.find("slurp") != std::string::npos ||
        cls.find("flameshot") != std::string::npos || cls.find("xwaylandvideobridge") != std::string::npos ||
        cls.find("goldengate-capture") != std::string::npos) {
        return false;
    }
    return true;
}

CBox CGoldenGateDeco::basePillBoxGlobal() const {
    auto w = owningWindow();
    if (!validMapped(w)) return {};
    CBox box = w->getWindowMainSurfaceBox();
    if (w->m_workspace) {
        box.translate(w->m_workspace->m_renderOffset->value());
    }
    const double cx = box.x + box.w * 0.5;
    return {cx - kRestW * 0.5, box.y + kInsetY, kRestW, kRestH};
}

CBox CGoldenGateDeco::maxPillBoxGlobal() const {
    auto w = owningWindow();
    if (!validMapped(w)) return {};
    CBox box = w->getWindowMainSurfaceBox();
    if (w->m_workspace) {
        box.translate(w->m_workspace->m_renderOffset->value());
    }
    const double cx = box.x + box.w * 0.5;
    return {cx - kExpW * 0.5, box.y + kInsetY, kExpW, kExpH};
}

CBox CGoldenGateDeco::pillBoxGlobal() const {
    CBox base = basePillBoxGlobal();
    if (base.w <= 0.0 || base.h <= 0.0) return {};
    const double cx = base.x + base.w * 0.5;
    const float curW = std::max(20.0f, kRestW + (kExpW - kRestW) * m_hoverT);
    const float curH = std::max(6.0f, kRestH + (kExpH - kRestH) * m_hoverT);
    return {cx - curW * 0.5, base.y, curW, curH};
}

bool CGoldenGateDeco::pointInPill(Vector2D pos, float extraPad) const {
    CBox box = pillBoxGlobal();
    if (box.w <= 0.0 || box.h <= 0.0) return false;
    if (!m_hovered) {
        return pos.x >= box.x - 12.0 && pos.x <= box.x + box.w + 12.0 &&
               pos.y >= box.y - 8.0 && pos.y <= box.y + box.h + 12.0;
    }
    return pos.x >= box.x - extraPad && pos.x <= box.x + box.w + extraPad &&
           pos.y >= box.y - extraPad && pos.y <= box.y + box.h + extraPad;
}

int CGoldenGateDeco::hitButtonAt(Vector2D pos) const {
    if (m_hoverT < 0.35f) return -1;
    CBox box = pillBoxGlobal();
    if (box.w <= 0.0 || box.h <= 0.0) return -1;
    if (pos.x < box.x || pos.x > box.x + box.w || pos.y < box.y || pos.y > box.y + box.h) return -1;

    const double cy = box.y + box.h * 0.5;
    const double hitR = kDotD * 0.65;
    for (int i = 0; i < 3; ++i) {
        const double cx = box.x + box.w * 0.5 + (i - 1) * (kDotD + kDotGap);
        const double dx = pos.x - cx;
        const double dy = pos.y - cy;
        if (dx * dx + dy * dy <= hitR * hitR) return i;
    }
    return -1;
}

void CGoldenGateDeco::draw(Render::CRenderContext& ctx, PHLMONITOR, float const& a, const Render::SWindowRenderPresentation&) {
    auto w = owningWindow();
    if (!shouldShow(w)) return;
    Render::IHyprRenderer::addPassElement(ctx, makeUnique<CGGDecoPassElement>(self(), a));
}

void CGoldenGateDeco::renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float a) {
    auto w = owningWindow();
    if (!shouldShow(w) || !pMonitor || !ctx.m_data.currentFB) return;

    const CBox boxG = pillBoxGlobal();
    if (boxG.w < 4.0 || boxG.h < 4.0) return;

    const float scale = pMonitor->m_scale;
    const int fbW = static_cast<int>(pMonitor->m_pixelSize.x);
    const int fbH = static_cast<int>(pMonitor->m_pixelSize.y);
    const float px = static_cast<float>((boxG.x - pMonitor->m_position.x) * scale);
    const float py = static_cast<float>((boxG.y - pMonitor->m_position.y) * scale);
    const float pw = static_cast<float>(boxG.w * scale);
    const float ph = static_cast<float>(boxG.h * scale);

    auto curFB = Hyprutils::Memory::dc<Render::GL::CGLFramebuffer*>(ctx.m_data.currentFB.get());
    const int pad = static_cast<int>(std::ceil(36.0f * scale));
    const int rx = std::max(0, static_cast<int>(std::floor(px)) - pad);
    const int ry = std::max(0, static_cast<int>(std::floor(py)) - pad);
    const int rx2 = std::min(fbW, static_cast<int>(std::ceil(px + pw)) + pad);
    const int ry2 = std::min(fbH, static_cast<int>(std::ceil(py + ph)) + pad);
    if (!curFB || !g_glassEngine.captureBackdropRegion(curFB->getFBID(), fbW, fbH, rx, ry, rx2 - rx, ry2 - ry)) return;
    if (!g_glassEngine.beginFrame(fbW, fbH)) return;

    const float hoverClamped = std::clamp(m_hoverT, 0.0f, 1.0f);
    const auto& cfg = g_shellOverlay.m_cfg;
    const float logicalH = ph / std::max(0.1f, scale);

    // 1. Subtle high-blurred ambient shadow (50% reduced opacity)
    const float baseShAlpha = a * (cfg.darkMode ? (0.075f + 0.03f * hoverClamped) : (0.045f + 0.025f * hoverClamped));
    if (hoverClamped < 0.99f) {
        const int rw = std::max(1, static_cast<int>(std::round(kRestW * scale)));
        const int rh = std::max(1, static_cast<int>(std::round(kRestH * scale)));
        const int rpad = std::max(6, static_cast<int>(std::round(18.0f * scale)));
        SGLTex shRest = g_texCache.getSoftShadowPill(rw, rh, rh * 0.5f, 7.0f * scale, rpad);
        if (shRest.id) {
            const float sx = px + pw * 0.5f - shRest.w * 0.5f;
            const float sy = py + ph * 0.5f - shRest.h * 0.5f + (2.0f + 2.0f * hoverClamped) * scale;
            g_glassEngine.drawTextureQuad(shRest.id, sx, sy, static_cast<float>(shRest.w), static_cast<float>(shRest.h), fbW, fbH, baseShAlpha * (1.0f - hoverClamped));
        }
    }
    if (hoverClamped > 0.01f) {
        const int ew = std::max(1, static_cast<int>(std::round(kExpW * scale)));
        const int eh = std::max(1, static_cast<int>(std::round(kExpH * scale)));
        const int epad = std::max(8, static_cast<int>(std::round(28.0f * scale)));
        SGLTex shExp = g_texCache.getSoftShadowPill(ew, eh, eh * 0.5f, 11.0f * scale, epad);
        if (shExp.id) {
            const float sx = px + pw * 0.5f - shExp.w * 0.5f;
            const float sy = py + ph * 0.5f - shExp.h * 0.5f + (2.0f + 2.0f * hoverClamped) * scale;
            g_glassEngine.drawTextureQuad(shExp.id, sx, sy, static_cast<float>(shExp.w), static_cast<float>(shExp.h), fbW, fbH, baseShAlpha * hoverClamped);
        }
    }

    // 2. Liquid Glass pill
    SGlassParams gp;
    gp.x = px;
    gp.y = py;
    gp.w = pw;
    gp.h = ph;
    const float rad = ph * 0.5f;
    gp.radii = {rad, rad, rad, rad};
    const auto expTint = cfg.tintRgb();
    const float expTintAmt = std::clamp(cfg.glassTint, 0.14f, 0.28f);
    gp.tintColor = {
        1.00f + (expTint[0] - 1.00f) * hoverClamped,
        1.00f + (expTint[1] - 1.00f) * hoverClamped,
        1.00f + (expTint[2] - 1.00f) * hoverClamped,
        1.0f
    };
    gp.tintAmount = 0.42f + (expTintAmt - 0.42f) * hoverClamped;
    gp.bezel = std::min(cfg.glassBezel, std::max(2.5f, logicalH * 0.24f)) * scale;
    gp.thickness = std::min(cfg.glassThickness, std::max(3.0f, logicalH * 0.28f)) * scale;
    gp.ior = cfg.glassIor;
    gp.dispersion = cfg.glassDispersion;
    gp.frost = std::min(cfg.glassFrost, 10.0f) * scale;
    gp.rim = std::max(cfg.glassRim, 0.72f - 0.14f * hoverClamped);
    gp.saturation = cfg.glassSaturation;
    gp.glassPad = 10.0f * scale;
    gp.shadowAmt = 0.06f;
    gp.hover = hoverClamped;
    gp.motion = std::clamp(std::abs(m_hoverV) * 0.07f, 0.0f, 0.30f);
    gp.energy = std::clamp(hoverClamped * 0.20f, 0.0f, 0.22f);
    gp.cursorX = static_cast<float>((m_lastCursor.x - pMonitor->m_position.x) * scale) - px;
    gp.cursorY = static_cast<float>((m_lastCursor.y - pMonitor->m_position.y) * scale) - py;
    gp.clear = 0.0f;
    gp.opacity = a;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);

    if (hoverClamped < 0.99f) {
        SGLTex whitePill = g_texCache.getSolidPill(
            std::max(1, static_cast<int>(std::round(kRestW * scale))),
            std::max(1, static_cast<int>(std::round(kRestH * scale))),
            kRestH * 0.5f * scale, 1.0f, 1.0f, 1.0f, 1.0f);
        if (whitePill.id) {
            g_glassEngine.drawTextureQuad(whitePill.id, px, py, pw, ph, fbW, fbH, a * 0.52f * (1.0f - hoverClamped));
        }
    }

    // 3. Staggered macOS traffic lights (emerge from bottom + fade + unblur)
    bool anyReveal = false;
    for (int i = 0; i < 3; ++i) {
        if (m_revealT[i] > 0.01f) { anyReveal = true; break; }
    }
    if (anyReveal) {
        g_glassEngine.pushClip(static_cast<int>(std::floor(px)), static_cast<int>(std::floor(py)),
                               static_cast<int>(std::ceil(pw)), static_cast<int>(std::ceil(ph)));
        const int texPx = std::max(32, static_cast<int>(std::round(kDotD * 1.12f * scale * 2.0f)));
        for (int i = 0; i < 3; ++i) {
            const float rt = std::clamp(m_revealT[i], 0.0f, 1.0f);
            if (rt <= 0.01f) continue;

            const float cx = px + pw * 0.5f + (i - 1) * (kDotD + kDotGap) * scale * (0.80f + 0.20f * rt);
            const float cy = py + ph * 0.5f + (1.0f - m_revealT[i]) * (12.0f * scale);
            const float pressScale = (m_pressedBtn == i) ? (1.0f - 0.10f * std::clamp(m_pressT, 0.0f, 1.0f)) : 1.0f;
            const float ds = kDotD * scale * (0.82f + 0.18f * m_revealT[i]) * (1.0f + 0.10f * m_btnHoverT[i]) * pressScale;
            const float dotAlpha = a * rt * ((m_pressed && m_pressedBtn == i) ? 0.72f : 1.0f);
            const bool showGlyphs = (rt > 0.55f);

            const float blurPos = (1.0f - rt) * 4.0f;
            const int b0 = std::clamp(static_cast<int>(std::floor(blurPos)), 0, 4);
            const int b1 = std::min(4, b0 + 1);
            const float frac = blurPos - static_cast<float>(b0);

            SGLTex t0 = g_texCache.getTrafficLightBlurred(i, true, showGlyphs, texPx, b0);
            if (t0.id) {
                const float quadS = ds * (static_cast<float>(t0.w) / static_cast<float>(texPx));
                const float qx = cx - quadS * 0.5f;
                const float qy = cy - quadS * 0.5f;
                g_glassEngine.drawTextureQuad(t0.id, qx, qy, quadS, quadS, fbW, fbH, dotAlpha * (1.0f - frac));
                if (frac > 0.02f && b1 != b0) {
                    SGLTex t1 = g_texCache.getTrafficLightBlurred(i, true, showGlyphs, texPx, b1);
                    if (t1.id) {
                        g_glassEngine.drawTextureQuad(t1.id, qx, qy, quadS, quadS, fbW, fbH, dotAlpha * frac);
                    }
                }
            }
        }
        g_glassEngine.popClip();
    }

    g_glassEngine.endFrame();
}

void CGoldenGateDeco::attachToWindow(HANDLE handle, PHLWINDOW w) {
    if (!handle || !w) return;
    for (const auto& d : w->presentation().decorations()) {
        if (dynamic_cast<CGoldenGateDeco*>(d.get())) return;
    }
    HyprlandAPI::addWindowDecoration(handle, w, makeShared<CGoldenGateDeco>(w));
}

void CGoldenGateDeco::attachToAllWindows(HANDLE handle) {
    if (!handle || !Desktop::windowState()) return;
    for (const auto& w : Desktop::windowState()->windows()) {
        attachToWindow(handle, w);
    }
}

void CGoldenGateDeco::detachAll(HANDLE handle) {
    if (!handle) return;
    if (s_pointerActive) {
        setPillPointerCursor(false);
        s_pointerActive = false;
    }
    auto copy = s_instances;
    for (auto* d : copy) {
        HyprlandAPI::removeWindowDecoration(handle, d);
    }
}

void CGoldenGateDeco::tickAll(float dt) {
    s_anyAnimating = false;
    for (auto* d : s_instances) {
        bool changed = false;
        const float targetH = d->m_hovered ? 1.0f : 0.0f;
        const float respH = (targetH > 0.5f) ? 0.34f : 0.28f;
        const float dampH = (targetH > 0.5f) ? 0.78f : 0.88f;
        if (stepSpring(d->m_hoverT, d->m_hoverV, targetH, respH, dampH, dt)) {
            changed = true;
        }
        if (isSpringActive(d->m_hoverT, d->m_hoverV, targetH)) s_anyAnimating = true;

        if (d->m_hovered) {
            d->m_hoverAge = std::min(1.0f, d->m_hoverAge + dt);
            if (d->m_hoverAge < 2.0f * kStaggerSec + 0.02f) s_anyAnimating = true;
        } else {
            d->m_hoverAge = 0.0f;
        }

        for (int i = 0; i < 3; ++i) {
            const float targetR = (d->m_hovered && d->m_hoverAge >= static_cast<float>(i) * kStaggerSec) ? 1.0f : 0.0f;
            const float respR = (targetR > 0.5f) ? 0.28f : 0.16f;
            const float dampR = (targetR > 0.5f) ? 0.82f : 0.92f;
            if (stepSpring(d->m_revealT[i], d->m_revealV[i], targetR, respR, dampR, dt)) {
                changed = true;
            }
            if (isSpringActive(d->m_revealT[i], d->m_revealV[i], targetR)) s_anyAnimating = true;

            const float targetB = (d->m_hovered && d->m_hoveredBtn == i) ? 1.0f : 0.0f;
            if (stepSpring(d->m_btnHoverT[i], d->m_btnHoverV[i], targetB, 0.22f, 0.76f, dt)) {
                changed = true;
            }
            if (isSpringActive(d->m_btnHoverT[i], d->m_btnHoverV[i], targetB)) s_anyAnimating = true;
        }

        const float targetP = (d->m_pressed && d->m_pressedBtn >= 0) ? 1.0f : 0.0f;
        if (stepSpring(d->m_pressT, d->m_pressV, targetP, 0.16f, 0.85f, dt)) {
            changed = true;
        }
        if (isSpringActive(d->m_pressT, d->m_pressV, targetP)) s_anyAnimating = true;

        if (changed) d->damageEntire();
    }
}

bool CGoldenGateDeco::isAnyAnimating() {
    return s_anyAnimating;
}

void CGoldenGateDeco::onMouseMoveAll(Vector2D pos, bool blocked) {
    PHLWINDOW topWin = nullptr;
    if (!blocked && Desktop::viewState()) {
        Desktop::CViewHitTester hitTester{*Desktop::viewState()};
        topWin = hitTester.windowAt(pos, Desktop::View::RESERVED_EXTENTS | Desktop::View::INPUT_EXTENTS | Desktop::View::ALLOW_FLOATING);
    }

    bool anyHovered = false;
    for (auto* d : s_instances) {
        auto w = d->owningWindow();
        if (d->m_pressed && !d->m_dragStarted && validMapped(w)) {
            const double dx = pos.x - d->m_pressPos.x;
            const double dy = pos.y - d->m_pressPos.y;
            if (dx * dx + dy * dy >= 36.0) {
                d->m_dragStarted = true;
                d->m_pressedBtn = -1;
                if (Desktop::focusState() && Desktop::focusState()->window() != w) {
                    Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
                }
                if (w->isFloating() && Desktop::windowState()) Desktop::windowState()->raise(w);
                CSystemState::spawnDetached("hyprctl dispatch movewindow");
            }
        }

        const bool nextHovered = (!blocked && w && w == topWin && shouldShow(w) && d->pointInPill(pos, 4.0f));
        const int nextBtn = nextHovered ? d->hitButtonAt(pos) : -1;
        if (nextHovered) {
            d->m_lastCursor = pos;
            anyHovered = true;
        }
        if (nextHovered != d->m_hovered || nextBtn != d->m_hoveredBtn) {
            d->m_hovered = nextHovered;
            d->m_hoveredBtn = nextBtn;
            d->damageEntire();
        }
    }

    if (anyHovered && !s_pointerActive) {
        setPillPointerCursor(true);
        s_pointerActive = true;
    } else if (!anyHovered && s_pointerActive) {
        setPillPointerCursor(false);
        s_pointerActive = false;
    }
}

void CGoldenGateDeco::onMouseButtonAll(Event::SCallbackInfo& info, IPointer::SButtonEvent e) {
    if (e.button != BTN_LEFT) return;
    const Vector2D pos = g_pInputManager ? g_pInputManager->getMouseCoordsInternal() : Vector2D{-1000.0, -1000.0};

    if (e.state != WL_POINTER_BUTTON_STATE_PRESSED) {
        for (auto* d : s_instances) {
            if (!d->m_pressed) continue;
            info.cancelled = true;
            auto w = d->owningWindow();
            if (!d->m_dragStarted && d->m_pressedBtn >= 0 && d->hitButtonAt(pos) == d->m_pressedBtn && validMapped(w)) {
                if (d->m_pressedBtn == 0) {
                    w->sendClose();
                } else if (d->m_pressedBtn == 1) {
                    CSystemState::spawnDetached("hyprctl dispatch movetoworkspacesilent special:minimized");
                } else if (d->m_pressedBtn == 2) {
                    CSystemState::spawnDetached("hyprctl dispatch fullscreen 1");
                }
            }
            d->m_pressed = false;
            d->m_dragStarted = false;
            d->m_pressedBtn = -1;
            d->damageEntire();
        }
        return;
    }

    if (!Desktop::viewState()) return;
    Desktop::CViewHitTester hitTester{*Desktop::viewState()};
    const auto topWin = hitTester.windowAt(pos, Desktop::View::RESERVED_EXTENTS | Desktop::View::INPUT_EXTENTS | Desktop::View::ALLOW_FLOATING);
    for (auto* d : s_instances) {
        auto w = d->owningWindow();
        if (!w || w != topWin || !shouldShow(w) || !d->pointInPill(pos)) continue;
        if (Desktop::focusState() && Desktop::focusState()->window() != w) {
            Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
        }
        if (w->isFloating() && Desktop::windowState()) Desktop::windowState()->raise(w);
        info.cancelled = true;
        d->m_pressed = true;
        d->m_dragStarted = false;
        d->m_pressPos = pos;
        d->m_pressedBtn = d->hitButtonAt(pos);
        d->damageEntire();
        return;
    }
}
