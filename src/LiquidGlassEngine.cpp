#include "LiquidGlassEngine.hpp"

CLiquidGlassEngine g_glassEngine;
#include "liquid_glass_shader.hpp"
#include <EGL/egl.h>
#include <algorithm>
#include <cstring>
#include <string>

namespace {

struct GLStateGuard {
    GLint prevProg = 0;
    GLint prevVAO = 0;
    GLint prevVBO = 0;
    GLint prevDrawFB = 0;
    GLint prevReadFB = 0;
    GLint prevActiveTex = 0;
    GLint prevTex2D = 0;
    GLboolean prevBlend = GL_FALSE;
    GLint prevBlendSrcRGB = 0, prevBlendDstRGB = 0, prevBlendSrcA = 0, prevBlendDstA = 0;
    GLboolean prevScissor = GL_FALSE;
    GLint prevViewport[4] = {};

    GLStateGuard() {
        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVBO);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFB);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFB);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2D);
        prevBlend = glIsEnabled(GL_BLEND);
        glGetIntegerv(GL_BLEND_SRC_RGB, &prevBlendSrcRGB);
        glGetIntegerv(GL_BLEND_DST_RGB, &prevBlendDstRGB);
        glGetIntegerv(GL_BLEND_SRC_ALPHA, &prevBlendSrcA);
        glGetIntegerv(GL_BLEND_DST_ALPHA, &prevBlendDstA);
        prevScissor = glIsEnabled(GL_SCISSOR_TEST);
        glGetIntegerv(GL_VIEWPORT, prevViewport);
    }

    ~GLStateGuard() {
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
        if (prevScissor) glEnable(GL_SCISSOR_TEST);
        else glDisable(GL_SCISSOR_TEST);
        glBlendFuncSeparate(prevBlendSrcRGB, prevBlendDstRGB, prevBlendSrcA, prevBlendDstA);
        if (prevBlend) glEnable(GL_BLEND);
        else glDisable(GL_BLEND);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, prevTex2D);
        glActiveTexture(prevActiveTex);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, prevDrawFB);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, prevReadFB);
        glBindBuffer(GL_ARRAY_BUFFER, prevVBO);
        glBindVertexArray(prevVAO);
        glUseProgram(prevProg);
    }
};

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

const char* kQuadFragSrc = R"GLSL(#version 300 es
precision highp float;
in vec2 qt_TexCoord0;
out vec4 fragColor;
uniform sampler2D uTex;
uniform float uAlpha;
void main() {
    fragColor = texture(uTex, qt_TexCoord0) * uAlpha;
}
)GLSL";

} // namespace

CLiquidGlassEngine::~CLiquidGlassEngine() {
    destroy();
}

void CLiquidGlassEngine::destroy() {
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
        if (m_snapFB) glDeleteFramebuffers(1, &m_snapFB);
        if (m_snapTex) glDeleteTextures(1, &m_snapTex);
        if (m_vbo) glDeleteBuffers(1, &m_vbo);
        if (m_vao) glDeleteVertexArrays(1, &m_vao);
        if (m_glassProg) glDeleteProgram(m_glassProg);
        if (m_quadProg) glDeleteProgram(m_quadProg);
    }
    m_snapFB = m_snapTex = m_vbo = m_vao = m_glassProg = m_quadProg = 0;
    m_snapW = m_snapH = 0;
}

bool CLiquidGlassEngine::initGlassProgram() {
    m_glassProg = linkProgram(kLiquidGlassVertSrc, kLiquidGlassFragSrc);
    if (!m_glassProg) return false;

    m_u.qt_Opacity   = glGetUniformLocation(m_glassProg, "qt_Opacity");
    m_u.itemSize     = glGetUniformLocation(m_glassProg, "itemSize");
    m_u.radii        = glGetUniformLocation(m_glassProg, "radii");
    m_u.tintColor    = glGetUniformLocation(m_glassProg, "tintColor");
    m_u.bezel        = glGetUniformLocation(m_glassProg, "bezel");
    m_u.thickness    = glGetUniformLocation(m_glassProg, "thickness");
    m_u.ior          = glGetUniformLocation(m_glassProg, "ior");
    m_u.dispersion   = glGetUniformLocation(m_glassProg, "dispersion");
    m_u.frost        = glGetUniformLocation(m_glassProg, "frost");
    m_u.rim          = glGetUniformLocation(m_glassProg, "rim");
    m_u.saturation   = glGetUniformLocation(m_glassProg, "saturation");
    m_u.tintAmount   = glGetUniformLocation(m_glassProg, "tintAmount");
    m_u.srcRect      = glGetUniformLocation(m_glassProg, "srcRect");
    m_u.cursor       = glGetUniformLocation(m_glassProg, "cursor");
    m_u.hover        = glGetUniformLocation(m_glassProg, "hover");
    m_u.clear        = glGetUniformLocation(m_glassProg, "clear");
    m_u.glassPad     = glGetUniformLocation(m_glassProg, "glassPad");
    m_u.shadowAmt    = glGetUniformLocation(m_glassProg, "shadowAmt");
    m_u.energy       = glGetUniformLocation(m_glassProg, "energy");
    m_u.nest         = glGetUniformLocation(m_glassProg, "nest");
    m_u.morph        = glGetUniformLocation(m_glassProg, "morph");
    m_u.motion       = glGetUniformLocation(m_glassProg, "motion");
    m_u.sampleBounds = glGetUniformLocation(m_glassProg, "sampleBounds");
    m_u.unpremul     = glGetUniformLocation(m_glassProg, "unpremul");
    m_u.fieldInfo    = glGetUniformLocation(m_glassProg, "fieldInfo");
    m_u.src          = glGetUniformLocation(m_glassProg, "src");

    for (int i = 0; i < 6; ++i) {
        m_u.fs[i] = glGetUniformLocation(m_glassProg, ("fs" + std::to_string(i)).c_str());
        m_u.fr[i] = glGetUniformLocation(m_glassProg, ("fr" + std::to_string(i)).c_str());
    }
    for (int i = 0; i < 2; ++i) {
        m_u.fk[i] = glGetUniformLocation(m_glassProg, ("fk" + std::to_string(i)).c_str());
        m_u.fo[i] = glGetUniformLocation(m_glassProg, ("fo" + std::to_string(i)).c_str());
    }
    return true;
}

bool CLiquidGlassEngine::initQuadProgram() {
    m_quadProg = linkProgram(kLiquidGlassVertSrc, kQuadFragSrc);
    if (!m_quadProg) return false;
    m_qTex = glGetUniformLocation(m_quadProg, "uTex");
    m_qAlpha = glGetUniformLocation(m_quadProg, "uAlpha");
    return true;
}

bool CLiquidGlassEngine::ensureInit() {
    if (m_glassProg && m_quadProg && m_vao) return true;
    GLStateGuard guard;
    if (!m_glassProg && !initGlassProgram()) return false;
    if (!m_quadProg && !initQuadProgram()) return false;
    if (!m_vao) {
        glGenVertexArrays(1, &m_vao);
        glGenBuffers(1, &m_vbo);
        glBindVertexArray(m_vao);
        glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(float) * 16, nullptr, GL_DYNAMIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, (void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(float) * 4, (void*)(sizeof(float) * 2));
    }
    return true;
}

bool CLiquidGlassEngine::ensureSnapshotFB(int w, int h) {
    if (w <= 0 || h <= 0) return false;
    if (m_snapFB && m_snapTex && m_snapW == w && m_snapH == h) return true;

    if (m_snapFB) glDeleteFramebuffers(1, &m_snapFB);
    if (m_snapTex) glDeleteTextures(1, &m_snapTex);

    glGenTextures(1, &m_snapTex);
    glBindTexture(GL_TEXTURE_2D, m_snapTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &m_snapFB);
    glBindFramebuffer(GL_FRAMEBUFFER, m_snapFB);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_snapTex, 0);

    m_snapW = w;
    m_snapH = h;
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

bool CLiquidGlassEngine::captureBackdrop(GLuint curFB, int fbW, int fbH) {
    if (!ensureInit()) return false;
    GLStateGuard guard;
    if (!ensureSnapshotFB(fbW, fbH)) return false;

    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, curFB);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_snapFB);
    glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, fbW, fbH, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_snapTex);
    glGenerateMipmap(GL_TEXTURE_2D);
    return true;
}

bool CLiquidGlassEngine::beginFrame(int fbW, int fbH) {
    if (!ensureInit()) return false;
    auto& s = m_frameState;
    glGetIntegerv(GL_CURRENT_PROGRAM, &s.prevProg);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s.prevVAO);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &s.prevVBO);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &s.prevDrawFB);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &s.prevReadFB);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &s.prevActiveTex);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.prevTex2D);
    s.prevBlend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_BLEND_SRC_RGB, &s.prevBlendSrcRGB);
    glGetIntegerv(GL_BLEND_DST_RGB, &s.prevBlendDstRGB);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &s.prevBlendSrcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &s.prevBlendDstA);
    s.prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_VIEWPORT, s.prevViewport);
    s.active = true;

    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, fbW, fbH);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    return true;
}

void CLiquidGlassEngine::endFrame() {
    auto& s = m_frameState;
    if (!s.active) return;
    s.active = false;
    glViewport(s.prevViewport[0], s.prevViewport[1], s.prevViewport[2], s.prevViewport[3]);
    if (s.prevScissor) glEnable(GL_SCISSOR_TEST);
    else glDisable(GL_SCISSOR_TEST);
    glBlendFuncSeparate(s.prevBlendSrcRGB, s.prevBlendDstRGB, s.prevBlendSrcA, s.prevBlendDstA);
    if (s.prevBlend) glEnable(GL_BLEND);
    else glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, s.prevTex2D);
    glActiveTexture(s.prevActiveTex);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s.prevDrawFB);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s.prevReadFB);
    glBindBuffer(GL_ARRAY_BUFFER, s.prevVBO);
    glBindVertexArray(s.prevVAO);
    glUseProgram(s.prevProg);
}

void CLiquidGlassEngine::drawGlassCard(const SGlassParams& p, int fbW, int fbH) {
    if (!m_glassProg || !m_snapTex || fbW <= 0 || fbH <= 0) return;

    const float qx = p.x - p.glassPad;
    const float qy = p.y - p.glassPad;
    const float qw = p.w + p.glassPad * 2.0f;
    const float qh = p.h + p.glassPad * 2.0f;

    const float x0 = (qx / fbW) * 2.0f - 1.0f;
    const float x1 = ((qx + qw) / fbW) * 2.0f - 1.0f;
    // Hyprland currentFB has y=0 at top in screen coords -> NDC y = -1 at top, +1 at bottom
    const float y0 = (qy / fbH) * 2.0f - 1.0f;
    const float y1 = ((qy + qh) / fbH) * 2.0f - 1.0f;

    const float verts[16] = {
        x0, y0, 0.0f, 0.0f,
        x0, y1, 0.0f, 1.0f,
        x1, y0, 1.0f, 0.0f,
        x1, y1, 1.0f, 1.0f,
    };

    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, fbW, fbH);

    glUseProgram(m_glassProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_snapTex);
    glUniform1i(m_u.src, 0);

    glUniform1f(m_u.qt_Opacity, p.opacity);
    glUniform2f(m_u.itemSize, qw, qh);
    glUniform4f(m_u.radii, p.radii[0], p.radii[1], p.radii[2], p.radii[3]);
    glUniform4f(m_u.tintColor, p.tintColor[0], p.tintColor[1], p.tintColor[2], p.tintColor[3]);
    glUniform1f(m_u.bezel, p.bezel);
    glUniform1f(m_u.thickness, p.thickness);
    glUniform1f(m_u.ior, p.ior);
    glUniform1f(m_u.dispersion, p.dispersion);
    glUniform1f(m_u.frost, p.frost);
    glUniform1f(m_u.rim, p.rim);
    glUniform1f(m_u.saturation, p.saturation);
    glUniform1f(m_u.tintAmount, p.tintAmount);

    // Map card UV (0..1) into backdrop texture coordinates
    const float uX = qx / fbW;
    const float uW = qw / fbW;
    const float uY = qy / fbH;
    const float uH = qh / fbH;
    glUniform4f(m_u.srcRect, uX, uY, uW, uH);

    glUniform2f(m_u.cursor, p.cursorX + p.glassPad, p.cursorY + p.glassPad);
    glUniform1f(m_u.hover, p.hover);
    glUniform1f(m_u.clear, p.clear);
    glUniform1f(m_u.glassPad, p.glassPad);
    glUniform1f(m_u.shadowAmt, p.shadowAmt);
    glUniform1f(m_u.energy, p.energy);
    glUniform1f(m_u.nest, 0.0f);
    glUniform1f(m_u.morph, 0.0f);
    glUniform1f(m_u.motion, p.motion);
    glUniform4f(m_u.sampleBounds, 0.0f, 0.0f, 1.0f, 1.0f);
    glUniform1f(m_u.unpremul, 1.0f);
    glUniform4f(m_u.fieldInfo, 0.0f, 0.0f, 0.0f, 0.0f);

    for (int i = 0; i < 6; ++i) {
        if (m_u.fs[i] >= 0) glUniform4f(m_u.fs[i], 0.f, 0.f, 0.f, 0.f);
        if (m_u.fr[i] >= 0) glUniform4f(m_u.fr[i], 0.f, 0.f, 0.f, 0.f);
    }
    for (int i = 0; i < 2; ++i) {
        if (m_u.fk[i] >= 0) glUniform4f(m_u.fk[i], 0.f, 0.f, 0.f, 0.f);
        if (m_u.fo[i] >= 0) glUniform4f(m_u.fo[i], 0.f, 0.f, 0.f, 0.f);
    }

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void CLiquidGlassEngine::drawTextureQuad(GLuint texID, float x, float y, float w, float h, int fbW, int fbH, float alpha) {
    if (!m_quadProg || !texID || fbW <= 0 || fbH <= 0) return;

    const float x0 = (x / fbW) * 2.0f - 1.0f;
    const float x1 = ((x + w) / fbW) * 2.0f - 1.0f;
    const float y0 = (y / fbH) * 2.0f - 1.0f;
    const float y1 = ((y + h) / fbH) * 2.0f - 1.0f;

    const float verts[16] = {
        x0, y0, 0.0f, 0.0f,
        x0, y1, 0.0f, 1.0f,
        x1, y0, 1.0f, 0.0f,
        x1, y1, 1.0f, 1.0f,
    };

    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, fbW, fbH);

    glUseProgram(m_quadProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texID);
    glUniform1i(m_qTex, 0);
    glUniform1f(m_qAlpha, alpha);

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
