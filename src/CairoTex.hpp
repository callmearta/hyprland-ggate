#pragma once

#include <GLES3/gl32.h>
#include <cairo/cairo.h>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct SGLTex {
    GLuint id = 0;
    int w = 0;
    int h = 0;
};

class CCairoTexCache {
  public:
    ~CCairoTexCache() { clear(); }
    void clear();

    SGLTex getText(const std::string& text, const std::string& fontDesc, float r, float g, float b, float a, bool shadow = true, int maxW = 0, int maxLines = 1);
    SGLTex getPng(const std::string& path, int targetSize = 0);
    SGLTex getImageBox(const std::string& path, int w, int h, float radius = 10.0f);
    SGLTex getImageBoxCover(const std::string& path, int w, int h);
    SGLTex getSvgTinted(const std::string& path, int w, int h, float r, float g, float b, float a);
    SGLTex getSvgColor(const std::string& path, int size);
    SGLTex getCameraIcon(int size);
    SGLTex getMissionIcon(int size);
    SGLTex getAppearanceIcon(int size);
    SGLTex getControlCenterIcon(int w, int h);
    SGLTex getPowerIcon(int kind, int size);       // 0=lock, 1=sleep, 2=logout, 3=reboot, 4=poweroff
    SGLTex getRecordIcon(int size);
    SGLTex getCaptureToolIcon(int kind, int size); // 0..17 crisp vector icons
    SGLTex getTrafficLight(int kind, bool focused, bool hovered, int size); // kind: 0=close, 1=min, 2=zoom
    SGLTex getTrafficLightBlurred(int kind, bool focused, bool hovered, int size, int blurStep);
    SGLTex getSolidPill(int w, int h, float radius, float r, float g, float b, float a, float borderA = 0.0f);
    SGLTex getSoftShadowPill(int w, int h, float radius, float sigma, int pad);
    SGLTex getCCGlyph(int kind, int size, float r, float g, float b, float a);
    SGLTex getWeatherIcon(int wmoCode, bool isDay, int size);
    SGLTex getClockTickRing(int w, int h, float radius, int activeSec, bool dark);
    SGLTex getGradientCard(int w, int h, float radius, float r0, float g0, float b0, float r1, float g1, float b1, float a, float borderA = 0.14f);
    SGLTex getSquircleIcon(int glyphKind, int size, float r1, float g1, float b1, float r2, float g2, float b2);
    static bool extractImageDominantColor(const std::string& path, float& outR, float& outG, float& outB);

    void preloadIconsAsync(const std::vector<std::pair<std::string, int>>& items);
    void flushPreloaded();

    static SGLTex uploadRgba(const uint8_t* rgba, int w, int h);
    static SGLTex uploadCairo(cairo_surface_t* surf);

  private:
    struct SPredecoded {
        std::string key;
        int w = 0;
        int h = 0;
        std::vector<uint8_t> rgba;
    };
    struct SCacheEntry {
        SGLTex tex;
        uint64_t lastUse = 0;
    };
    std::unordered_map<std::string, SCacheEntry> m_cache;
    uint64_t m_useTick = 0;
    bool findCached(const std::string& key, SGLTex& out);
    void putCached(const std::string& key, SGLTex tex);
    std::mutex m_preMtx;
    std::vector<SPredecoded> m_predecoded;
};

__attribute__((visibility("hidden"))) extern CCairoTexCache g_texCache;
