#include "CairoTex.hpp"

CCairoTexCache g_texCache;
#include <EGL/egl.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <librsvg/rsvg.h>
#include <pango/pangocairo.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

void CCairoTexCache::clear() {
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) {
        for (auto& [k, t] : m_cache) {
            if (t.id) glDeleteTextures(1, &t.id);
        }
    }
    m_cache.clear();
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

    GError* err = nullptr;
    GdkPixbuf* pb = targetSize > 0
        ? gdk_pixbuf_new_from_file_at_scale(path.c_str(), targetSize, targetSize, TRUE, &err)
        : gdk_pixbuf_new_from_file(path.c_str(), &err);
    if (err) g_error_free(err);
    if (!pb) {
        m_cache[key] = {};
        return {};
    }

    const int w = gdk_pixbuf_get_width(pb);
    const int h = gdk_pixbuf_get_height(pb);
    const int rowstride = gdk_pixbuf_get_rowstride(pb);
    const int nch = gdk_pixbuf_get_n_channels(pb);
    const guchar* px = gdk_pixbuf_get_pixels(pb);

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    unsigned char* dstData = cairo_image_surface_get_data(surf);
    const int dstStride = cairo_image_surface_get_stride(surf);
    for (int y = 0; y < h; ++y) {
        const guchar* s = px + y * rowstride;
        uint8_t* d = dstData + y * dstStride;
        for (int x = 0; x < w; ++x) {
            uint8_t r = s[x * nch + 0];
            uint8_t g = s[x * nch + 1];
            uint8_t b = s[x * nch + 2];
            uint8_t a = (nch == 4) ? s[x * nch + 3] : 255;
            d[x * 4 + 0] = (b * a + 127) / 255;
            d[x * 4 + 1] = (g * a + 127) / 255;
            d[x * 4 + 2] = (r * a + 127) / 255;
            d[x * 4 + 3] = a;
        }
    }
    cairo_surface_mark_dirty(surf);
    g_object_unref(pb);

    SGLTex tex = uploadCairo(surf);
    cairo_surface_destroy(surf);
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
    const double c = size * 0.5;
    const double r = c - 0.6;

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

        cairo_set_line_width(cr, 0.7);
        if (kind == 0) cairo_set_source_rgba(cr, 196.0 / 255.0, 9.0 / 255.0, 10.0 / 255.0, 0.75);
        else if (kind == 1) cairo_set_source_rgba(cr, 157.0 / 255.0, 89.0 / 255.0, 9.0 / 255.0, 0.75);
        else cairo_set_source_rgba(cr, 9.0 / 255.0, 85.0 / 255.0, 9.0 / 255.0, 0.75);
        cairo_stroke(cr);

        if (hovered) {
            cairo_set_line_width(cr, 1.35);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            if (kind == 0) {
                cairo_set_source_rgba(cr, 0.30, 0.0, 0.0, 0.85);
                cairo_move_to(cr, c - 2.6, c - 2.6); cairo_line_to(cr, c + 2.6, c + 2.6);
                cairo_move_to(cr, c + 2.6, c - 2.6); cairo_line_to(cr, c - 2.6, c + 2.6);
                cairo_stroke(cr);
            } else if (kind == 1) {
                cairo_set_source_rgba(cr, 0.36, 0.24, 0.0, 0.85);
                cairo_move_to(cr, c - 3.0, c); cairo_line_to(cr, c + 3.0, c);
                cairo_stroke(cr);
            } else {
                cairo_set_source_rgba(cr, 0.0, 0.30, 0.05, 0.85);
                cairo_move_to(cr, c - 2.8, c); cairo_line_to(cr, c + 2.8, c);
                cairo_move_to(cr, c, c - 2.8); cairo_line_to(cr, c, c + 2.8);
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

    GError* err = nullptr;
    GdkPixbuf* pb = gdk_pixbuf_new_from_file_at_scale(path.c_str(), w, h, FALSE, &err);
    if (err) g_error_free(err);
    if (!pb) {
        m_cache[key] = {};
        return {};
    }

    const int pw = gdk_pixbuf_get_width(pb);
    const int ph = gdk_pixbuf_get_height(pb);
    const int rowstride = gdk_pixbuf_get_rowstride(pb);
    const int nch = gdk_pixbuf_get_n_channels(pb);
    const guchar* px = gdk_pixbuf_get_pixels(pb);

    cairo_surface_t* img = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    unsigned char* dstData = cairo_image_surface_get_data(img);
    const int dstStride = cairo_image_surface_get_stride(img);
    for (int y = 0; y < ph; ++y) {
        const guchar* s = px + y * rowstride;
        uint8_t* d = dstData + y * dstStride;
        for (int x = 0; x < pw; ++x) {
            uint8_t r = s[x * nch + 0];
            uint8_t g = s[x * nch + 1];
            uint8_t b = s[x * nch + 2];
            uint8_t a = (nch == 4) ? s[x * nch + 3] : 255;
            d[x * 4 + 0] = (b * a + 127) / 255;
            d[x * 4 + 1] = (g * a + 127) / 255;
            d[x * 4 + 2] = (r * a + 127) / 255;
            d[x * 4 + 3] = a;
        }
    }
    cairo_surface_mark_dirty(img);
    g_object_unref(pb);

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




