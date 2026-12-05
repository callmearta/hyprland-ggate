#include "WindowDeco.hpp"
#include "LiquidGlassEngine.hpp"
#include "CairoTex.hpp"
#include "SystemState.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/ViewHitTester.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <algorithm>
#include <cctype>

static constexpr double kTitlebarH = 32.0;

std::vector<UP<IPassElement>> CGGDecoPassElement::draw(Render::CRenderContext& ctx) {
    if (m_deco) m_deco->renderPass(ctx, ctx.m_data.pMonitor.lock(), m_alpha);
    return {};
}

std::optional<CBox> CGGDecoPassElement::boundingBox(Render::CRenderContext& ctx) {
    if (!m_deco) return std::nullopt;
    auto mon = ctx.m_data.pMonitor.lock();
    if (!mon) return std::nullopt;
    return m_deco->assignedBoxGlobal().translate(-mon->m_position).expand(12);
}

CGoldenGateDeco::CGoldenGateDeco(PHLWINDOW pWindow) : IHyprWindowDecoration(pWindow) {
    if (auto mon = pWindow->m_monitor.lock()) mon->m_scheduledRecalc = true;
    m_mouseBtnListener = Event::bus()->m_events.input.mouse.button.listen([this](IPointer::SButtonEvent e, Event::SCallbackInfo& info) {
        onMouseButton(info, e);
    });
    m_mouseMoveListener = Event::bus()->m_events.input.mouse.move.listen([this](Vector2D c, Event::SCallbackInfo&) {
        onMouseMove(c);
    });
}

CGoldenGateDeco::~CGoldenGateDeco() = default;

bool CGoldenGateDeco::shouldHideForWindow(PHLWINDOW w) {
    if (!s_enabled || !w) return true;
    std::string cls = w->metadata().appID();
    for (char& c : cls) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // Skip CSD browsers/Electron apps that draw their own integrated macOS-style tab bar
    if (cls.find("chrome") != std::string::npos || cls.find("chromium") != std::string::npos ||
        cls.find("antigravity") != std::string::npos || cls.find("firefox") != std::string::npos) {
        return true;
    }
    return false;
}

SDecorationPositioningInfo CGoldenGateDeco::getPositioningInfo() {
    auto w = owningWindow();
    m_hidden = shouldHideForWindow(w);
    SDecorationPositioningInfo info;
    info.policy = m_hidden ? DECORATION_POSITION_ABSOLUTE : DECORATION_POSITION_STICKY;
    info.edges = DECORATION_EDGE_TOP;
    info.priority = 5000;
    info.reserved = true;
    info.desiredExtents = {{0.0, m_hidden ? 0.0 : kTitlebarH}, {0.0, 0.0}};
    return info;
}

void CGoldenGateDeco::onPositioningReply(const SDecorationPositioningReply& reply) {
    m_assignedBox = reply.assignedGeometry;
}

eDecorationType CGoldenGateDeco::getDecorationType() { return DECORATION_CUSTOM; }
eDecorationLayer CGoldenGateDeco::getDecorationLayer() { return DECORATION_LAYER_UNDER; }
uint64_t CGoldenGateDeco::getDecorationFlags() { return DECORATION_ALLOWS_MOUSE_INPUT | DECORATION_PART_OF_MAIN_WINDOW; }
std::string CGoldenGateDeco::getDisplayName() { return "GoldenGate27"; }

void CGoldenGateDeco::updateWindow(PHLWINDOW w) {
    bool nextHidden = shouldHideForWindow(w);
    if (nextHidden != m_hidden) {
        m_hidden = nextHidden;
        g_pDecorationPositioner->repositionDeco(this);
    }
    damageEntire();
}

void CGoldenGateDeco::damageEntire() {
    g_pHyprRenderer->damageBox(assignedBoxGlobal());
}

CBox CGoldenGateDeco::assignedBoxGlobal() {
    auto w = owningWindow();
    if (!validMapped(w)) return {};
    CBox box = m_assignedBox;
    box.translate(g_pDecorationPositioner->getEdgeDefinedPoint(DECORATION_EDGE_TOP, w));
    if (w->m_workspace && !false) box.translate(w->m_workspace->m_renderOffset->value());
    return box;
}

void CGoldenGateDeco::draw(Render::CRenderContext& ctx, PHLMONITOR, float const& a, const Render::SWindowRenderPresentation&) {
    auto w = owningWindow();
    if (m_hidden || !validMapped(w) || !s_enabled) return;
    if (!w->m_ruleApplicator->decorate().valueOrDefault()) return;
    Render::IHyprRenderer::addPassElement(ctx, makeUnique<CGGDecoPassElement>(this, a));
}

void CGoldenGateDeco::renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float a) {
    auto w = owningWindow();
    if (!validMapped(w) || !pMonitor || !ctx.m_data.currentFB) return;

    const auto boxG = assignedBoxGlobal();
    if (boxG.w < 1 || boxG.h < 1) return;

    const float scale = pMonitor->m_scale;
    const int fbW = static_cast<int>(pMonitor->m_pixelSize.x);
    const int fbH = static_cast<int>(pMonitor->m_pixelSize.y);
    const float bx = static_cast<float>((boxG.x - pMonitor->m_position.x) * scale);
    const float by = static_cast<float>((boxG.y - pMonitor->m_position.y) * scale);
    const float bw = static_cast<float>(boxG.w * scale);
    const float bh = static_cast<float>(kTitlebarH * scale);
    const float r = static_cast<float>(16.0 * scale);

    auto curFB = Hyprutils::Memory::dc<Render::GL::CGLFramebuffer*>(ctx.m_data.currentFB.get());
    if (curFB && g_glassEngine.captureBackdrop(curFB->getFBID(), fbW, fbH)) {
        SGlassParams gp;
        gp.x = bx;
        gp.y = by;
        gp.w = bw;
        gp.h = bh + r; // overlap top rounding slightly
        gp.radii = {r, r, 0.f, 0.f};
        gp.tintColor = {0.11f, 0.11f, 0.13f, 1.0f};
        gp.tintAmount = 0.62f;
        gp.ior = 1.35f;
        gp.dispersion = 0.04f;
        gp.frost = 5.2f;
        gp.rim = 0.42f;
        gp.saturation = 1.15f;
        gp.glassPad = 0.f;
        gp.shadowAmt = 0.f;
        gp.clear = 0.f;
        gp.opacity = a;
        g_glassEngine.drawGlassCard(gp, fbW, fbH);
    }

    const bool focused = (Desktop::focusState()->window() == w);
    const int tlSize = static_cast<int>(std::round(12.0f * scale));
    const float tlGap = 8.0f * scale;
    const float tlStartX = bx + 14.0f * scale;
    const float tlY = by + (bh - tlSize) * 0.5f;

    for (int i = 0; i < 3; ++i) {
        SGLTex tl = g_texCache.getTrafficLight(i, focused, m_lightsHovered, tlSize);
        if (tl.id) {
            g_glassEngine.drawTextureQuad(tl.id, tlStartX + i * (tlSize + tlGap), tlY, static_cast<float>(tl.w), static_cast<float>(tl.h), fbW, fbH, a);
        }
    }

    if (!w->metadata().title().empty() && bw > 180.f * scale) {
        SGLTex titleTex = g_texCache.getText(w->metadata().title(), "SF Pro Text Medium 10", 1.f, 1.f, 1.f, focused ? 0.92f : 0.55f, false);
        if (titleTex.id) {
            float maxTW = bw - 140.f * scale;
            float tw = std::min(static_cast<float>(titleTex.w), maxTW);
            float tx = bx + (bw - tw) * 0.5f;
            float ty = by + (bh - titleTex.h) * 0.5f;
            g_glassEngine.drawTextureQuad(titleTex.id, tx, ty, tw, static_cast<float>(titleTex.h), fbW, fbH, a);
        }
    }
}

bool CGoldenGateDeco::inputIsValid() {
    auto w = owningWindow();
    if (m_hidden || !validMapped(w)) return false;
    if (g_pSeatManager->m_seatGrab && !g_pSeatManager->m_seatGrab->accepts(w->wlSurface()->resource())) return false;
    const auto mouse = g_pInputManager->getMouseCoordsInternal();
    Desktop::CViewHitTester hitTester{*Desktop::viewState()};
    const auto winAt = hitTester.windowAt(mouse, Desktop::View::RESERVED_EXTENTS | Desktop::View::INPUT_EXTENTS | Desktop::View::ALLOW_FLOATING);
    return (winAt == w || w == Desktop::focusState()->window());
}

void CGoldenGateDeco::onMouseMove(Vector2D coords) {
    const auto box = assignedBoxGlobal();
    bool inLights = (coords.x >= box.x + 8 && coords.x <= box.x + 76 && coords.y >= box.y && coords.y <= box.y + kTitlebarH);
    if (inLights != m_lightsHovered) {
        m_lightsHovered = inLights;
        damageEntire();
    }
    if (m_dragPending && validMapped(owningWindow())) {
        m_dragPending = false;
        m_dragging = true;
        CSystemState::spawnDetached("hyprctl dispatch movewindow");
    }
}

void CGoldenGateDeco::onMouseButton(Event::SCallbackInfo& info, IPointer::SButtonEvent e) {
    if (!inputIsValid()) return;
    if (e.state != WL_POINTER_BUTTON_STATE_PRESSED) {
        if (m_dragging) {
            
            m_dragging = false;
        }
        m_dragPending = false;
        return;
    }

    const auto mouse = g_pInputManager->getMouseCoordsInternal();
    const auto box = assignedBoxGlobal();
    if (mouse.x < box.x || mouse.x > box.x + box.w || mouse.y < box.y || mouse.y > box.y + kTitlebarH) return;

    auto w = owningWindow();
    if (Desktop::focusState()->window() != w) Desktop::focusState()->fullWindowFocus(w, Desktop::FOCUS_REASON_CLICK);
    if (w->isFloating()) Desktop::windowState()->raise(w);
    info.cancelled = true;

    // Check traffic lights (left 14px, 12px each, 8px gap)
    const double lx = mouse.x - box.x;
    if (lx >= 10.0 && lx <= 28.0) {
        CSystemState::spawnDetached("hyprctl dispatch killactive");
        return;
    }
    if (lx >= 30.0 && lx <= 48.0) {
        CSystemState::spawnDetached("hyprctl dispatch movetoworkspacesilent special:minimized");
        return;
    }
    if (lx >= 50.0 && lx <= 68.0) {
        CSystemState::spawnDetached("hyprctl dispatch fullscreen 1");
        return;
    }

    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastClick).count() < 350) {
        CSystemState::spawnDetached("hyprctl dispatch fullscreen 1");
        m_dragPending = false;
    } else {
        m_lastClick = now;
        m_dragPending = true;
    }
}
