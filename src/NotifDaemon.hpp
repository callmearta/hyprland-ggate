#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct SNotification {
    uint32_t id = 0;
    std::string appName;
    std::string appIcon;
    std::string summary;
    std::string body;
    std::string timeStr;
    uint8_t urgency = 1;
    std::chrono::steady_clock::time_point createdAt{};
    int timeoutMs = 5000;
    bool toastActive = false;
    float toastAnimT = 0.0f;
};

class CNotifDaemon {
  public:
    void start();
    void stop();

    void setOptions(bool dnd, bool sound, bool showBanners = true) {
        m_dnd.store(dnd);
        m_sound.store(sound);
        m_showBanners.store(showBanners);
    }

    void sendTestNotification();

    std::vector<SNotification> snapshot();
    int unreadCount();
    bool tickToasts(float dt);
    void dismissToast(uint32_t id);
    void removeNotification(uint32_t id);
    void clearAll();

    // Called from sd-bus vtable
    uint32_t onNotify(const std::string& appName, uint32_t replacesId, const std::string& appIcon,
                      const std::string& summary, const std::string& body, int32_t expireTimeout, uint8_t urgency = 1);
    void onCloseNotification(uint32_t id);

  private:
    void busLoop();

    std::mutex m_mtx;
    std::vector<SNotification> m_items;
    uint32_t m_nextId = 1;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_dnd{false};
    std::atomic<bool> m_sound{true};
    std::atomic<bool> m_showBanners{true};
};
