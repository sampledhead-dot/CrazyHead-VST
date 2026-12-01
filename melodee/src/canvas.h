// Dibujo sencillo sobre la página de Melodee (0x00RRGGBB): rectángulos, texto con suavizado y mandos redondos.
#pragma once
#include "fonts.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

struct Canvas
{
    uint32_t* px; int w, h, stride;

    static uint32_t mix (uint32_t a, uint32_t b, int t)   // t 0..255: de a hacia b
    {
        const int r = ((a >> 16) & 255) + ((((int) (b >> 16) & 255) - ((int) (a >> 16) & 255)) * t) / 255;
        const int g = ((a >> 8) & 255) + ((((int) (b >> 8) & 255) - ((int) (a >> 8) & 255)) * t) / 255;
        const int bl = (a & 255) + ((((int) b & 255) - ((int) a & 255)) * t) / 255;
        return (uint32_t) (r << 16 | g << 8 | bl);
    }
    void dot (int x, int y, uint32_t c, int a = 255)
    {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
        uint32_t& d = px[y * stride + x]; d = a >= 255 ? c : mix (d, c, a);
    }
    void fill (int x, int y, int fw, int fh, uint32_t c)
    {
        for (int j = std::max (0, y); j < std::min (h, y + fh); ++j)
            for (int i = std::max (0, x); i < std::min (w, x + fw); ++i) px[j * stride + i] = c;
    }
    void frame (int x, int y, int fw, int fh, uint32_t c, int t = 1)
    {
        fill (x, y, fw, t, c); fill (x, y + fh - t, fw, t, c); fill (x, y, t, fh, c); fill (x + fw - t, y, t, fh, c);
    }
    void rrect (int x, int y, int fw, int fh, int r, uint32_t c)
    {
        for (int j = 0; j < fh; ++j)
            for (int i = 0; i < fw; ++i)
            {
                const float cx = i < r ? r - .5f : (i >= fw - r ? fw - r - .5f : (float) i), cy = j < r ? r - .5f : (j >= fh - r ? fh - r - .5f : (float) j);
                const float d = std::hypot (i - cx, j - cy) - (i < r || i >= fw - r) * 0 ;
                const bool corner = (i < r || i >= fw - r) && (j < r || j >= fh - r);
                if (! corner) { dot (x + i, y + j, c); continue; }
                const float cov = std::clamp ((float) r - d, 0.0f, 1.0f);
                dot (x + i, y + j, c, (int) (cov * 255));
            }
    }
    void disc (float cx, float cy, float r, uint32_t c)
    {
        for (int y = (int) (cy - r - 1); y <= (int) (cy + r + 1); ++y)
            for (int x = (int) (cx - r - 1); x <= (int) (cx + r + 1); ++x)
            {
                const float d = std::hypot (x + .5f - cx, y + .5f - cy);
                dot (x, y, c, (int) (std::clamp (r - d + .5f, 0.0f, 1.0f) * 255));
            }
    }
    // arco de a0 a a1 (radianes, 0 arriba, sentido horario)
    void arc (float cx, float cy, float r, float t, float a0, float a1, uint32_t c)
    {
        for (int y = (int) (cy - r - t); y <= (int) (cy + r + t); ++y)
            for (int x = (int) (cx - r - t); x <= (int) (cx + r + t); ++x)
            {
                const float dx = x + .5f - cx, dy = y + .5f - cy, d = std::hypot (dx, dy);
                const float cov = std::clamp (t / 2 - std::fabs (d - r) + .5f, 0.0f, 1.0f);
                if (cov <= 0) continue;
                const float a = std::atan2 (dx, -dy);
                if (a >= a0 && a <= a1) dot (x, y, c, (int) (cov * 255));
            }
    }
    void line (float x0, float y0, float x1, float y1, uint32_t c, float t = 2)
    {
        const float L = std::max (1.0f, std::hypot (x1 - x0, y1 - y0));
        for (int y = (int) (std::min (y0, y1) - t); y <= (int) (std::max (y0, y1) + t); ++y)
            for (int x = (int) (std::min (x0, x1) - t); x <= (int) (std::max (x0, x1) + t); ++x)
            {
                const float px_ = x + .5f - x0, py = y + .5f - y0;
                const float u = std::clamp ((px_ * (x1 - x0) + py * (y1 - y0)) / (L * L), 0.0f, 1.0f);
                const float d = std::hypot (px_ - u * (x1 - x0), py - u * (y1 - y0));
                dot (x, y, c, (int) (std::clamp (t / 2 - d + .5f, 0.0f, 1.0f) * 255));
            }
    }

    // ---- texto UTF-8 ----
    static uint32_t next (const char*& s)
    {
        const uint8_t c = (uint8_t) *s++;
        if (c < 0x80) return c;
        if ((c & 0xE0) == 0xC0 && *s) return ((c & 31u) << 6) | ((uint8_t) *s++ & 63u);
        if ((c & 0xF0) == 0xE0 && s[0] && s[1]) { uint32_t v = ((c & 15u) << 12) | (((uint8_t) s[0] & 63u) << 6) | ((uint8_t) s[1] & 63u); s += 2; return v; }
        while (((uint8_t) *s & 0xC0) == 0x80) ++s;
        return '?';
    }
    static const Glyph* glyph (const Font& f, uint32_t cp)
    {
        for (int i = 0; i < f.n; ++i) if (f.g[i].cp == cp) return &f.g[i];
        // letras que no están: sin acento
        static const char* from = "ÀÂÄÈÊËÌÎÏÒÔÖÙÛàâäèêëìîïòôöùûç";
        static const char* to = "AAAEEEIIIOOOUUaaaeeeiiiooouuc";
        const char* p = from; int k = 0;
        while (*p) { if (next (p) == cp) return glyph (f, (uint32_t) to[k]); ++k; }
        return cp == '?' ? nullptr : glyph (f, '?');
    }
    static int width (const Font& f, const std::string& s)
    {
        int x = 0; const char* p = s.c_str();
        while (*p) { const Glyph* g = glyph (f, next (p)); if (g) x += g->adv; }
        return x;
    }
    // y = parte de arriba de la línea
    int text (const Font& f, int x, int y, const std::string& s, uint32_t c)
    {
        const char* p = s.c_str();
        while (*p)
        {
            const Glyph* g = glyph (f, next (p)); if (! g) continue;
            for (int j = 0; j < g->h; ++j)
                for (int i = 0; i < g->w; ++i) dot (x + g->x + i, y + g->y + j, c, f.a[g->off + (uint32_t) (j * g->w + i)]);
            x += g->adv;
        }
        return x;
    }
    void textC (const Font& f, int cx, int y, const std::string& s, uint32_t c) { text (f, cx - width (f, s) / 2, y, s, c); }
    void textR (const Font& f, int rx, int y, const std::string& s, uint32_t c) { text (f, rx - width (f, s), y, s, c); }
    // recorta con «…» para que quepa en maxW
    static std::string fit (const Font& f, std::string s, int maxW)
    {
        if (width (f, s) <= maxW) return s;
        while (! s.empty() && width (f, s + "…") > maxW)
        {
            s.pop_back(); while (! s.empty() && ((uint8_t) s.back() & 0xC0) == 0x80) s.pop_back();
            if (! s.empty() && (uint8_t) s.back() >= 0xC0) s.pop_back();
        }
        return s + "…";
    }
};
