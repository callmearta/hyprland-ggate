#include "WindowGlassDeco.hpp"
#include "LiquidGlassEngine.hpp"
#include "ShellOverlay.hpp"

#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowPresentation.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/render/OpenGL.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <algorithm>

std::vector<UP<IPassElement>> CWinGlassPassElement::draw(Render::CRenderContext& ctx) {
    if (auto sp = m_deco.lock()) {
        if (auto* glassDeco = dynamic_cast<CWindowGlassDeco*>(sp.get())) {
            glassDeco->renderPass(ctx, ctx.m_data.pMonitor.lock(), m_alpha);
        }
    }
    return {};
}

std::optional<CBox> CWinGlassPassElement::boundingBox(Render::CRenderContext& ctx) {
    auto sp = m_deco.lock();
    if (!sp) return std::nullopt;
    auto* glassDeco = dynamic_cast<CWindowGlassDeco*>(sp.get());
    if (!glassDeco) return std::nullopt;
    auto mon = ctx.m_data.pMonitor.lock();
    if (!mon) return std::nullopt;
    // Access via window through renderPass? Better: return std::nullopt if not needed, or compute from monitor
    return std::nullopt;
}

CWindowGlassDeco::CWindowGlassDeco(PHLWINDOW pWindow) : IHyprWindowDecoration(pWindow) {}

SDecorationPositioningInfo CWindowGlassDeco::getPositioningInfo() {
    SDecorationPositioningInfo info;
    info.policy = DECORATION_POSITION_ABSOLUTE;
    info.reserved = false;
    info.priority = 100;
    info.desiredExtents = {{0.0, 0.0}, {0.0, 0.0}};
    return info;
}

void CWindowGlassDeco::onPositioningReply(const SDecorationPositioningReply&) {}

eDecorationType CWindowGlassDeco::getDecorationType() { return DECORATION_CUSTOM; }
eDecorationLayer CWindowGlassDeco::getDecorationLayer() { return DECORATION_LAYER_UNDER; }
uint64_t CWindowGlassDeco::getDecorationFlags() { return DECORATION_NON_SOLID; }
std::string CWindowGlassDeco::getDisplayName() { return "GoldenGate27Glass"; }

void CWindowGlassDeco::updateWindow(PHLWINDOW) {}
void CWindowGlassDeco::damageEntire() {}

void CWindowGlassDeco::draw(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float const& a, const Render::SWindowRenderPresentation&) {
    auto w = owningWindow();
    if (!validMapped(w) || !pMonitor) return;
    CBox box = w->getWindowMainSurfaceBox();
    if (box.w >= pMonitor->m_size.x - 1.0 && box.h >= pMonitor->m_size.y - 1.0) {
        return;
    }
    Render::IHyprRenderer::addPassElement(ctx, makeUnique<CWinGlassPassElement>(self(), a));
}

void CWindowGlassDeco::renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float a) {
    auto w = owningWindow();
    if (!validMapped(w) || !pMonitor || !ctx.m_data.currentFB) return;

    CBox box = w->getWindowMainSurfaceBox();
    if (w->m_workspace) {
        box.translate(w->m_workspace->m_renderOffset->value());
    }

    const float scale = pMonitor->m_scale;
    const int fbW = static_cast<int>(pMonitor->m_pixelSize.x);
    const int fbH = static_cast<int>(pMonitor->m_pixelSize.y);
    const float bx = static_cast<float>((box.x - pMonitor->m_position.x) * scale);
    const float by = static_cast<float>((box.y - pMonitor->m_position.y) * scale);
    const float bw = static_cast<float>(box.w * scale);
    const float bh = static_cast<float>(box.h * scale);

    if (bw < 4.0f || bh < 4.0f) return;

    auto curFB = Hyprutils::Memory::dc<Render::GL::CGLFramebuffer*>(ctx.m_data.currentFB.get());
    if (!curFB || !g_glassEngine.captureBackdrop(curFB->getFBID(), fbW, fbH)) return;

    const float r = std::max(0.0f, w->presentation().rounding() * scale);
    const bool focused = (Desktop::focusState()->window() == w);

    SGlassParams gp;
    gp.x = bx;
    gp.y = by;
    gp.w = bw;
    gp.h = bh;
    gp.radii = {r, r, r, r};
    gp.tintColor = g_shellOverlay.m_cfg.darkMode
        ? std::array<float, 4>{0.14f, 0.16f, 0.22f, 1.0f}
        : std::array<float, 4>{0.95f, 0.96f, 0.99f, 1.0f};
    gp.bezel = 12.0f * scale;
    gp.thickness = 10.0f * scale;
    gp.ior = 1.44f;
    gp.dispersion = 0.025f;
    gp.frost = (focused ? 12.0f : 14.0f) * scale;
    gp.rim = focused ? 0.55f : 0.34f;
    gp.saturation = 1.25f;
    gp.tintAmount = focused ? 0.14f : 0.18f;
    gp.glassPad = 0.0f;
    gp.shadowAmt = 0.0f;
    gp.clear = 0.0f;
    gp.opacity = a;
    g_glassEngine.drawGlassCard(gp, fbW, fbH);
}
