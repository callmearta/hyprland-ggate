#pragma once

#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/helpers/memory/Memory.hpp>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/render/decorations/IHyprWindowDecoration.hpp>
#include <hyprland/src/render/pass/PassElement.hpp>
#include <vector>

class CGoldenGateDeco;

class CGGDecoPassElement : public IPassElement {
  public:
    CGGDecoPassElement(WP<IHyprWindowDecoration> deco, float alpha) : m_deco(deco), m_alpha(alpha) {}
    std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override;
    bool needsLiveBlur(Render::CRenderContext&) override { return false; }
    bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
    const char* passName() override { return "CGGDecoPassElement"; }
    ePassElementType type() override { return EK_CUSTOM; }
    std::optional<CBox> boundingBox(Render::CRenderContext& ctx) override;

  private:
    WP<IHyprWindowDecoration> m_deco;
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
    CBox pillBoxGlobal() const;
    CBox maxPillBoxGlobal() const;
    PHLWINDOW getOwner() const { return owningWindow(); }

    static void attachToWindow(HANDLE handle, PHLWINDOW w);
    static void attachToAllWindows(HANDLE handle);
    static void detachAll(HANDLE handle);
    static void tickAll(float dt);
    static bool isAnyAnimating();
    static void onMouseMoveAll(Vector2D pos, bool blocked);
    static void onMouseButtonAll(Event::SCallbackInfo& info, IPointer::SButtonEvent e);

  private:
    static bool shouldShow(PHLWINDOW w);
    CBox basePillBoxGlobal() const;
    int hitButtonAt(Vector2D pos) const;
    bool pointInPill(Vector2D pos, float extraPad = 0.0f) const;

    float m_hoverT = 0.0f;
    float m_hoverV = 0.0f;
    float m_hoverAge = 0.0f;
    float m_revealT[3] = {0.0f, 0.0f, 0.0f};
    float m_revealV[3] = {0.0f, 0.0f, 0.0f};
    float m_btnHoverT[3] = {0.0f, 0.0f, 0.0f};
    float m_btnHoverV[3] = {0.0f, 0.0f, 0.0f};
    float m_pressT = 0.0f;
    float m_pressV = 0.0f;
    bool m_hovered = false;
    int m_hoveredBtn = -1;
    bool m_pressed = false;
    bool m_dragStarted = false;
    int m_pressedBtn = -1;
    Vector2D m_pressPos{-1000.0, -1000.0};
    Vector2D m_lastCursor{-1000.0, -1000.0};

    static std::vector<CGoldenGateDeco*> s_instances;
    static bool s_anyAnimating;
    static bool s_pointerActive;
};
