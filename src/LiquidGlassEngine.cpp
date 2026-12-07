#include "LiquidGlassEngine.hpp"

CLiquidGlassEngine g_glassEngine;
#include "liquid_glass_shader.hpp"
#include <EGL/egl.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

struct GLStateGuard {
    GLint prevProg = 0;
    GLint prevVAO = 0;
    GLint prevVBO = 0;
    GLint prevDrawFB = 0;
    GLint prevReadFB = 0;
    GLint prevPackPBO = 0;
    GLint prevActiveTex = 0;
    GLint prevTex2D = 0;
    GLboolean prevBlend = GL_FALSE;
    GLint prevBlendSrcRGB = 0, prevBlendDstRGB = 0, prevBlendSrcA = 0, prevBlendDstA = 0;
    GLboolean prevScissor = GL_FALSE;
    GLint prevViewport[4] = {};
    GLint prevScissorBox[4] = {};

    GLStateGuard() {
        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVAO);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevVBO);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDrawFB);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &prevReadFB);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &prevPackPBO);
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
        glGetIntegerv(GL_SCISSOR_BOX, prevScissorBox);
    }

    ~GLStateGuard() {
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
        glScissor(prevScissorBox[0], prevScissorBox[1], prevScissorBox[2], prevScissorBox[3]);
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
        glBindBuffer(GL_PIXEL_PACK_BUFFER, prevPackPBO);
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
    glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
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

uint64_t fnv1a64(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

GLuint linkProgramCached(const char* name, const char* vsSrc, const char* fsSrc) {
    GLint numFormats = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &numFormats);
    const char* home = std::getenv("HOME");
    std::string cachePath;
    if (numFormats > 0 && home && *home) {
        const char* ren = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        std::string keyStr = std::string(vsSrc) + "\n" + fsSrc + "\n" + (ren ? ren : "") + "\n" + (ver ? ver : "");
        char hex[32];
        std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(fnv1a64(keyStr)));
        std::string dir = std::string(home) + "/.cache/goldengate/shaders";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        cachePath = dir + "/" + name + "-" + hex + ".bin";

        std::ifstream in(cachePath, std::ios::binary);
        if (in.is_open()) {
            uint32_t fmt = 0, len = 0;
            if (in.read(reinterpret_cast<char*>(&fmt), sizeof(fmt)) &&
                in.read(reinterpret_cast<char*>(&len), sizeof(len)) &&
                len > 0 && len < 16 * 1024 * 1024) {
                std::vector<uint8_t> bin(len);
                if (in.read(reinterpret_cast<char*>(bin.data()), len)) {
                    GLuint prog = glCreateProgram();
                    glProgramBinary(prog, static_cast<GLenum>(fmt), bin.data(), static_cast<GLsizei>(len));
                    GLint ok = 0;
                    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
                    if (ok) return prog;
                    glDeleteProgram(prog);
                }
            }
        }
    }

    GLuint prog = linkProgram(vsSrc, fsSrc);
    if (prog && !cachePath.empty()) {
        GLint binLen = 0;
        glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &binLen);
        if (binLen > 0 && binLen < 16 * 1024 * 1024) {
            std::vector<uint8_t> bin(static_cast<size_t>(binLen));
            GLenum fmt = 0;
            GLsizei outLen = 0;
            glGetProgramBinary(prog, binLen, &outLen, &fmt, bin.data());
            if (outLen > 0) {
                std::string tmpPath = cachePath + ".tmp";
                std::ofstream out(tmpPath, std::ios::binary);
                if (out.is_open()) {
                    uint32_t f32 = static_cast<uint32_t>(fmt);
                    uint32_t l32 = static_cast<uint32_t>(outLen);
                    out.write(reinterpret_cast<const char*>(&f32), sizeof(f32));
                    out.write(reinterpret_cast<const char*>(&l32), sizeof(l32));
                    out.write(reinterpret_cast<const char*>(bin.data()), outLen);
                    out.close();
                    std::error_code ec;
                    std::filesystem::rename(tmpPath, cachePath, ec);
                }
            }
        }
    }
    return prog;
}

const char* kQuadFragSrc = R"GLSL(#version 300 es
precision highp float;
in vec2 qt_TexCoord0;
out vec4 fragColor;
uniform sampler2D uTex;
uniform float uAlpha;
uniform float uDarkInk;
uniform float uBlur;
uniform vec2 uTexel;
void main() {
    vec4 c;
    if (uBlur <= 0.01) {
        c = texture(uTex, qt_TexCoord0);
    } else {
        vec2 o = uTexel * uBlur;
        vec2 d = o * 0.70710678;
        c  = texture(uTex, qt_TexCoord0) * 0.22;
        c += texture(uTex, qt_TexCoord0 + vec2( o.x, 0.0)) * 0.12;
        c += texture(uTex, qt_TexCoord0 + vec2(-o.x, 0.0)) * 0.12;
        c += texture(uTex, qt_TexCoord0 + vec2(0.0,  o.y)) * 0.12;
        c += texture(uTex, qt_TexCoord0 + vec2(0.0, -o.y)) * 0.12;
        c += texture(uTex, qt_TexCoord0 + vec2( d.x,  d.y)) * 0.075;
        c += texture(uTex, qt_TexCoord0 + vec2(-d.x,  d.y)) * 0.075;
        c += texture(uTex, qt_TexCoord0 + vec2( d.x, -d.y)) * 0.075;
        c += texture(uTex, qt_TexCoord0 + vec2(-d.x, -d.y)) * 0.075;
    }
    float glyph = max(c.r, max(c.g, c.b));
    vec4 darkVer = vec4(vec3(0.06, 0.07, 0.09) * glyph, glyph);
    fragColor = mix(c, darkVer, uDarkInk) * uAlpha;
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
        if (m_regFB) glDeleteFramebuffers(1, &m_regFB);
        if (m_regTex) glDeleteTextures(1, &m_regTex);
        if (m_frozenFB) glDeleteFramebuffers(1, &m_frozenFB);
        if (m_frozenTex) glDeleteTextures(1, &m_frozenTex);
        if (m_whiteTex) glDeleteTextures(1, &m_whiteTex);
        if (m_lumaFB) glDeleteFramebuffers(1, &m_lumaFB);
        if (m_lumaTex) glDeleteTextures(1, &m_lumaTex);
        if (m_lumaPBO[0] || m_lumaPBO[1]) glDeleteBuffers(2, m_lumaPBO);
        if (m_vbo) glDeleteBuffers(1, &m_vbo);
        if (m_vao) glDeleteVertexArrays(1, &m_vao);
        if (m_glassProg) glDeleteProgram(m_glassProg);
        if (m_quadProg) glDeleteProgram(m_quadProg);
    }
    m_snapFB = m_snapTex = m_regFB = m_regTex = m_frozenFB = m_frozenTex = m_whiteTex = m_lumaFB = m_lumaTex = m_vbo = m_vao = m_glassProg = m_quadProg = 0;
    m_lumaPBO[0] = m_lumaPBO[1] = 0;
    m_lumaPboPrimed = m_lumaValid = m_useRegionSnap = false;
    m_snapW = m_snapH = m_regTexW = m_regTexH = m_frozenW = m_frozenH = 0;
}

void CLiquidGlassEngine::releaseFrozenFrame() {
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
        if (m_frozenFB) glDeleteFramebuffers(1, &m_frozenFB);
        if (m_frozenTex) glDeleteTextures(1, &m_frozenTex);
    }
    m_frozenFB = m_frozenTex = 0;
    m_frozenW = m_frozenH = 0;
}

bool CLiquidGlassEngine::initGlassProgram() {
    m_glassProg = linkProgramCached("liquid_glass", kLiquidGlassVertSrc, kLiquidGlassFragSrc);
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
    m_quadProg = linkProgramCached("quad", kLiquidGlassVertSrc, kQuadFragSrc);
    if (!m_quadProg) return false;
    m_qTex = glGetUniformLocation(m_quadProg, "uTex");
    m_qAlpha = glGetUniformLocation(m_quadProg, "uAlpha");
    m_qDarkInk = glGetUniformLocation(m_quadProg, "uDarkInk");
    m_qBlur = glGetUniformLocation(m_quadProg, "uBlur");
    m_qTexel = glGetUniformLocation(m_quadProg, "uTexel");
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
    int hw = std::max(1, w / 2);
    int hh = std::max(1, h / 2);
    if (m_snapFB && m_snapTex && m_snapW == hw && m_snapH == hh) return true;

    if (m_snapFB) glDeleteFramebuffers(1, &m_snapFB);
    if (m_snapTex) glDeleteTextures(1, &m_snapTex);

    glGenTextures(1, &m_snapTex);
    glBindTexture(GL_TEXTURE_2D, m_snapTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, hw, hh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &m_snapFB);
    glBindFramebuffer(GL_FRAMEBUFFER, m_snapFB);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_snapTex, 0);

    m_snapW = hw;
    m_snapH = hh;
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

bool CLiquidGlassEngine::captureBackdrop(GLuint curFB, int fbW, int fbH, bool withLuma) {
    if (!ensureInit()) return false;
    GLStateGuard guard;
    if (!ensureSnapshotFB(fbW, fbH)) return false;

    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, curFB);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_snapFB);
    glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, m_snapW, m_snapH, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_snapTex);
    glGenerateMipmap(GL_TEXTURE_2D);
    m_useRegionSnap = false;
    if (withLuma) captureLuma(curFB, fbW, fbH);
    return true;
}

bool CLiquidGlassEngine::captureBackdropRegion(GLuint curFB, int fbW, int fbH, int rx, int ry, int rw, int rh) {
    if (!ensureInit() || fbW <= 0 || fbH <= 0 || rw <= 0 || rh <= 0) return false;
    int tw = std::max(1, rw / 2);
    int th = std::max(1, rh / 2);
    GLStateGuard guard;
    if (!m_regFB || !m_regTex || m_regTexW != tw || m_regTexH != th) {
        if (m_regFB) glDeleteFramebuffers(1, &m_regFB);
        if (m_regTex) glDeleteTextures(1, &m_regTex);
        glGenTextures(1, &m_regTex);
        glBindTexture(GL_TEXTURE_2D, m_regTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &m_regFB);
        glBindFramebuffer(GL_FRAMEBUFFER, m_regFB);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_regTex, 0);
        m_regTexW = tw;
        m_regTexH = th;
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    }

    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, curFB);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_regFB);
    glBlitFramebuffer(rx, ry, rx + rw, ry + rh, 0, 0, tw, th, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_regTex);
    glGenerateMipmap(GL_TEXTURE_2D);
    m_useRegionSnap = true;
    m_regX = rx;
    m_regY = ry;
    m_regW = rw;
    m_regH = rh;
    return true;
}

bool CLiquidGlassEngine::captureFrozenFrame(GLuint curFB, int fbW, int fbH, std::vector<uint8_t>* outRgba) {
    if (!ensureInit() || fbW <= 0 || fbH <= 0) return false;
    GLStateGuard guard;
    if (!m_frozenFB || !m_frozenTex || m_frozenW != fbW || m_frozenH != fbH) {
        if (m_frozenFB) glDeleteFramebuffers(1, &m_frozenFB);
        if (m_frozenTex) glDeleteTextures(1, &m_frozenTex);
        glGenTextures(1, &m_frozenTex);
        glBindTexture(GL_TEXTURE_2D, m_frozenTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fbW, fbH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &m_frozenFB);
        glBindFramebuffer(GL_FRAMEBUFFER, m_frozenFB);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_frozenTex, 0);
        m_frozenW = fbW;
        m_frozenH = fbH;
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    }

    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, curFB);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_frozenFB);
    glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, fbW, fbH, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    if (outRgba) {
        outRgba->resize(static_cast<size_t>(fbW) * fbH * 4);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_frozenFB);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, outRgba->data());
    }
    return true;
}

bool CLiquidGlassEngine::readFrozenRegion(int x, int y, int w, int h, std::vector<uint8_t>& outRgba) {
    if (!m_frozenFB || m_frozenW <= 0 || m_frozenH <= 0) return false;
    int x0 = std::clamp(x, 0, m_frozenW);
    int y0 = std::clamp(y, 0, m_frozenH);
    int x1 = std::clamp(x + w, 0, m_frozenW);
    int y1 = std::clamp(y + h, 0, m_frozenH);
    int cw = x1 - x0;
    int ch = y1 - y0;
    if (cw <= 0 || ch <= 0) return false;

    GLStateGuard guard;
    GLint prevAlign = 4;
    glGetIntegerv(GL_PACK_ALIGNMENT, &prevAlign);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_frozenFB);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    outRgba.resize(static_cast<size_t>(cw) * ch * 4);
    glReadPixels(x0, y0, cw, ch, GL_RGBA, GL_UNSIGNED_BYTE, outRgba.data());
    glPixelStorei(GL_PACK_ALIGNMENT, prevAlign);
    return true;
}

void CLiquidGlassEngine::captureLuma(GLuint srcFB, int fbW, int fbH) {
    if (!ensureInit() || fbW <= 0 || fbH <= 0) return;
    auto now = std::chrono::steady_clock::now();
    if (m_lumaValid && m_lastLumaTime != std::chrono::steady_clock::time_point{} &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastLumaTime).count() < 80) {
        return;
    }
    m_lastLumaTime = now;
    if (!m_lumaFB) {
        glGenTextures(1, &m_lumaTex);
        glBindTexture(GL_TEXTURE_2D, m_lumaTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kLumaW, kLumaH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glGenFramebuffers(1, &m_lumaFB);
        glBindFramebuffer(GL_FRAMEBUFFER, m_lumaFB);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_lumaTex, 0);
        glGenBuffers(2, m_lumaPBO);
        for (int i = 0; i < 2; ++i) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, m_lumaPBO[i]);
            glBufferData(GL_PIXEL_PACK_BUFFER, kLumaW * kLumaH * 4, nullptr, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }

    GLStateGuard guard;
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFB);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_lumaFB);
    glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, kLumaW, kLumaH, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_lumaFB);
    int cur = m_lumaPboIdx;
    int prev = 1 - cur;

    if (!m_lumaPboPrimed) {
        uint8_t tmp[kLumaW * kLumaH * 4];
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glReadPixels(0, 0, kLumaW, kLumaH, GL_RGBA, GL_UNSIGNED_BYTE, tmp);
        for (int i = 0; i < kLumaW * kLumaH; ++i) {
            int lum = (54 * tmp[i * 4] + 183 * tmp[i * 4 + 1] + 19 * tmp[i * 4 + 2]) >> 8;
            m_lumaGrid[i] = static_cast<uint8_t>(std::clamp(lum, 0, 255));
        }
        m_lumaValid = true;
        m_lumaPboPrimed = true;
    }

    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_lumaPBO[cur]);
    glReadPixels(0, 0, kLumaW, kLumaH, GL_RGBA, GL_UNSIGNED_BYTE, 0);

    glBindBuffer(GL_PIXEL_PACK_BUFFER, m_lumaPBO[prev]);
    if (const auto* ptr = static_cast<const uint8_t*>(glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, kLumaW * kLumaH * 4, GL_MAP_READ_BIT))) {
        for (int i = 0; i < kLumaW * kLumaH; ++i) {
            int lum = (54 * ptr[i * 4] + 183 * ptr[i * 4 + 1] + 19 * ptr[i * 4 + 2]) >> 8;
            m_lumaGrid[i] = static_cast<uint8_t>(std::clamp(lum, 0, 255));
        }
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        m_lumaValid = true;
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    m_lumaPboIdx = prev;
}

void CLiquidGlassEngine::beginAdaptiveFrame(float dt) {
    m_adaptDt = std::clamp(dt, 0.001f, 0.05f);
    m_adaptiveAnimating = false;
}

float CLiquidGlassEngine::sampleBackdropLuma(float x, float y, float w, float h, int fbW, int fbH) const {
    if (!m_lumaValid || fbW <= 0 || fbH <= 0) return 0.2f;
    int x0 = std::clamp(static_cast<int>((x / fbW) * kLumaW), 0, kLumaW - 1);
    int x1 = std::clamp(static_cast<int>(((x + std::max(1.0f, w)) / fbW) * kLumaW), x0, kLumaW - 1);
    int y0 = std::clamp(static_cast<int>((y / fbH) * kLumaH), 0, kLumaH - 1);
    int y1 = std::clamp(static_cast<int>(((y + std::max(1.0f, h)) / fbH) * kLumaH), y0, kLumaH - 1);

    uint32_t sum = 0;
    uint32_t cnt = 0;
    for (int gy = y0; gy <= y1; ++gy) {
        const int row = gy * kLumaW;
        for (int gx = x0; gx <= x1; ++gx) {
            sum += m_lumaGrid[row + gx];
            cnt++;
        }
    }
    return cnt ? (static_cast<float>(sum) / (255.0f * static_cast<float>(cnt))) : 0.2f;
}

float CLiquidGlassEngine::adaptiveInk(const std::string& id, float x, float y, float w, float h, int fbW, int fbH,
                                      std::array<float, 4> tintColor, float tintAmount) {
    float rawLuma = sampleBackdropLuma(x, y, w, h, fbW, fbH);
    float effLuma = rawLuma;
    if (tintAmount > 0.001f) {
        float tLuma = 0.2126f * tintColor[0] + 0.7152f * tintColor[1] + 0.0722f * tintColor[2];
        float mixA = std::clamp(tintAmount * 0.42f, 0.0f, 0.85f);
        effLuma = rawLuma * (1.0f - mixA) + tLuma * mixA + 0.04f;
    }

    auto& e = m_adaptiveInk[id];
    if (!e.init) {
        e.target = (effLuma > 0.52f) ? 1.0f : 0.0f;
        e.cur = e.target;
        e.init = true;
        return e.cur;
    }
    if (e.target < 0.5f && effLuma > 0.56f) e.target = 1.0f;
    else if (e.target > 0.5f && effLuma < 0.46f) e.target = 0.0f;

    if (std::abs(e.target - e.cur) > 0.003f) {
        e.cur += (e.target - e.cur) * (1.0f - std::exp(-14.0f * m_adaptDt));
        m_adaptiveAnimating = true;
    } else {
        e.cur = e.target;
    }
    return e.cur;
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
    glGetIntegerv(GL_SCISSOR_BOX, s.prevScissorBox);
    s.active = true;
    m_clipActive = false;
    m_quadBlur = 0.0f;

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
    m_clipActive = false;
    m_quadBlur = 0.0f;
    m_useRegionSnap = false;
    glViewport(s.prevViewport[0], s.prevViewport[1], s.prevViewport[2], s.prevViewport[3]);
    glScissor(s.prevScissorBox[0], s.prevScissorBox[1], s.prevScissorBox[2], s.prevScissorBox[3]);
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

void CLiquidGlassEngine::pushClip(int x, int y, int w, int h) {
    m_clipBox[0] = x;
    m_clipBox[1] = y;
    m_clipBox[2] = std::max(0, w);
    m_clipBox[3] = std::max(0, h);
    m_clipActive = true;
    glEnable(GL_SCISSOR_TEST);
    glScissor(m_clipBox[0], m_clipBox[1], m_clipBox[2], m_clipBox[3]);
}

void CLiquidGlassEngine::popClip() {
    m_clipActive = false;
    glDisable(GL_SCISSOR_TEST);
    glScissor(m_frameState.prevScissorBox[0], m_frameState.prevScissorBox[1],
              m_frameState.prevScissorBox[2], m_frameState.prevScissorBox[3]);
}

void CLiquidGlassEngine::drawGlassCard(const SGlassParams& p, int fbW, int fbH) {
    GLuint srcTex = (m_useRegionSnap && m_regTex) ? m_regTex : m_snapTex;
    if (!m_glassProg || !srcTex || fbW <= 0 || fbH <= 0) return;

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

    if (m_clipActive) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(m_clipBox[0], m_clipBox[1], m_clipBox[2], m_clipBox[3]);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, fbW, fbH);

    glUseProgram(m_glassProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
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
    const bool reg = (m_useRegionSnap && m_regTex && m_regW > 0 && m_regH > 0);
    const float uX = reg ? (qx - m_regX) / m_regW : (qx / fbW);
    const float uW = reg ? (qw / m_regW) : (qw / fbW);
    const float uY = reg ? (qy - m_regY) / m_regH : (qy / fbH);
    const float uH = reg ? (qh / m_regH) : (qh / fbH);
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

void CLiquidGlassEngine::drawTextureQuad(GLuint texID, float x, float y, float w, float h, int fbW, int fbH, float alpha, float darkInk) {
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

    if (m_clipActive) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(m_clipBox[0], m_clipBox[1], m_clipBox[2], m_clipBox[3]);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, fbW, fbH);

    glUseProgram(m_quadProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texID);
    glUniform1i(m_qTex, 0);
    glUniform1f(m_qAlpha, alpha);
    glUniform1f(m_qDarkInk, darkInk);
    glUniform1f(m_qBlur, m_quadBlur);
    glUniform2f(m_qTexel, 1.0f / std::max(1.0f, w), 1.0f / std::max(1.0f, h));

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void CLiquidGlassEngine::drawTextureQuadUV(GLuint texID, float x, float y, float w, float h, float u0, float v0, float u1, float v1, int fbW, int fbH, float alpha) {
    if (!m_quadProg || !texID || fbW <= 0 || fbH <= 0) return;

    const float x0 = (x / fbW) * 2.0f - 1.0f;
    const float x1 = ((x + w) / fbW) * 2.0f - 1.0f;
    const float y0 = (y / fbH) * 2.0f - 1.0f;
    const float y1 = ((y + h) / fbH) * 2.0f - 1.0f;

    const float verts[16] = {
        x0, y0, u0, v0,
        x0, y1, u0, v1,
        x1, y0, u1, v0,
        x1, y1, u1, v1,
    };

    if (m_clipActive) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(m_clipBox[0], m_clipBox[1], m_clipBox[2], m_clipBox[3]);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, fbW, fbH);

    glUseProgram(m_quadProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texID);
    glUniform1i(m_qTex, 0);
    glUniform1f(m_qAlpha, alpha);
    glUniform1f(m_qDarkInk, 0.0f);
    glUniform1f(m_qBlur, 0.0f);
    glUniform2f(m_qTexel, 0.0f, 0.0f);

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void CLiquidGlassEngine::drawSolidRect(float x, float y, float w, float h, float r, float g, float b, float a, int fbW, int fbH) {
    if (!m_quadProg || fbW <= 0 || fbH <= 0 || w <= 0.f || h <= 0.f || a <= 0.001f) return;
    if (!m_whiteTex) {
        const uint8_t px[4] = {255, 255, 255, 255};
        glGenTextures(1, &m_whiteTex);
        glBindTexture(GL_TEXTURE_2D, m_whiteTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    const uint8_t pm[4] = {
        static_cast<uint8_t>(std::clamp(r * a * 255.0f, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(g * a * 255.0f, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(b * a * 255.0f, 0.0f, 255.0f)),
        static_cast<uint8_t>(std::clamp(a * 255.0f, 0.0f, 255.0f))
    };
    glBindTexture(GL_TEXTURE_2D, m_whiteTex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pm);
    drawTextureQuadUV(m_whiteTex, x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, fbW, fbH, 1.0f);
}
