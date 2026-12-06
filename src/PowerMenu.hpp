#pragma once

#include <string>
#include <vector>
#include "ShellConfig.hpp"

enum class EPowerAction {
    None = -1,
    Lock = 0,
    Sleep = 1,
    Logout = 2,
    Reboot = 3,
    Shutdown = 4,
};

class CPowerMenu {
  public:
    void open();
    void openConfirm(EPowerAction action);
    void close();

    bool isOpen() const { return m_open; }
    bool isVisible() const { return m_open || m_animT > 0.005f; }
    bool isAnimating() const { return m_animating; }

    void tick(float dt);
    void draw(const SShellConfig& cfg, int fbW, int fbH, float scale);

    bool onMouseMove(float mx, float my);
    bool onMouseButton(float mx, float my, bool pressed);
    bool onKey(uint32_t xkbSym);

  private:
    struct SHit {
        float x, y, w, h;
        int kind; // 0=tile, 1=cancel, 2=confirm
        int idx;
    };

    void executeAction(EPowerAction act);

    bool m_open = false;
    bool m_animating = false;
    float m_animT = 0.0f;
    EPowerAction m_confirmAction = EPowerAction::None;
    int m_selectedIdx = 0;
    int m_hoveredIdx = -1;
    std::vector<SHit> m_hits;
};
