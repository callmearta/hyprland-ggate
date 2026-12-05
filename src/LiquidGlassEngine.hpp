#pragma once

#include <GLES3/gl32.h>
#include <array>
#include <string>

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
    bool captureBackdrop(GLuint curFB, int fbW, int fbH);

    // Save/restore GL state once per frame around drawGlassCard/drawTextureQuad.
    bool beginFrame(int fbW, int fbH);
    void endFrame();

    // Draws a Liquid Glass card at logical/pixel coordinates (x, y, w, h) in top-left origin.
    void drawGlassCard(const SGlassParams& p, int fbW, int fbH);

    // Draws a premultiplied RGBA texture quad at (x, y, w, h) in top-left origin.
    void drawTextureQuad(GLuint texID, float x, float y, float w, float h, int fbW, int fbH, float alpha = 1.0f);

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

    struct SFrameGLState {
        bool active = false;
        GLint prevProg = 0, prevVAO = 0, prevVBO = 0, prevDrawFB = 0, prevReadFB = 0;
        GLint prevActiveTex = 0, prevTex2D = 0;
        GLboolean prevBlend = GL_FALSE, prevScissor = GL_FALSE;
        GLint prevBlendSrcRGB = 0, prevBlendDstRGB = 0, prevBlendSrcA = 0, prevBlendDstA = 0;
        GLint prevViewport[4] = {};
    } m_frameState;
};

__attribute__((visibility("hidden"))) extern CLiquidGlassEngine g_glassEngine;
