#pragma once

#include "ShellConfig.hpp"
#include "SystemState.hpp"
#include <string>
#include <vector>

class CDesktopWidgets {
  public:
    void draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale, float alpha);
    bool onMouseButton(float mx, float my, bool pressed);

  private:
    struct SHit {
        float x, y, w, h;
        std::string cmd;
    };
    std::vector<SHit> m_hits;
};
