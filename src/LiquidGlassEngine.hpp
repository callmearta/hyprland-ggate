#pragma once

#include <GLES3/gl32.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct SGlassParams {
    float x = 0.f;
    float y = 0.f;
    float w = 100.f;
    float h = 40.f;
    std::array<float, 4> radii = {16.f, 16.f, 16.f, 16.f}; // TL, TR, BR, BL
    std::array<float, 4> tintColor = {0.09f, 0.10f, 0.14f, 1.0f};
    float bezel = 12.f;
    float thickness = 14.f;
    float ior = 1.48f;
    float dispersion = 0.08f;
    float frost = 3.0f;
    float rim = 0.65f;
    float saturation = 1.28f;
    float tintAmount = 0.18f;
    float cursorX = -1000.f;
    float cursorY = -1000.f;
    float hover = 0.f;
    float clear = 0.f;
    float glassPad = 12.f;
    float shadowAmt = 0.35f;
    float energy = 0.f;
    float motion = 0.f;
    float opacity = 1.f;
};

class CLiquidGlassEngine {
  public:
    ~CLiquidGlassEngine();

    bool ensureInit();
    void destroy();

    // Captures current bound framebuffer into m_snapTex with mipmaps.
    bool captureBackdrop(GLuint curFB, int fbW, int fbH, bool withLuma = true);
    bool captureBackdropRegion(GLuint curFB, int fbW, int fbH, int rx, int ry, int rw, int rh);

    // Captures current bound framebuffer into dedicated m_frozenTex (and optional CPU RGBA8 buffer).
    bool captureFrozenFrame(GLuint curFB, int fbW, int fbH, std::vector<uint8_t>* outRgba = nullptr);
    bool readFrozenRegion(int x, int y, int w, int h, std::vector<uint8_t>& outRgba);
    GLuint frozenTex() const { return m_frozenTex; }
    bool hasFrozenFrame() const { return m_frozenTex != 0; }
    void releaseFrozenFrame();

    // Captures downsampled 64x36 luminance grid from srcFB via double-buffered PBO.
    void captureLuma(GLuint srcFB, int fbW, int fbH);

    // Per-frame adaptive ink state.
    void beginAdaptiveFrame(float dt);
    float sampleBackdropLuma(float x, float y, float w, float h, int fbW, int fbH) const;
    float adaptiveInk(const std::string& id, float x, float y, float w, float h, int fbW, int fbH,
                      std::array<float, 4> tintColor = {0.f, 0.f, 0.f, 0.f}, float tintAmount = 0.f);
    bool isAdaptiveAnimating() const { return m_adaptiveAnimating; }

    // Save/restore GL state once per frame around drawGlassCard/drawTextureQuad.
    bool beginFrame(int fbW, int fbH);
    void endFrame();

    void pushClip(int x, int y, int w, int h);
    void popClip();

    // Draws a Liquid Glass card at logical/pixel coordinates (x, y, w, h) in top-left origin.
    void drawGlassCard(const SGlassParams& p, int fbW, int fbH);

    // Draws a premultiplied RGBA texture quad at (x, y, w, h) in top-left origin.
    void setQuadBlur(float blurPx) { m_quadBlur = blurPx > 0.0f ? blurPx : 0.0f; }
    float quadBlur() const { return m_quadBlur; }
    void drawTextureQuad(GLuint texID, float x, float y, float w, float h, int fbW, int fbH, float alpha = 1.0f, float darkInk = 0.0f);
    void drawTextureQuadUV(GLuint texID, float x, float y, float w, float h, float u0, float v0, float u1, float v1, int fbW, int fbH, float alpha = 1.0f);
    void drawSolidRect(float x, float y, float w, float h, float r, float g, float b, float a, int fbW, int fbH);

    bool m_flipBackdropY = false;

  private:
    bool initGlassProgram();
    bool initQuadProgram();
    bool ensureSnapshotFB(int w, int h);

    GLuint m_glassProg = 0;
    GLuint m_quadProg = 0;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;

    GLuint m_snapFB = 0;
    GLuint m_snapTex = 0;
    int m_snapW = 0;
    int m_snapH = 0;

    GLuint m_regFB = 0;
    GLuint m_regTex = 0;
    int m_regTexW = 0;
    int m_regTexH = 0;
    bool m_useRegionSnap = false;
    int m_regX = 0, m_regY = 0, m_regW = 0, m_regH = 0;

    GLuint m_frozenFB = 0;
    GLuint m_frozenTex = 0;
    int m_frozenW = 0;
    int m_frozenH = 0;
    GLuint m_whiteTex = 0;

    // Cached uniform locations for liquid_glass
    struct {
        GLint qt_Opacity = -1, itemSize = -1, radii = -1, tintColor = -1;
        GLint bezel = -1, thickness = -1, ior = -1, dispersion = -1;
        GLint frost = -1, rim = -1, saturation = -1, tintAmount = -1;
        GLint srcRect = -1, cursor = -1, hover = -1, clear = -1;
        GLint glassPad = -1, shadowAmt = -1, energy = -1, nest = -1;
        GLint morph = -1, motion = -1, sampleBounds = -1, unpremul = -1;
        GLint fieldInfo = -1, src = -1;
        GLint fs[6] = {-1, -1, -1, -1, -1, -1};
        GLint fr[6] = {-1, -1, -1, -1, -1, -1};
        GLint fk[2] = {-1, -1};
        GLint fo[2] = {-1, -1};
    } m_u;

    GLint m_qTex = -1;
    GLint m_qAlpha = -1;
    GLint m_qDarkInk = -1;
    GLint m_qBlur = -1;
    GLint m_qTexel = -1;
    float m_quadBlur = 0.0f;

    static constexpr int kLumaW = 64;
    static constexpr int kLumaH = 36;
    GLuint m_lumaFB = 0;
    GLuint m_lumaTex = 0;
    GLuint m_lumaPBO[2] = {0, 0};
    int m_lumaPboIdx = 0;
    bool m_lumaPboPrimed = false;
    bool m_lumaValid = false;
    uint8_t m_lumaGrid[kLumaW * kLumaH] = {};
    std::chrono::steady_clock::time_point m_lastLumaTime{};

    struct SAdaptiveEntry {
        float cur = 0.0f;
        float target = 0.0f;
        bool init = false;
    };
    std::unordered_map<std::string, SAdaptiveEntry> m_adaptiveInk;
    float m_adaptDt = 0.006f;
    bool m_adaptiveAnimating = false;

    struct SFrameGLState {
        bool active = false;
        GLint prevProg = 0, prevVAO = 0, prevVBO = 0, prevDrawFB = 0, prevReadFB = 0;
        GLint prevActiveTex = 0, prevTex2D = 0;
        GLboolean prevBlend = GL_FALSE, prevScissor = GL_FALSE;
        GLint prevBlendSrcRGB = 0, prevBlendDstRGB = 0, prevBlendSrcA = 0, prevBlendDstA = 0;
        GLint prevViewport[4] = {};
        GLint prevScissorBox[4] = {};
    } m_frameState;

    bool m_clipActive = false;
    GLint m_clipBox[4] = {};
};

__attribute__((visibility("hidden"))) extern CLiquidGlassEngine g_glassEngine;
