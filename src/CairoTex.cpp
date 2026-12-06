#include "CairoTex.hpp"

CCairoTexCache g_texCache;
#include <EGL/egl.h>
#include <jpeglib.h>
#include <librsvg/rsvg.h>
#include <pango/pangocairo.h>
#include <png.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

void CCairoTexCache::clear() {
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
        for (auto& [k, t] : m_cache) {
            if (t.id) glDeleteTextures(1, &t.id);
        }
    }
    m_cache.clear();
}

namespace {

bool decodePngPremul(const std::string& path, int& outW, int& outH, std::vector<uint8_t>& outRgba) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;

    uint8_t sig[8] = {};
    if (std::fread(sig, 1, 8, fp) != 8 || png_sig_cmp(sig, 0, 8) != 0) {
        std::fclose(fp);
        return false;
    }

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) {
        std::fclose(fp);
        return false;
    }
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        std::fclose(fp);
        return false;
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        return false;
    }

    png_init_io(png, fp);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);

    outW = static_cast<int>(png_get_image_width(png, info));
    outH = static_cast<int>(png_get_image_height(png, info));
    png_byte colorType = png_get_color_type(png, info);
    png_byte bitDepth = png_get_bit_depth(png, info);

    if (bitDepth == 16) png_set_strip_16(png);
    if (colorType == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (colorType == PNG_COLOR_TYPE_GRAY && bitDepth < 8) png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (colorType == PNG_COLOR_TYPE_RGB || colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_PALETTE) {
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);
    }
    if (colorType == PNG_COLOR_TYPE_GRAY || colorType == PNG_COLOR_TYPE_GRAY_ALPHA) {
        png_set_gray_to_rgb(png);
    }

    png_read_update_info(png, info);
    if (outW <= 0 || outH <= 0) {
        png_destroy_read_struct(&png, &info, nullptr);
        std::fclose(fp);
        return false;
    }

    outRgba.resize(static_cast<size_t>(outW) * outH * 4);
    std::vector<png_bytep> rows(static_cast<size_t>(outH));
    for (int y = 0; y < outH; ++y) {
        rows[y] = outRgba.data() + static_cast<size_t>(y) * outW * 4;
    }
    png_read_image(png, rows.data());
    png_destroy_read_struct(&png, &info, nullptr);
    std::fclose(fp);

    for (size_t i = 0; i < outRgba.size(); i += 4) {
        uint8_t a = outRgba[i + 3];
        if (a < 255) {
            outRgba[i + 0] = static_cast<uint8_t>((outRgba[i + 0] * a + 127) / 255);
            outRgba[i + 1] = static_cast<uint8_t>((outRgba[i + 1] * a + 127) / 255);
            outRgba[i + 2] = static_cast<uint8_t>((outRgba[i + 2] * a + 127) / 255);
        }
    }
    return true;
}

bool decodeJpegPremul(const std::string& path, int& outW, int& outH, std::vector<uint8_t>& outRgba) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;

    struct jpeg_decompress_struct cinfo{};
    struct jpeg_error_mgr jerr{};
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_decompress(&cinfo);
    jpeg_stdio_src(&cinfo, fp);
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        std::fclose(fp);
        return false;
    }
    cinfo.out_color_space = JCS_RGB;
    jpeg_start_decompress(&cinfo);

    outW = static_cast<int>(cinfo.output_width);
    outH = static_cast<int>(cinfo.output_height);
    if (outW <= 0 || outH <= 0) {
        jpeg_finish_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);
        std::fclose(fp);
        return false;
    }

    outRgba.resize(static_cast<size_t>(outW) * outH * 4);
    std::vector<uint8_t> rowBuf(static_cast<size_t>(outW) * 3);
    while (cinfo.output_scanline < cinfo.output_height) {
        uint8_t* ptr = rowBuf.data();
        jpeg_read_scanlines(&cinfo, &ptr, 1);
        int y = static_cast<int>(cinfo.output_scanline) - 1;
        uint8_t* dst = outRgba.data() + static_cast<size_t>(y) * outW * 4;
        for (int x = 0; x < outW; ++x) {
            dst[x * 4 + 0] = rowBuf[x * 3 + 0];
            dst[x * 4 + 1] = rowBuf[x * 3 + 1];
            dst[x * 4 + 2] = rowBuf[x * 3 + 2];
            dst[x * 4 + 3] = 255;
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    std::fclose(fp);
    return true;
}

bool decodeImagePremul(const std::string& path, int& outW, int& outH, std::vector<uint8_t>& outRgba) {
    if (decodePngPremul(path, outW, outH, outRgba)) return true;
    return decodeJpegPremul(path, outW, outH, outRgba);
}

std::vector<uint8_t> scalePremulRgba(const uint8_t* src, int sw, int sh, int dw, int dh) {
    std::vector<uint8_t> dst(static_cast<size_t>(dw) * dh * 4);
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return dst;
    if (sw == dw && sh == dh) {
        std::memcpy(dst.data(), src, dst.size());
        return dst;
    }
    const float sx = static_cast<float>(sw) / static_cast<float>(dw);
    const float sy = static_cast<float>(sh) / static_cast<float>(dh);
    for (int y = 0; y < dh; ++y) {
        float fy = std::clamp((y + 0.5f) * sy - 0.5f, 0.0f, static_cast<float>(sh - 1));
        int y0 = static_cast<int>(fy);
        int y1 = std::min(y0 + 1, sh - 1);
        float wy = fy - y0;
        for (int x = 0; x < dw; ++x) {
            float fx = std::clamp((x + 0.5f) * sx - 0.5f, 0.0f, static_cast<float>(sw - 1));
            int x0 = static_cast<int>(fx);
            int x1 = std::min(x0 + 1, sw - 1);
            float wx = fx - x0;
            const uint8_t* p00 = src + (static_cast<size_t>(y0) * sw + x0) * 4;
            const uint8_t* p10 = src + (static_cast<size_t>(y0) * sw + x1) * 4;
            const uint8_t* p01 = src + (static_cast<size_t>(y1) * sw + x0) * 4;
            const uint8_t* p11 = src + (static_cast<size_t>(y1) * sw + x1) * 4;
            uint8_t* d = dst.data() + (static_cast<size_t>(y) * dw + x) * 4;
            for (int c = 0; c < 4; ++c) {
                float v0 = p00[c] * (1.0f - wx) + p10[c] * wx;
                float v1 = p01[c] * (1.0f - wx) + p11[c] * wx;
                d[c] = static_cast<uint8_t>(std::clamp(v0 * (1.0f - wy) + v1 * wy + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    return dst;
}

} // namespace

SGLTex CCairoTexCache::uploadRgba(const uint8_t* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return {};
    GLuint tex = 0;
    glGenTextures(1, &tex);
    GLint prevTex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, prevTex);
    return {tex, w, h};
}

SGLTex CCairoTexCache::uploadCairo(cairo_surface_t* surf) {
    if (!surf) return {};
    cairo_surface_flush(surf);
    const int w = cairo_image_surface_get_width(surf);
    const int h = cairo_image_surface_get_height(surf);
    const int stride = cairo_image_surface_get_stride(surf);
    const unsigned char* data = cairo_image_surface_get_data(surf);
    if (w <= 0 || h <= 0 || !data) return {};

    // Convert Cairo ARGB32 (premultiplied BGRA on little-endian) -> RGBA8
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = data + y * stride;
        uint8_t* dst = rgba.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 2]; // R
            dst[x * 4 + 1] = src[x * 4 + 1]; // G
            dst[x * 4 + 2] = src[x * 4 + 0]; // B
            dst[x * 4 + 3] = src[x * 4 + 3]; // A
        }
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    GLint prevTex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, prevTex);
    return {tex, w, h};
}

SGLTex CCairoTexCache::getText(const std::string& text, const std::string& fontDesc, float r, float g, float b, float a, bool shadow) {
    const std::string key = "txt:" + text + "|" + fontDesc + "|" + std::to_string((int)(r * 255)) + "," + std::to_string((int)(g * 255)) + "," + std::to_string((int)(b * 255)) + "," + std::to_string((int)(a * 255)) + "|" + (shadow ? "s" : "n");
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* tmp = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cairo_t* crTmp = cairo_create(tmp);
    PangoLayout* layout = pango_cairo_create_layout(crTmp);
    PangoFontDescription* desc = pango_font_description_from_string(fontDesc.c_str());
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text.c_str(), -1);
    int tw = 0, th = 0;
    pango_layout_get_pixel_size(layout, &tw, &th);
    pango_font_description_free(desc);
    g_object_unref(layout);
    cairo_destroy(crTmp);
    cairo_surface_destroy(tmp);

    const int pad = shadow ? 3 : 1;
    const int cw = std::max(1, tw + pad * 2);
    const int ch = std::max(1, th + pad * 2);
    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cw, ch);
    cairo_t* cr = cairo_create(surf);
    layout = pango_cairo_create_layout(cr);
    desc = pango_font_description_from_string(fontDesc.c_str());
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text.c_str(), -1);

    if (shadow) {
        cairo_move_to(cr, pad, pad + 1.0);
        cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.45 * a);
        pango_cairo_show_layout(cr, layout);
    }
    cairo_move_to(cr, pad, pad);
    cairo_set_source_rgba(cr, r, g, b, a);
    pango_cairo_show_layout(cr, layout);

    pango_font_description_free(desc);
    g_object_unref(layout);
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    if (m_cache.size() > 2000) clear();
    m_cache[key] = tex;
    return tex;
}

SGLTex CCairoTexCache::getPng(const std::string& path, int targetSize) {
    const std::string key = "png:" + path + "|" + std::to_string(targetSize);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    int sw = 0, sh = 0;
    std::vector<uint8_t> rgba;
    if (!decodeImagePremul(path, sw, sh, rgba)) {
        m_cache[key] = {};
        return {};
    }

    int dw = sw, dh = sh;
    if (targetSize > 0 && (sw > targetSize || sh > targetSize)) {
        if (sw >= sh) {
            dw = targetSize;
            dh = std::max(1, static_cast<int>(std::round(static_cast<double>(sh) * targetSize / sw)));
        } else {
            dh = targetSize;
            dw = std::max(1, static_cast<int>(std::round(static_cast<double>(sw) * targetSize / sh)));
        }
        rgba = scalePremulRgba(rgba.data(), sw, sh, dw, dh);
    }

    SGLTex tex = uploadRgba(rgba.data(), dw, dh);
    m_cache[key] = tex;
    return tex;
}


SGLTex CCairoTexCache::getAppearanceIcon(int size) {
    const std::string key = "app:" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    double c = size * 0.5;
    double r = c - 1.5;
    cairo_arc(cr, c, c, r, 0, 2 * M_PI);
    cairo_set_source_rgba(cr, 1, 1, 1, 0.95);
    cairo_set_line_width(cr, 1.5);
    cairo_stroke(cr);
    cairo_arc(cr, c, c, r - 1.5, -M_PI_2, M_PI_2);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}


SGLTex CCairoTexCache::getSvgColor(const std::string& path, int size) {
    const std::string key = "svgc:" + path + "|" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    GError* err = nullptr;
    RsvgHandle* handle = rsvg_handle_new_from_file(path.c_str(), &err);
    if (err) g_error_free(err);
    if (!handle) {
        m_cache[key] = {};
        return {};
    }

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    RsvgRectangle vp{0.0, 0.0, (double)size, (double)size};
    rsvg_handle_render_document(handle, cr, &vp, nullptr);
    cairo_destroy(cr);
    g_object_unref(handle);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}


SGLTex CCairoTexCache::getCameraIcon(int size) {
    const std::string key = "cam:" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    double s = size;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.96);
    cairo_set_line_width(cr, 1.5);
    cairo_rectangle(cr, s * 0.12, s * 0.28, s * 0.76, s * 0.54);
    cairo_stroke(cr);
    cairo_arc(cr, s * 0.5, s * 0.55, s * 0.16, 0, 2 * M_PI);
    cairo_stroke(cr);
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}


SGLTex CCairoTexCache::getMissionIcon(int size) {
    const std::string key = "mis:" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    double s = size;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.96);
    cairo_set_line_width(cr, 1.4);
    cairo_rectangle(cr, s * 0.10, s * 0.18, s * 0.36, s * 0.28);
    cairo_rectangle(cr, s * 0.54, s * 0.18, s * 0.36, s * 0.28);
    cairo_rectangle(cr, s * 0.22, s * 0.56, s * 0.56, s * 0.28);
    cairo_stroke(cr);
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}


SGLTex CCairoTexCache::getSvgTinted(const std::string& path, int w, int h, float r, float g, float b, float a) {
    const std::string key = "svg:" + path + "|" + std::to_string(w) + "x" + std::to_string(h) + "|" + std::to_string((int)(r * 255)) + "," + std::to_string((int)(g * 255)) + "," + std::to_string((int)(b * 255)) + "," + std::to_string((int)(a * 255));
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    GError* err = nullptr;
    RsvgHandle* handle = rsvg_handle_new_from_file(path.c_str(), &err);
    if (err) g_error_free(err);
    if (!handle) {
        m_cache[key] = {};
        return {};
    }

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);
    RsvgRectangle vp{0.0, 0.0, (double)w, (double)h};
    rsvg_handle_render_document(handle, cr, &vp, nullptr);
    cairo_set_operator(cr, CAIRO_OPERATOR_IN);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_paint(cr);
    cairo_destroy(cr);
    g_object_unref(handle);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}




SGLTex CCairoTexCache::getControlCenterIcon(int w, int h) {
    const std::string key = "ccicon:" + std::to_string(w) + "x" + std::to_string(h);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);
    auto drawPill = [&](double py, bool knobLeft) {
        double pw = w - 2.0, ph = (h - 4.0) * 0.5, rad = ph * 0.5;
        cairo_new_sub_path(cr);
        cairo_arc(cr, 1.0 + pw - rad, py + rad, rad, -M_PI_2, M_PI_2);
        cairo_arc(cr, 1.0 + rad, py + rad, rad, M_PI_2, 3.0 * M_PI_2);
        cairo_close_path(cr);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.92);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);

        double kx = knobLeft ? (1.0 + rad) : (1.0 + pw - rad);
        cairo_arc(cr, kx, py + rad, rad * 0.65, 0.0, 2.0 * M_PI);
        cairo_fill(cr);
    };
    drawPill(1.0, true);
    drawPill(1.0 + (h - 4.0) * 0.5 + 2.0, false);
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}






SGLTex CCairoTexCache::getTrafficLight(int kind, bool focused, bool hovered, int size) {
    const std::string key = "tl:" + std::to_string(kind) + "|" + (focused ? "f" : "u") + "|" + (hovered ? "h" : "n") + "|" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    const double k = static_cast<double>(size) / 12.0;
    const double c = size * 0.5;
    const double r = c - 0.6 * k;

    if (!focused && !hovered) {
        cairo_arc(cr, c, c, r, 0, 2 * M_PI);
        cairo_set_source_rgba(cr, 0.55, 0.55, 0.58, 0.35);
        cairo_fill(cr);
    } else {
        // WacOS semaforo.h macOS 27 Golden Gate 3D gradients
        cairo_pattern_t* pat = cairo_pattern_create_linear(0, 0, 0, size);
        if (kind == 0) {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 254.0 / 255.0, 111.0 / 255.0, 100.0 / 255.0, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 0.8, 243.0 / 255.0, 139.0 / 255.0, 131.0 / 255.0, 1.0);
        } else if (kind == 1) {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 251.0 / 255.0, 185.0 / 255.0, 39.0 / 255.0, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 0.8, 254.0 / 255.0, 211.0 / 255.0, 66.0 / 255.0, 1.0);
        } else {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 96.0 / 255.0, 208.0 / 255.0, 40.0 / 255.0, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 0.8, 152.0 / 255.0, 218.0 / 255.0, 120.0 / 255.0, 1.0);
        }
        cairo_arc(cr, c, c, r, 0, 2 * M_PI);
        cairo_set_source(cr, pat);
        cairo_fill_preserve(cr);
        cairo_pattern_destroy(pat);

        cairo_set_line_width(cr, 0.7 * k);
        if (kind == 0) cairo_set_source_rgba(cr, 196.0 / 255.0, 9.0 / 255.0, 10.0 / 255.0, 0.75);
        else if (kind == 1) cairo_set_source_rgba(cr, 157.0 / 255.0, 89.0 / 255.0, 9.0 / 255.0, 0.75);
        else cairo_set_source_rgba(cr, 9.0 / 255.0, 85.0 / 255.0, 9.0 / 255.0, 0.75);
        cairo_stroke(cr);

        if (hovered) {
            cairo_set_line_width(cr, 1.35 * k);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            if (kind == 0) {
                cairo_set_source_rgba(cr, 0.30, 0.0, 0.0, 0.85);
                cairo_move_to(cr, c - 2.6 * k, c - 2.6 * k); cairo_line_to(cr, c + 2.6 * k, c + 2.6 * k);
                cairo_move_to(cr, c + 2.6 * k, c - 2.6 * k); cairo_line_to(cr, c - 2.6 * k, c + 2.6 * k);
                cairo_stroke(cr);
            } else if (kind == 1) {
                cairo_set_source_rgba(cr, 0.36, 0.24, 0.0, 0.85);
                cairo_move_to(cr, c - 3.0 * k, c); cairo_line_to(cr, c + 3.0 * k, c);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 0.0, 0.30, 0.05, 0.85);
                cairo_move_to(cr, c - 2.8 * k, c); cairo_line_to(cr, c + 2.8 * k, c);
                cairo_move_to(cr, c, c - 2.8 * k); cairo_line_to(cr, c, c + 2.8 * k);
                cairo_stroke(cr);
            }
        }
    }
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}






SGLTex CCairoTexCache::getSolidPill(int w, int h, float radius, float r, float g, float b, float a, float borderA) {
    const std::string key = "pill:" + std::to_string(w) + "x" + std::to_string(h) + "|" + std::to_string((int)radius) + "|" + std::to_string((int)(r * 255)) + "," + std::to_string((int)(g * 255)) + "," + std::to_string((int)(b * 255)) + "," + std::to_string((int)(a * 255)) + "|" + std::to_string((int)(borderA * 255));
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);
    double rad = std::min<double>(radius, std::min(w, h) * 0.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, w - rad, rad, rad, -M_PI_2, 0);
    cairo_arc(cr, w - rad, h - rad, rad, 0, M_PI_2);
    cairo_arc(cr, rad, h - rad, rad, M_PI_2, M_PI);
    cairo_arc(cr, rad, rad, rad, M_PI, 3 * M_PI_2);
    cairo_close_path(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    if (borderA > 0.01f) {
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, borderA);
        cairo_set_line_width(cr, 1.2);
        cairo_stroke(cr);
    } else {
        cairo_fill(cr);
    }
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}

SGLTex CCairoTexCache::getImageBox(const std::string& path, int w, int h, float radius) {
    const std::string key = "imgbox:" + path + "|" + std::to_string(w) + "x" + std::to_string(h) + "|" + std::to_string((int)radius);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    int sw = 0, sh = 0;
    std::vector<uint8_t> rgba;
    if (!decodeImagePremul(path, sw, sh, rgba) || w <= 0 || h <= 0) {
        m_cache[key] = {};
        return {};
    }
    rgba = scalePremulRgba(rgba.data(), sw, sh, w, h);

    cairo_surface_t* img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    unsigned char* dstData = cairo_image_surface_get_data(img);
    const int dstStride = cairo_image_surface_get_stride(img);
    for (int y = 0; y < h; ++y) {
        const uint8_t* s = rgba.data() + static_cast<size_t>(y) * w * 4;
        uint8_t* d = dstData + y * dstStride;
        for (int x = 0; x < w; ++x) {
            d[x * 4 + 0] = s[x * 4 + 2];
            d[x * 4 + 1] = s[x * 4 + 1];
            d[x * 4 + 2] = s[x * 4 + 0];
            d[x * 4 + 3] = s[x * 4 + 3];
        }
    }
    cairo_surface_mark_dirty(img);

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surf);
    double rad = std::min<double>(radius, std::min(w, h) * 0.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, w - rad, rad, rad, -M_PI_2, 0);
    cairo_arc(cr, w - rad, h - rad, rad, 0, M_PI_2);
    cairo_arc(cr, rad, h - rad, rad, M_PI_2, M_PI);
    cairo_arc(cr, rad, rad, rad, M_PI, 3 * M_PI_2);
    cairo_close_path(cr);
    cairo_clip(cr);
    cairo_set_source_surface(cr, img, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(img);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}

SGLTex CCairoTexCache::getImageBoxCover(const std::string& path, int w, int h) {
    const std::string key = "imgcov:" + path + "|" + std::to_string(w) + "x" + std::to_string(h);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    int sw = 0, sh = 0;
    std::vector<uint8_t> rgba;
    if (!decodeImagePremul(path, sw, sh, rgba) || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) {
        m_cache[key] = {};
        return {};
    }

    const float scale = std::max(static_cast<float>(w) / sw, static_cast<float>(h) / sh);
    const int rw = std::max(w, static_cast<int>(std::ceil(sw * scale)));
    const int rh = std::max(h, static_cast<int>(std::ceil(sh * scale)));
    std::vector<uint8_t> scaled = scalePremulRgba(rgba.data(), sw, sh, rw, rh);

    const int ox = std::max(0, (rw - w) / 2);
    const int oy = std::max(0, (rh - h) / 2);
    std::vector<uint8_t> cropped(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        std::memcpy(cropped.data() + static_cast<size_t>(y) * w * 4,
                    scaled.data() + (static_cast<size_t>(oy + y) * rw + ox) * 4,
                    static_cast<size_t>(w) * 4);
    }

    SGLTex tex = uploadRgba(cropped.data(), w, h);
    m_cache[key] = tex;
    return tex;
}

void CCairoTexCache::preloadIconsAsync(const std::vector<std::pair<std::string, int>>& items) {
    if (items.empty()) return;
    std::thread([this, items]() {
        std::vector<SPredecoded> batch;
        batch.reserve(items.size());
        for (const auto& [path, size] : items) {
            if (path.empty() || size <= 0) continue;
            if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".svg") == 0) {
                GError* err = nullptr;
                RsvgHandle* handle = rsvg_handle_new_from_file(path.c_str(), &err);
                if (err) g_error_free(err);
                if (!handle) continue;
                cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
                cairo_t* cr = cairo_create(surf);
                RsvgRectangle vp{0.0, 0.0, (double)size, (double)size};
                rsvg_handle_render_document(handle, cr, &vp, nullptr);
                cairo_destroy(cr);
                g_object_unref(handle);
                cairo_surface_flush(surf);
                const unsigned char* data = cairo_image_surface_get_data(surf);
                const int stride = cairo_image_surface_get_stride(surf);
                SPredecoded p;
                p.key = "svgc:" + path + "|" + std::to_string(size);
                p.w = size;
                p.h = size;
                p.rgba.resize(static_cast<size_t>(size) * size * 4);
                for (int y = 0; y < size; ++y) {
                    const uint8_t* src = data + y * stride;
                    uint8_t* dst = p.rgba.data() + static_cast<size_t>(y) * size * 4;
                    for (int x = 0; x < size; ++x) {
                        dst[x * 4 + 0] = src[x * 4 + 2];
                        dst[x * 4 + 1] = src[x * 4 + 1];
                        dst[x * 4 + 2] = src[x * 4 + 0];
                        dst[x * 4 + 3] = src[x * 4 + 3];
                    }
                }
                cairo_surface_destroy(surf);
                batch.push_back(std::move(p));
            } else {
                int sw = 0, sh = 0;
                std::vector<uint8_t> rgba;
                if (!decodeImagePremul(path, sw, sh, rgba)) continue;
                int dw = sw, dh = sh;
                if (sw > size || sh > size) {
                    if (sw >= sh) {
                        dw = size;
                        dh = std::max(1, static_cast<int>(std::round(static_cast<double>(sh) * size / sw)));
                    } else {
                        dh = size;
                        dw = std::max(1, static_cast<int>(std::round(static_cast<double>(sw) * size / sh)));
                    }
                    rgba = scalePremulRgba(rgba.data(), sw, sh, dw, dh);
                }
                SPredecoded p;
                p.key = "png:" + path + "|" + std::to_string(size);
                p.w = dw;
                p.h = dh;
                p.rgba = std::move(rgba);
                batch.push_back(std::move(p));
            }
        }
        std::lock_guard<std::mutex> lk(m_preMtx);
        for (auto& b : batch) m_predecoded.push_back(std::move(b));
    }).detach();
}

void CCairoTexCache::flushPreloaded() {
    std::vector<SPredecoded> pending;
    {
        std::lock_guard<std::mutex> lk(m_preMtx);
        if (m_predecoded.empty()) return;
        pending.swap(m_predecoded);
    }
    for (const auto& p : pending) {
        if (m_cache.find(p.key) != m_cache.end()) continue;
        m_cache[p.key] = uploadRgba(p.rgba.data(), p.w, p.h);
    }
}

SGLTex CCairoTexCache::getPowerIcon(int kind, int size) {
    const std::string key = "pwr:" + std::to_string(kind) + "|" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    const double s = size;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.96);
    cairo_set_line_width(cr, std::max(1.4, s * 0.095));
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    if (kind == 0) { // Lock
        cairo_arc(cr, s * 0.5, s * 0.34, s * 0.16, M_PI, 2.0 * M_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, s * 0.34, s * 0.34); cairo_line_to(cr, s * 0.34, s * 0.46);
        cairo_move_to(cr, s * 0.66, s * 0.34); cairo_line_to(cr, s * 0.66, s * 0.46);
        cairo_stroke(cr);
        cairo_rectangle(cr, s * 0.25, s * 0.46, s * 0.50, s * 0.36);
        cairo_stroke(cr);
    } else if (kind == 1) { // Sleep (crescent moon)
        cairo_arc(cr, s * 0.52, s * 0.52, s * 0.30, 0.35 * M_PI, 1.75 * M_PI);
        cairo_arc_negative(cr, s * 0.66, s * 0.40, s * 0.24, 1.55 * M_PI, 0.55 * M_PI);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else if (kind == 2) { // Logout (door + arrow)
        cairo_move_to(cr, s * 0.54, s * 0.20);
        cairo_line_to(cr, s * 0.24, s * 0.20);
        cairo_line_to(cr, s * 0.24, s * 0.80);
        cairo_line_to(cr, s * 0.54, s * 0.80);
        cairo_stroke(cr);
        cairo_move_to(cr, s * 0.44, s * 0.50); cairo_line_to(cr, s * 0.82, s * 0.50);
        cairo_move_to(cr, s * 0.68, s * 0.36); cairo_line_to(cr, s * 0.82, s * 0.50); cairo_line_to(cr, s * 0.68, s * 0.64);
        cairo_stroke(cr);
    } else if (kind == 3) { // Reboot (circular arrow)
        cairo_arc(cr, s * 0.50, s * 0.52, s * 0.28, -0.25 * M_PI, 1.45 * M_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, s * 0.66, s * 0.18); cairo_line_to(cr, s * 0.78, s * 0.34); cairo_line_to(cr, s * 0.58, s * 0.36);
        cairo_stroke(cr);
    } else { // PowerOff (open ring + top stem)
        cairo_arc(cr, s * 0.50, s * 0.54, s * 0.28, -0.32 * M_PI, 1.32 * M_PI);
        cairo_stroke(cr);
        cairo_move_to(cr, s * 0.50, s * 0.18); cairo_line_to(cr, s * 0.50, s * 0.46);
        cairo_stroke(cr);
    }

    cairo_destroy(cr);
    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}

SGLTex CCairoTexCache::getRecordIcon(int size) {
    const std::string key = "recico:" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    const double s = size;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.96);
    cairo_set_line_width(cr, std::max(1.3, s * 0.085));
    cairo_arc(cr, s * 0.5, s * 0.5, s * 0.36, 0, 2.0 * M_PI);
    cairo_stroke(cr);
    cairo_arc(cr, s * 0.5, s * 0.5, s * 0.18, 0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_destroy(cr);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}

SGLTex CCairoTexCache::getCaptureToolIcon(int kind, int size) {
    const std::string key = "ctool:" + std::to_string(kind) + "|" + std::to_string(size);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t* cr = cairo_create(surf);
    const double s = size;
    cairo_set_source_rgba(cr, 1, 1, 1, 0.96);
    cairo_set_line_width(cr, std::max(1.3, s * 0.09));
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

    switch (kind) {
        case 0: // Photo camera
            cairo_rectangle(cr, s * 0.16, s * 0.28, s * 0.68, s * 0.48);
            cairo_stroke(cr);
            cairo_arc(cr, s * 0.50, s * 0.52, s * 0.14, 0, 2.0 * M_PI);
            cairo_stroke(cr);
            break;
        case 1: // Video camera
            cairo_rectangle(cr, s * 0.14, s * 0.30, s * 0.48, s * 0.40);
            cairo_stroke(cr);
            cairo_move_to(cr, s * 0.62, s * 0.42);
            cairo_line_to(cr, s * 0.86, s * 0.30);
            cairo_line_to(cr, s * 0.86, s * 0.70);
            cairo_line_to(cr, s * 0.62, s * 0.58);
            cairo_close_path(cr);
            cairo_stroke(cr);
            break;
        case 2: // Edit / Pencil
            cairo_move_to(cr, s * 0.22, s * 0.78);
            cairo_line_to(cr, s * 0.28, s * 0.58);
            cairo_line_to(cr, s * 0.68, s * 0.18);
            cairo_line_to(cr, s * 0.82, s * 0.32);
            cairo_line_to(cr, s * 0.42, s * 0.72);
            cairo_close_path(cr);
            cairo_stroke(cr);
            break;
        case 3: // QR Code
            cairo_rectangle(cr, s * 0.18, s * 0.18, s * 0.24, s * 0.24);
            cairo_rectangle(cr, s * 0.58, s * 0.18, s * 0.24, s * 0.24);
            cairo_rectangle(cr, s * 0.18, s * 0.58, s * 0.24, s * 0.24);
            cairo_stroke(cr);
            cairo_rectangle(cr, s * 0.58, s * 0.58, s * 0.10, s * 0.10);
            cairo_rectangle(cr, s * 0.72, s * 0.72, s * 0.10, s * 0.10);
            cairo_fill(cr);
            break;
        case 4: // OCR (Text frame)
            cairo_move_to(cr, s * 0.18, s * 0.32); cairo_line_to(cr, s * 0.18, s * 0.18); cairo_line_to(cr, s * 0.32, s * 0.18);
            cairo_move_to(cr, s * 0.68, s * 0.18); cairo_line_to(cr, s * 0.82, s * 0.18); cairo_line_to(cr, s * 0.82, s * 0.32);
            cairo_move_to(cr, s * 0.18, s * 0.68); cairo_line_to(cr, s * 0.18, s * 0.82); cairo_line_to(cr, s * 0.32, s * 0.82);
            cairo_move_to(cr, s * 0.68, s * 0.82); cairo_line_to(cr, s * 0.82, s * 0.82); cairo_line_to(cr, s * 0.82, s * 0.68);
            cairo_move_to(cr, s * 0.34, s * 0.36); cairo_line_to(cr, s * 0.66, s * 0.36);
            cairo_move_to(cr, s * 0.50, s * 0.36); cairo_line_to(cr, s * 0.50, s * 0.68);
            cairo_stroke(cr);
            break;
        case 5: // Eyedropper
            cairo_move_to(cr, s * 0.22, s * 0.78);
            cairo_line_to(cr, s * 0.64, s * 0.36);
            cairo_move_to(cr, s * 0.56, s * 0.28);
            cairo_line_to(cr, s * 0.72, s * 0.44);
            cairo_move_to(cr, s * 0.64, s * 0.36);
            cairo_line_to(cr, s * 0.76, s * 0.24);
            cairo_stroke(cr);
            break;
        case 6: // Maximize
            cairo_move_to(cr, s * 0.22, s * 0.40); cairo_line_to(cr, s * 0.22, s * 0.22); cairo_line_to(cr, s * 0.40, s * 0.22);
            cairo_move_to(cr, s * 0.60, s * 0.22); cairo_line_to(cr, s * 0.78, s * 0.22); cairo_line_to(cr, s * 0.78, s * 0.40);
            cairo_move_to(cr, s * 0.22, s * 0.60); cairo_line_to(cr, s * 0.22, s * 0.78); cairo_line_to(cr, s * 0.40, s * 0.78);
            cairo_move_to(cr, s * 0.60, s * 0.78); cairo_line_to(cr, s * 0.78, s * 0.78); cairo_line_to(cr, s * 0.78, s * 0.60);
            cairo_stroke(cr);
            break;
        case 7: // Restore
            cairo_rectangle(cr, s * 0.24, s * 0.34, s * 0.42, s * 0.42);
            cairo_stroke(cr);
            cairo_move_to(cr, s * 0.38, s * 0.34); cairo_line_to(cr, s * 0.38, s * 0.22);
            cairo_line_to(cr, s * 0.78, s * 0.22); cairo_line_to(cr, s * 0.78, s * 0.62);
            cairo_line_to(cr, s * 0.66, s * 0.62);
            cairo_stroke(cr);
            break;
        case 8: // Close X
            cairo_move_to(cr, s * 0.26, s * 0.26); cairo_line_to(cr, s * 0.74, s * 0.74);
            cairo_move_to(cr, s * 0.74, s * 0.26); cairo_line_to(cr, s * 0.26, s * 0.74);
            cairo_stroke(cr);
            break;
        case 9: // Speaker
        case 10: // Speaker Muted
            cairo_move_to(cr, s * 0.18, s * 0.40);
            cairo_line_to(cr, s * 0.34, s * 0.40);
            cairo_line_to(cr, s * 0.52, s * 0.24);
            cairo_line_to(cr, s * 0.52, s * 0.76);
            cairo_line_to(cr, s * 0.34, s * 0.60);
            cairo_line_to(cr, s * 0.18, s * 0.60);
            cairo_close_path(cr);
            cairo_stroke(cr);
            if (kind == 9) {
                cairo_arc(cr, s * 0.56, s * 0.50, s * 0.18, -0.35 * M_PI, 0.35 * M_PI);
                cairo_stroke(cr);
            } else {
                cairo_move_to(cr, s * 0.64, s * 0.38); cairo_line_to(cr, s * 0.84, s * 0.62);
                cairo_move_to(cr, s * 0.84, s * 0.38); cairo_line_to(cr, s * 0.64, s * 0.62);
                cairo_stroke(cr);
            }
            break;
        case 11: // Mic
        case 12: // Mic Muted
            cairo_rectangle(cr, s * 0.38, s * 0.18, s * 0.24, s * 0.40);
            cairo_stroke(cr);
            cairo_arc(cr, s * 0.50, s * 0.48, s * 0.24, 0.0, M_PI);
            cairo_stroke(cr);
            cairo_move_to(cr, s * 0.50, s * 0.72); cairo_line_to(cr, s * 0.50, s * 0.84);
            cairo_stroke(cr);
            if (kind == 12) {
                cairo_move_to(cr, s * 0.22, s * 0.22); cairo_line_to(cr, s * 0.78, s * 0.78);
                cairo_stroke(cr);
            }
            break;
        case 16: // Copy
            cairo_rectangle(cr, s * 0.34, s * 0.34, s * 0.44, s * 0.48);
            cairo_stroke(cr);
            cairo_move_to(cr, s * 0.34, s * 0.64); cairo_line_to(cr, s * 0.22, s * 0.64);
            cairo_line_to(cr, s * 0.22, s * 0.20); cairo_line_to(cr, s * 0.64, s * 0.20);
            cairo_line_to(cr, s * 0.64, s * 0.34);
            cairo_stroke(cr);
            break;
        case 17: // Open Link
            cairo_move_to(cr, s * 0.46, s * 0.24); cairo_line_to(cr, s * 0.22, s * 0.24);
            cairo_line_to(cr, s * 0.22, s * 0.78); cairo_line_to(cr, s * 0.76, s * 0.78);
            cairo_line_to(cr, s * 0.76, s * 0.54);
            cairo_move_to(cr, s * 0.48, s * 0.52); cairo_line_to(cr, s * 0.80, s * 0.20);
            cairo_move_to(cr, s * 0.60, s * 0.20); cairo_line_to(cr, s * 0.80, s * 0.20); cairo_line_to(cr, s * 0.80, s * 0.40);
            cairo_stroke(cr);
            break;
        default: // GPU / Region / Recordly dot
            cairo_arc(cr, s * 0.50, s * 0.50, s * 0.26, 0, 2.0 * M_PI);
            cairo_stroke(cr);
            break;
    }

    cairo_destroy(cr);
    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
    m_cache[key] = tex;
    return tex;
}






SGLTex CCairoTexCache::getSoftShadowPill(int w, int h, float radius, float sigma, int pad) {
    if (w <= 0 || h <= 0 || pad < 0) return {};
    const std::string key = "shpill:" + std::to_string(w) + "x" + std::to_string(h) + "|" +
                            std::to_string(static_cast<int>(std::round(radius * 10.0f))) + "|" +
                            std::to_string(static_cast<int>(std::round(sigma * 10.0f))) + "|" +
                            std::to_string(pad);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    const int tw = w + 2 * pad;
    const int th = h + 2 * pad;
    const float cx = tw * 0.5f;
    const float cy = th * 0.5f;
    const float hx = w * 0.5f;
    const float hy = h * 0.5f;
    const float r = std::min(radius, std::min(hx, hy));
    const float sig = std::max(0.5f, sigma);
    const float inv2Sig2 = 1.0f / (2.0f * sig * sig);
    const float fpad = std::max(1.0f, static_cast<float>(pad));

    std::vector<uint8_t> rgba(static_cast<size_t>(tw) * th * 4, 0);
    for (int py = 0; py < th; ++py) {
        const float dy = std::abs((py + 0.5f) - cy) - (hy - r);
        for (int px = 0; px < tw; ++px) {
            const float dx = std::abs((px + 0.5f) - cx) - (hx - r);
            const float qx = std::max(dx, 0.0f);
            const float qy = std::max(dy, 0.0f);
            const float d = std::min(std::max(dx, dy), 0.0f) + std::sqrt(qx * qx + qy * qy) - r;
            const float t = std::max(0.0f, d);
            float g = std::exp(-(t * t) * inv2Sig2);
            if (t > fpad * 0.65f) {
                float u = std::clamp((fpad - t) / (fpad * 0.35f), 0.0f, 1.0f);
                g *= u * u * (3.0f - 2.0f * u);
            }
            rgba[(static_cast<size_t>(py) * tw + px) * 4 + 3] =
                static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(g * 255.0f)), 0, 255));
        }
    }

    SGLTex tex = uploadRgba(rgba.data(), tw, th);
    m_cache[key] = tex;
    return tex;
}


SGLTex CCairoTexCache::getTrafficLightBlurred(int kind, bool focused, bool hovered, int size, int blurStep) {
    if (size <= 0) return {};
    blurStep = std::clamp(blurStep, 0, 4);
    const std::string key = "tlb:" + std::to_string(kind) + "|" + (focused ? "f" : "u") + "|" +
                            (hovered ? "h" : "n") + "|" + std::to_string(size) + "|" + std::to_string(blurStep);
    if (auto it = m_cache.find(key); it != m_cache.end()) return it->second;

    const int pad = std::max(8, size / 3);
    const int tw = size + 2 * pad;

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, tw, tw);
    cairo_t* cr = cairo_create(surf);
    const double k = static_cast<double>(size) / 12.0;
    const double c = tw * 0.5;
    const double r = size * 0.5 - 0.6 * k;

    if (!focused && !hovered) {
        cairo_arc(cr, c, c, r, 0, 2 * M_PI);
        cairo_set_source_rgba(cr, 0.55, 0.55, 0.58, 0.35);
        cairo_fill(cr);
    } else {
        cairo_pattern_t* pat = cairo_pattern_create_linear(0, pad, 0, pad + size);
        if (kind == 0) {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 254.0 / 255.0, 111.0 / 255.0, 100.0 / 255.0, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 0.8, 243.0 / 255.0, 139.0 / 255.0, 131.0 / 255.0, 1.0);
        } else if (kind == 1) {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 251.0 / 255.0, 185.0 / 255.0, 39.0 / 255.0, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 0.8, 254.0 / 255.0, 211.0 / 255.0, 66.0 / 255.0, 1.0);
        } else {
            cairo_pattern_add_color_stop_rgba(pat, 0.0, 96.0 / 255.0, 208.0 / 255.0, 40.0 / 255.0, 1.0);
            cairo_pattern_add_color_stop_rgba(pat, 0.8, 152.0 / 255.0, 218.0 / 255.0, 120.0 / 255.0, 1.0);
        }
        cairo_arc(cr, c, c, r, 0, 2 * M_PI);
        cairo_set_source(cr, pat);
        cairo_fill_preserve(cr);
        cairo_pattern_destroy(pat);

        cairo_set_line_width(cr, 0.7 * k);
        if (kind == 0) cairo_set_source_rgba(cr, 196.0 / 255.0, 9.0 / 255.0, 10.0 / 255.0, 0.75);
        else if (kind == 1) cairo_set_source_rgba(cr, 157.0 / 255.0, 89.0 / 255.0, 9.0 / 255.0, 0.75);
        else cairo_set_source_rgba(cr, 9.0 / 255.0, 85.0 / 255.0, 9.0 / 255.0, 0.75);
        cairo_stroke(cr);

        if (hovered) {
            cairo_set_line_width(cr, 1.35 * k);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            if (kind == 0) {
                cairo_set_source_rgba(cr, 0.30, 0.0, 0.0, 0.85);
                cairo_move_to(cr, c - 2.6 * k, c - 2.6 * k); cairo_line_to(cr, c + 2.6 * k, c + 2.6 * k);
                cairo_move_to(cr, c + 2.6 * k, c - 2.6 * k); cairo_line_to(cr, c - 2.6 * k, c + 2.6 * k);
                cairo_stroke(cr);
            } else if (kind == 1) {
                cairo_set_source_rgba(cr, 0.36, 0.24, 0.0, 0.85);
                cairo_move_to(cr, c - 3.0 * k, c); cairo_line_to(cr, c + 3.0 * k, c);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 0.0, 0.30, 0.05, 0.85);
                cairo_move_to(cr, c - 2.8 * k, c); cairo_line_to(cr, c + 2.8 * k, c);
                cairo_move_to(cr, c, c - 2.8 * k); cairo_line_to(cr, c, c + 2.8 * k);
                cairo_stroke(cr);
            }
        }
    }
    cairo_destroy(cr);
    cairo_surface_flush(surf);

    const int stride = cairo_image_surface_get_stride(surf);
    const unsigned char* data = cairo_image_surface_get_data(surf);
    std::vector<uint8_t> rgba(static_cast<size_t>(tw) * tw * 4, 0);
    for (int y = 0; y < tw; ++y) {
        const uint8_t* src = data + y * stride;
        uint8_t* dst = rgba.data() + static_cast<size_t>(y) * tw * 4;
        for (int x = 0; x < tw; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 2];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 0];
            dst[x * 4 + 3] = src[x * 4 + 3];
        }
    }
    cairo_surface_destroy(surf);

    if (blurStep > 0) {
        static constexpr float kSigmas[5] = {0.0f, 1.8f, 3.6f, 6.2f, 9.5f};
        const float sigma = kSigmas[blurStep] * (static_cast<float>(size) / 36.0f);
        const int rad = std::clamp(static_cast<int>(std::ceil(sigma * 2.5f)), 1, std::max(1, pad - 1));
        std::vector<float> kern(static_cast<size_t>(2 * rad + 1));
        float ksum = 0.0f;
        for (int i = -rad; i <= rad; ++i) {
            float w = std::exp(-(static_cast<float>(i * i)) / (2.0f * sigma * sigma));
            kern[static_cast<size_t>(i + rad)] = w;
            ksum += w;
        }
        for (float& w : kern) w /= ksum;

        std::vector<float> tmp(static_cast<size_t>(tw) * tw * 4, 0.0f);
        for (int y = 0; y < tw; ++y) {
            for (int x = 0; x < tw; ++x) {
                float r0 = 0, g0 = 0, b0 = 0, a0 = 0;
                for (int i = -rad; i <= rad; ++i) {
                    int sx = std::clamp(x + i, 0, tw - 1);
                    float w = kern[static_cast<size_t>(i + rad)];
                    const uint8_t* p = &rgba[(static_cast<size_t>(y) * tw + sx) * 4];
                    r0 += p[0] * w; g0 += p[1] * w; b0 += p[2] * w; a0 += p[3] * w;
                }
                float* d = &tmp[(static_cast<size_t>(y) * tw + x) * 4];
                d[0] = r0; d[1] = g0; d[2] = b0; d[3] = a0;
            }
        }
        for (int y = 0; y < tw; ++y) {
            for (int x = 0; x < tw; ++x) {
                float r0 = 0, g0 = 0, b0 = 0, a0 = 0;
                for (int i = -rad; i <= rad; ++i) {
                    int sy = std::clamp(y + i, 0, tw - 1);
                    float w = kern[static_cast<size_t>(i + rad)];
                    const float* p = &tmp[(static_cast<size_t>(sy) * tw + x) * 4];
                    r0 += p[0] * w; g0 += p[1] * w; b0 += p[2] * w; a0 += p[3] * w;
                }
                uint8_t* d = &rgba[(static_cast<size_t>(y) * tw + x) * 4];
                d[0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(r0)), 0, 255));
                d[1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(g0)), 0, 255));
                d[2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(b0)), 0, 255));
                d[3] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(a0)), 0, 255));
            }
        }
    }

    SGLTex tex = uploadRgba(rgba.data(), tw, tw);
    m_cache[key] = tex;
    return tex;
}
