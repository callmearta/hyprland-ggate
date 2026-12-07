#pragma once

#include <hyprland/src/render/pass/PassElement.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/event/EventBus.hpp>
#include <hyprland/src/devices/IPointer.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopTimer.hpp>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include "ShellConfig.hpp"
#include "SettingsPanel.hpp"
#include "NotifDaemon.hpp"
#include "AppMenuDaemon.hpp"
#include "NotifPanel.hpp"
#include "DesktopWidgets.hpp"
#include "LockScreen.hpp"
#include "PowerMenu.hpp"
#include "CaptureOverlay.hpp"
#include "OsdOverlay.hpp"

struct SDockApp {
    std::string name;
    std::string iconPath;
    std::string matchClass;
    std::string launchCmd;
    bool isDivider = false;
    bool isTrash = false;
    bool isDownloads = false;
};

struct SMenuItem {
    std::string label;
    std::string cmd;
    bool isSep = false;
};

class CShellPassElement : public IPassElement {
  public:
    std::vector<UP<IPassElement>> draw(Render::CRenderContext& ctx) override;
    bool needsLiveBlur(Render::CRenderContext&) override { return false; }
    bool needsPrecomputeBlur(Render::CRenderContext&) override { return false; }
    const char* passName() override { return "CShellPassElement"; }
    ePassElementType type() override { return EK_CUSTOM; }
    std::optional<CBox> boundingBox(Render::CRenderContext&) override { return std::nullopt; }
};

class CShellOverlay {
  public:
    void init();
    void destroy();
    void tickAnimations(PHLMONITOR pMonitor);
    void render(Render::CRenderContext& ctx, PHLMONITOR pMonitor);

    void onMouseMove(Vector2D pos);
    void onMouseButton(Event::SCallbackInfo& info, IPointer::SButtonEvent e);
    void onMouseAxis(Event::SCallbackInfo& info, IPointer::SAxisEvent e);

    void toggleControlCenter();
    void toggleAppleMenu();
    void toggleSettings();
    void toggleNotifPanel();
    void toggleWidgets();
    void lockScreen();
    void togglePowerMenu();
    void openCapture(ECaptureStartMode mode);
    void toggleRecord();
    void reloadConfig() { m_cfg.load(); }
    void closePopups();
    bool isAnimating() const;
    bool isModalOpen() const { return m_lockScreen.isLocked() || m_powerMenu.isOpen() || m_capture.isOpen(); }
    bool isDraggingSlider() const { return m_dragSlider != 0; }
    float lastDt() const { return m_lastDt; }

    SShellConfig m_cfg;
    CSettingsPanel m_settings;
    CNotifDaemon m_notifs;
    CAppMenuDaemon m_appMenu;
    CNotifPanel m_notifPanel;
    CDesktopWidgets m_widgets;
    CLockScreen m_lockScreen;
    CPowerMenu m_powerMenu;
    CCaptureOverlay m_capture;
    COsdOverlay m_osd;
    bool m_controlCenterOpen = false;
    bool m_ccEditMode = false;
    std::string m_ccExpanded; // "", "net", "bt", "sound"
    std::string m_ccLastExpanded;
    float m_ccExpAnimT = 0.0f;
    bool m_appleMenuOpen = false;
    std::string m_activeAppMenu; // "", "file", "edit", "view", "window", "help", "dock"
    std::string m_dockContextClass;
    std::string m_dockContextCmd;

  private:
    struct SRectHit {
        float x, y, w, h;
        std::string id;
    };

    void drawTopBar(PHLMONITOR pMonitor, int fbW, int fbH, float scale);
    void drawDock(PHLMONITOR pMonitor, int fbW, int fbH, float scale);
    void drawControlCenter(PHLMONITOR pMonitor, int fbW, int fbH, float scale);
    void drawDropdownMenu(PHLMONITOR pMonitor, int fbW, int fbH, float scale);
    void warmUpTextures(float scale);
    std::vector<SMenuItem> currentMenuItems() const;
    std::vector<SDockApp> buildDockList() const;

    std::vector<SDockApp> m_pinned;
    std::vector<SRectHit> m_barHits;
    std::vector<SRectHit> m_dockHits;
    std::vector<SRectHit> m_ccHits;
    std::vector<SRectHit> m_menuHits;
    std::vector<SRectHit> m_submenuHits;
    SAppMenuSnapshot m_cachedAppMenu;
    std::vector<SAppTopMenu> m_activeMenus;
    pid_t m_lastFocusPid = 0;
    uint32_t m_lastFocusX11 = 0;
    std::string m_lastFocusAppId;
    int m_hoveredSubIdx = -1;

    Vector2D m_mousePos{-1000, -1000};
    int m_dragSlider = 0; // 0=none, 1=brightness, 2=volume
    int m_lastDragPct = -1;
    std::chrono::steady_clock::time_point m_lastDragCmdTime{};
    bool m_wasInBarZone = false;
    bool m_wasInDockZone = false;
    bool m_wasInPopupZone = false;
    float m_menuPopupX = 14.0f;
    float m_menuPopupY = 34.0f;

    // 165Hz Animation State
    std::chrono::steady_clock::time_point m_lastAnimTime{};
    std::chrono::steady_clock::time_point m_lastBarHoverTime{};
    std::chrono::steady_clock::time_point m_lastDockHoverTime{};
    bool m_animInitialized = false;
    bool m_wasAnimating = false;
    bool m_dockVisualAnim = false;
    bool m_toastsAnim = false;
    bool m_hasWindows = false;
    bool m_warmedUp = false;
    float m_lastDt = 0.006f;
    SP<CEventLoopTimer> m_hideTimer;

    float m_barVis = 1.0f;
    float m_dockVis = 1.0f;
    float m_widgetsVis = 0.0f;
    float m_dockHoverAmt = 0.0f;
    bool m_pointerCursor = false;
    float m_ccAnimT = 0.0f;
    float m_menuVis = 0.0f;
    float m_tipAlpha = 0.0f;
    float m_tipX = 0.0f;
    int m_hoveredDockIdx = -1;
    std::string m_hoveredDockName;

    struct SDockBounce {
        bool active = false;
        bool launching = false;
        float t = 0.0f;
        int hopsDone = 0;
        int maxHops = 3;
        std::string matchClass;
    };
    std::vector<float> m_iconScale;
    std::vector<SDockBounce> m_iconBounce;
    std::vector<float> m_dotWidth;
    std::vector<float> m_iconOffX;
    int m_dockPressIdx = -1;
    bool m_dockDragging = false;
    float m_dockPressX = 0.0f;
    float m_dockPressY = 0.0f;
    float m_dockDragCurX = 0.0f;
    float m_knobStretch[2] = {0.f, 0.f};
    float m_menuHoverY = -1.f;

    void saveDockOrder() const;
    void activateDockItem(size_t idx, int button, PHLMONITOR mon);
    void updateCursor(PHLMONITOR mon, float mx, float my);
    float barFsBgFor(PHLMONITOR pMonitor) const;

    std::unordered_map<int64_t, float> m_barFsBg;
};

__attribute__((visibility("hidden"))) extern CShellOverlay g_shellOverlay;
