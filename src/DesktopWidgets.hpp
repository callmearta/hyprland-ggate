#pragma once

#include "ShellConfig.hpp"
#include "SystemState.hpp"
#include <string>
#include <vector>

struct SDesktopWidget {
    std::string id;
    std::string type; // clock | calendar | weather | player | system | image
    int size = 0;     // 0=Small (1x1), 1=Medium (2x1), 2=Large (2x2)
    float gx = 0.0f;
    float gy = 0.0f;
    std::string extra; // image path for "image" widget
};

class CDesktopWidgets {
  public:
    CDesktopWidgets();

    void load();
    void save() const;

    const std::vector<SDesktopWidget>& widgets() const { return m_widgets; }
    void addWidget(const std::string& type, int size, const std::string& extra = "");
    void removeWidget(const std::string& id);
    void removeOneByType(const std::string& type);
    void clearWidgets();
    void resetDefaults();

    bool isEditMode() const { return m_editMode; }
    void setEditMode(bool edit) { m_editMode = edit; }

    void draw(const SShellConfig& cfg, const SSystemSnapshot& snap, int fbW, int fbH, float scale, float alpha);
    bool onMouseMove(float mx, float my);
    bool onMouseButton(float mx, float my, bool pressed);

  private:
    struct SHit {
        float x, y, w, h;
        int kind; // 0=cmd, 1=lyrics, 2=seek, 3=del, 4=cycleSize, 5=drag
        std::string cmd;
        std::string widgetId;
    };

    std::vector<SDesktopWidget> m_widgets;
    std::vector<SHit> m_hits;
    bool m_editMode = false;
    bool m_lyricsOpen = false;
    bool m_seeking = false;
    float m_seekX = 0.f, m_seekW = 1.f, m_seekLen = 0.f;
    std::string m_dragId;
    float m_dragOffX = 0.f, m_dragOffY = 0.f;
    float m_dragCurX = 0.f, m_dragCurY = 0.f;
    float m_lastScale = 1.0f;
    float m_lastUnit = 168.0f;
    float m_lastGap = 18.0f;
    int m_nextId = 1;
};
