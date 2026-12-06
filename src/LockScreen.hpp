#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <vector>
#include "ShellConfig.hpp"
#include "SystemState.hpp"

class CLockScreen {
  public:
    void lock();
    void unlock();

    bool isLocked() const { return m_locked.load(); }
    bool isVisible() const { return m_locked.load() || m_animT > 0.005f; }
    bool isAnimating() const { return m_animating; }

    void tick(float dt);
    void draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale);

    bool onMouseMove(float mx, float my);
    bool onMouseButton(float mx, float my, bool pressed);
    bool onKeyUtf8(uint32_t xkbSym, const std::string& utf8, bool ctrlHeld, bool superHeld, bool capsLockOn);

  private:
    struct SHit {
        float x, y, w, h;
        int kind; // 0=submit, 1=kblayout, 2=sleep, 3=reboot, 4=shutdown
    };

    void submitPassword();
    std::string resolveWallpaperPath(const SShellConfig& cfg) const;
    std::string resolveAvatarPath() const;

    std::atomic<bool> m_locked{false};
    std::atomic<bool> m_authBusy{false};
    bool m_animating = false;
    float m_animT = 0.0f;
    float m_shakeT = 0.0f;
    bool m_authError = false;
    bool m_capsLock = false;
    int m_confirmPower = 0; // 0=none, 1=reboot, 2=shutdown

    std::mutex m_pwMtx;
    std::string m_password;
    int m_pwCharCount = 0;

    std::string m_userName;
    std::string m_userFullName;
    std::string m_avatarPath;
    bool m_userInfoLoaded = false;

    std::vector<SHit> m_hits;
};
