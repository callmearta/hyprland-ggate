#pragma once

#include <hyprland/src/render/decorations/IHyprWindowDecoration.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/helpers/memory/Memory.hpp>

class CWindowGlassDeco;

class CWinGlassPassElement : public IPassElement {
  public:
    CWinGlassPassElement(WP<IHyprWindowDecoration> deco, float alpha) : m_deco(deco), m_alpha(alpha) {}
    std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override;
    bool needsLiveBlur(Render::CRenderContext&) override { return false; }
    bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
    const char* passName() override { return "CWinGlassPassElement"; }
    ePassElementType type() override { return EK_CUSTOM; }
    std::optional<CBox> boundingBox(Render::CRenderContext& ctx) override;

  private:
    WP<IHyprWindowDecoration> m_deco;
    float m_alpha = 1.0f;
};

class CWindowGlassDeco : public IHyprWindowDecoration {
  public:
    explicit CWindowGlassDeco(PHLWINDOW pWindow);
    ~CWindowGlassDeco() override = default;

    SDecorationPositioningInfo getPositioningInfo() override;
    void onPositioningReply(const SDecorationPositioningReply& reply) override;
    void draw(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float const& a, const Render::SWindowRenderPresentation& presentation) override;
    eDecorationType getDecorationType() override;
    void updateWindow(PHLWINDOW pWindow) override;
    void damageEntire() override;
    eDecorationLayer getDecorationLayer() override;
    uint64_t getDecorationFlags() override;
    std::string getDisplayName() override;

    void renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float a);
    PHLWINDOW getOwner() const { return owningWindow(); }
};
