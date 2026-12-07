#pragma once

#include "ShellConfig.hpp"
#include <chrono>
#include <string>

enum class EOsdKind {
    Volume = 0,
    Mic,
    Brightness,
    KbLayout,
    CapsLock,
    NumLock,
    Custom
};

class COsdOverlay {
  public:
    void showVolume(int pct, bool muted);
    void showMic(bool muted);
    void showBrightness(int pct);
    void showLayout(const std::string& shortCode, const std::string& fullName);
    void showLockKey(bool isCaps, bool on);
    void showCustom(int glyphKind, const std::string& label, bool active = false);

    void tick(float dt);
    void draw(const SShellConfig& cfg, int fbW, int fbH, float scale, float dockVis);

    bool isVisible() const { return m_animT > 0.005f; }
    bool isAnimating() const { return m_animating; }
    int remainingHoldMs() const;

  private:
    void trigger(EOsdKind kind);

    EOsdKind m_kind = EOsdKind::Volume;
    bool m_active = false;
    float m_animT = 0.0f;
    bool m_animating = false;
    std::chrono::steady_clock::time_point m_shownAt{};
    int m_holdMs = 1600;

    int m_intVal = 50;
    bool m_flag = false;
    float m_targetVal = 0.5f;
    float m_displayVal = 0.5f;
    int m_glyphKind = 12;
    std::string m_title;
    std::string m_sub;
};
