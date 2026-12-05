#pragma once

#include <hyprland/src/render/decorations/IHyprWindowDecoration.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/helpers/signal/Signal.hpp>
#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <chrono>

class CGoldenGateDeco;

class CGGDecoPassElement : public IPassElement {
  public:
    CGGDecoPassElement(CGoldenGateDeco* deco, float alpha) : m_deco(deco), m_alpha(alpha) {}
    std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override;
    bool needsLiveBlur(Render::CRenderContext&) override { return false; }
    bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
    const char* passName() override { return "CGGDecoPassElement"; }
    ePassElementType type() override { return EK_CUSTOM; }
    std::optional<CBox> boundingBox(Render::CRenderContext&) override;

  private:
    CGoldenGateDeco* m_deco = nullptr;
    float m_alpha = 1.0f;
};

class CGoldenGateDeco : public IHyprWindowDecoration {
  public:
    explicit CGoldenGateDeco(PHLWINDOW pWindow);
    ~CGoldenGateDeco() override;

    SDecorationPositioningInfo getPositioningInfo() override;
    void onPositioningReply(const SDecorationPositioningReply& reply) override;
    void draw(Render::CRenderContext& ctx, PHLMONITOR, float const& a, const Render::SWindowRenderPresentation& presentation) override;
    eDecorationType getDecorationType() override;
    void updateWindow(PHLWINDOW) override;
    void damageEntire() override;
    eDecorationLayer getDecorationLayer() override;
    uint64_t getDecorationFlags() override;
    std::string getDisplayName() override;

    void renderPass(Render::CRenderContext& ctx, PHLMONITOR pMonitor, float a);
    CBox assignedBoxGlobal();
    PHLWINDOW getOwner() { return owningWindow(); }

    static inline bool s_enabled = true;

  private:
    void onMouseButton(Event::SCallbackInfo& info, IPointer::SButtonEvent e);
    void onMouseMove(Vector2D coords);
    bool inputIsValid();
    bool shouldHideForWindow(PHLWINDOW w);

    CBox m_assignedBox;
    bool m_hidden = false;
    bool m_dragging = false;
    bool m_dragPending = false;
    bool m_lightsHovered = false;
    std::chrono::steady_clock::time_point m_lastClick{};

    CHyprSignalListener m_mouseBtnListener;
    CHyprSignalListener m_mouseMoveListener;

    friend class CGGDecoPassElement;
};
