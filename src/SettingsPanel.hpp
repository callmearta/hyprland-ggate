#pragma once

#include "ShellConfig.hpp"
#include "SystemState.hpp"
#include <string>
#include <unordered_map>
#include <vector>

class CSettingsPanel {
  public:
    bool isOpen() const { return m_open; }
    bool isVisible() const { return m_animT > 0.005f; }
    bool isAnimating() const { return m_animating; }
    int activeTab() const { return m_tab; }

    void open() { m_open = true; }
    void openTab(int tab) {
        m_tab = std::clamp(tab, 0, 9);
        m_scrollY = 0.0f;
        m_scrollTargetY = 0.0f;
        m_tabFadeT = 0.0f;
        m_openDropId = -1;
        m_confirmPower = 0;
        m_open = true;
    }
    void close() { m_open = false; m_dragSliderIdx = -1; m_openDropId = -1; m_confirmPower = 0; }
    void toggle() { m_open ? close() : open(); }

    void tick(float dt);
    void draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale);

    bool onMouseMove(SShellConfig& cfg, float mx, float my);
    bool onMouseButton(SShellConfig& cfg, const SSystemSnapshot& snap, float mx, float my, bool pressed);
    bool onMouseAxis(float mx, float my, float delta);

  private:
    struct SControlHit {
        float x, y, w, h;
        int kind; // 0=tab, 1=close, 2=slider, 3=toggle, 4=button, 5=dropdown, 6=dropItem
        int idx;
        float minV = 0.f, maxV = 1.f;
    };

    struct SDropdownState {
        int id = -1;
        float x = 0.f, y = 0.f, w = 0.f;
        int activeIdx = 0;
        std::vector<std::string> items;
    };

    bool m_open = false;
    int m_tab = 0; // 0=Network, 1=Bluetooth, 2=Sound, 3=Display, 4=Input, 5=Liquid Glass, 6=Dock, 7=Top Bar, 8=Background, 9=Power & About
    int m_bgPage = 0;
    int m_confirmPower = 0;
    float m_scrollY = 0.0f;
    float m_scrollTargetY = 0.0f;
    float m_maxScroll = 0.0f;
    float m_animT = 0.0f;
    float m_tabPillY = 0.0f;
    bool m_tabPillInit = false;
    float m_tabFadeT = 1.0f;
    float m_dropAnimT = 0.0f;
    float m_lastDt = 0.006f;
    bool m_animating = false;
    std::unordered_map<int, float> m_toggleAnim;
    int m_dragSliderIdx = -1;
    int m_openDropId = -1;
    SDropdownState m_activeDrop;
    float m_panelX = 0.f, m_panelY = 0.f, m_panelW = 0.f, m_panelH = 0.f;
    std::vector<SControlHit> m_hits;

    void applySliderAt(SShellConfig& cfg, int idx, float t);
};
