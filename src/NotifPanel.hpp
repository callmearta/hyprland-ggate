#pragma once

#include "NotifDaemon.hpp"
#include "ShellConfig.hpp"
#include "SystemState.hpp"
#include <unordered_map>
#include <vector>

class CNotifPanel {
  public:
    bool isOpen() const { return m_open; }
    bool isVisible() const { return m_animT > 0.005f; }
    bool isAnimating() const { return m_animating; }

    void open() { m_open = true; m_calMonthOffset = 0; m_calSlideT = 1.0f; m_calSlideDir = 0; }
    void close() { m_open = false; }
    void toggle() { m_open ? close() : open(); }

    void tick(float dt);
    void drawToasts(const SShellConfig& cfg, CNotifDaemon& daemon, int fbW, int fbH, float scale);
    void drawPanel(const SShellConfig& cfg, const SSystemSnapshot& snap, CNotifDaemon& daemon, int fbW, int fbH, float scale);

    bool onMouseMove(float mx, float my);
    bool onMouseButton(SShellConfig& cfg, CNotifDaemon& daemon, float mx, float my, bool pressed);
    bool onMouseAxis(float mx, float my, float delta);
    bool isHoveringInteractive(float mx, float my) const;

  private:
    struct SHit {
        float x, y, w, h;
        int kind; // 0=toast, 1=prevMonth, 2=nextMonth, 3=resetMonth, 4=dnd, 5=clearAll, 6=delNotif
        uint32_t id = 0;
    };

    struct SExitingNotif {
        SNotification notif;
        float t = 0.0f;
        float delay = 0.0f;
        float y = 0.0f;
    };

    bool m_open = false;
    float m_animT = 0.0f;
    bool m_animating = false;
    int m_calMonthOffset = 0;
    float m_calSlideT = 1.0f;
    int m_calSlideDir = 0;
    float m_listHCur = 110.0f;
    bool m_listHInit = false;
    float m_emptyAnimT = 1.0f;
    bool m_hadNotifs = false;
    float m_lastDt = 0.006f;
    float m_lastScale = 1.0f;
    float m_scrollY = 0.0f;
    float m_scrollTargetY = 0.0f;
    float m_maxScroll = 0.0f;
    float m_dndKnobT = 0.0f;
    uint32_t m_hoveredId = 0;
    float m_mouseX = -1000.f, m_mouseY = -1000.f;
    float m_panelX = 0.f, m_panelY = 0.f, m_panelW = 0.f, m_panelH = 0.f;
    std::vector<SHit> m_toastHits;
    std::vector<SHit> m_panelHits;
    std::vector<SExitingNotif> m_exiting;
    std::unordered_map<uint32_t, float> m_cardY;
};
