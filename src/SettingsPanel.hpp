#pragma once

#include "DesktopWidgets.hpp"
#include "NotifDaemon.hpp"
#include "ShellConfig.hpp"
#include "SystemState.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum ESettingsTab {
    TAB_WIFI = 0,
    TAB_BLUETOOTH,
    TAB_NETWORK,
    TAB_GENERAL,
    TAB_APPEARANCE,
    TAB_WALLPAPER,
    TAB_DISPLAYS,
    TAB_BATTERY,
    TAB_DOCK,
    TAB_MENUBAR,
    TAB_CONTROLCENTER,
    TAB_WIDGETS,
    TAB_NOTIFICATIONS,
    TAB_SOUND,
    TAB_FOCUS,
    TAB_LOCKSCREEN,
    TAB_USERS,
    TAB_KEYBOARD,
    TAB_MOUSE,
    TAB_TRACKPAD,
    TAB_APPS,
    TAB_ABOUT,
    TAB_COUNT
};

class CSettingsPanel {
  public:
    bool isOpen() const { return m_open; }
    bool isVisible() const { return m_animT > 0.005f; }
    bool isAnimating() const { return m_animating; }
    bool isSearchFocused() const { return m_open && m_searchFocused; }
    int activeTab() const { return m_tab; }

    void open() { m_open = true; }
    void openTab(int tab) {
        int next = std::clamp(tab, 0, static_cast<int>(TAB_COUNT) - 1);
        if (next != m_tab) {
            m_backStack.push_back(m_tab);
            m_fwdStack.clear();
            m_tab = next;
        }
        m_scrollY = 0.0f;
        m_scrollTargetY = 0.0f;
        m_tabFadeT = 0.0f;
        m_openDropId = -1;
        m_confirmPower = 0;
        m_open = true;
    }
    void close() { m_open = false; m_dragSliderIdx = -1; m_openDropId = -1; m_confirmPower = 0; m_searchFocused = false; }
    void toggle() { m_open ? close() : open(); }

    void tick(float dt);
    void draw(const SShellConfig& cfg, const SSystemSnapshot& snap,
              CNotifDaemon& notifs, CDesktopWidgets& widgets,
              int fbW, int fbH, float scale);

    bool onMouseMove(SShellConfig& cfg, float mx, float my);
    bool onMouseButton(SShellConfig& cfg, const SSystemSnapshot& snap,
                       CNotifDaemon& notifs, CDesktopWidgets& widgets,
                       float mx, float my, bool pressed);
    bool onMouseAxis(float mx, float my, float delta);
    bool onKeyUtf8(uint32_t sym, const std::string& utf8);
    bool isHoveringInteractive(float mx, float my) const;

  private:
    struct SControlHit {
        float x, y, w, h;
        int kind; // 0=tab, 1=close, 2=slider, 3=toggle, 4=button, 5=dropdown, 6=dropItem, 7=back, 8=fwd, 9=search, 10=searchClear, 11=accent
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
    int m_tab = TAB_APPEARANCE;
    int m_bgPage = 0;
    int m_confirmPower = 0;
    std::vector<int> m_backStack;
    std::vector<int> m_fwdStack;
    std::string m_searchQuery;
    bool m_searchFocused = false;

    float m_scrollY = 0.0f;
    float m_scrollTargetY = 0.0f;
    float m_maxScroll = 0.0f;
    float m_sidebarScrollY = 0.0f;
    float m_sidebarScrollTargetY = 0.0f;
    float m_sidebarMaxScroll = 0.0f;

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
    float m_sideW = 216.0f;
    std::vector<SControlHit> m_hits;

    void applySliderAt(SShellConfig& cfg, int idx, float t);
    void goBack();
    void goForward();
};
