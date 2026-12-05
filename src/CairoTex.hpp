#pragma once

#include <GLES3/gl32.h>
#include <cairo/cairo.h>
#include <string>
#include <unordered_map>

struct SGLTex {
    GLuint id = 0;
    int w = 0;
    int h = 0;
};

class CCairoTexCache {
  public:
    ~CCairoTexCache() { clear(); }
    void clear();

    SGLTex getText(const std::string& text, const std::string& fontDesc, float r, float g, float b, float a, bool shadow = true);
    SGLTex getPng(const std::string& path, int targetSize = 0);
    SGLTex getImageBox(const std::string& path, int w, int h, float radius = 10.0f);
    SGLTex getSvgTinted(const std::string& path, int w, int h, float r, float g, float b, float a);
    SGLTex getSvgColor(const std::string& path, int size);
    SGLTex getCameraIcon(int size);
    SGLTex getMissionIcon(int size);
    SGLTex getAppearanceIcon(int size);
    SGLTex getControlCenterIcon(int w, int h);
    SGLTex getTrafficLight(int kind, bool focused, bool hovered, int size); // kind: 0=close, 1=min, 2=zoom
    SGLTex getSolidPill(int w, int h, float radius, float r, float g, float b, float a, float borderA = 0.0f);

    static SGLTex uploadCairo(cairo_surface_t* surf);

  private:
    std::unordered_map<std::string, SGLTex> m_cache;
};

__attribute__((visibility("hidden"))) extern CCairoTexCache g_texCache;
