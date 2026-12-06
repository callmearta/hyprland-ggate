#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <unordered_map>
#include <vector>

struct SAppMenuEntry {
    int32_t id = 0;
    std::string label;
    std::string shortcut;
    std::string gtkAction;
    std::string gtkTarget;
    std::string shellCmd;
    bool isSep = false;
    bool enabled = true;
    bool hasSubmenu = false;
    std::vector<SAppMenuEntry> children;
};

struct SAppTopMenu {
    int32_t id = 0;
    std::string label;
    std::vector<SAppMenuEntry> items;
};

struct SAppMenuSnapshot {
    bool isLive = false;
    bool isGtk = false;
    std::string service;
    std::string objectPath;
    std::string gtkActionPath;
    std::vector<SAppTopMenu> menus;
};

class CAppMenuDaemon {
  public:
    void start();
    void stop();

    void setFocusedWindow(pid_t pid, uint32_t x11WinId, const std::string& appID);
    SAppMenuSnapshot snapshot();
    void requestAboutToShow(int32_t menuId);
    void activateEntry(const SAppMenuEntry& entry);

  private:
    struct SRegEntry {
        uint32_t winId = 0;
        std::string service;
        std::string path;
        pid_t pid = 0;
    };

    struct SPendingAction {
        enum EKind { AboutToShow, ActivateDbus, ActivateGtk };
        EKind kind = ActivateDbus;
        std::string service;
        std::string path;
        int32_t id = 0;
        std::string gtkAction;
        std::string gtkTarget;
    };

    void busLoop();
    void refreshFocusedLocked(void* busPtr);
    void notifyUI();

    static int onRegistrarRegister(void* m, void* userdata, void* err);
    static int onRegistrarUnregister(void* m, void* userdata, void* err);
    static int onRegistrarGetMenu(void* m, void* userdata, void* err);
    static int onRegistrarGetMenus(void* m, void* userdata, void* err);

    std::mutex m_mtx;
    std::unordered_map<std::string, SRegEntry> m_registry;
    std::unordered_map<std::string, pid_t> m_servicePids;

    pid_t m_focusPid = 0;
    uint32_t m_focusX11 = 0;
    std::string m_focusAppId;
    bool m_focusDirty = false;
    bool m_registryDirty = false;

    SAppMenuSnapshot m_snapshot;
    std::vector<SPendingAction> m_actions;

    std::thread m_thread;
    std::atomic<bool> m_running{false};
};
