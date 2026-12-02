/*
 * The screen: the game's frames, either the console's picture scaled or its
 * lines drawn again at the screen's resolution (port/web/renderer.js does the
 * same on a canvas), and the host's messages in the console's own font.
 */
#include <math.h>
#include <string.h>
#include <switch.h>
#include <SDL2/SDL.h>

#include "host.h"
#include "third_party/stb_truetype.h"

enum { OP_FILL = 1, OP_LINE, OP_TILE, OP_SPRITE };

static SDL_Window* s_window;
static SDL_Renderer* s_renderer;
static SDL_Texture* s_frameTexture;
static int s_textureW, s_textureH;

/* the frame kept */
static std::vector<uint8_t> s_rgba;
static std::vector<int32_t> s_ops;
static int s_w, s_h, s_fallback = 1;

/* the font: Latin, Cyrillic and a few signs, packed at FONT_PX */
#define FONT_PX 44
#define FONT_ATLAS 1024
struct FontRange {
    int first, count;
};
static const FontRange s_ranges[] = { { 32, 95 }, { 160, 224 }, { 0x400, 96 }, { 0x2010, 24 }, { 0x2190, 4 }, { 0x2212, 1 } };
#define NUM_RANGES (int)(sizeof(s_ranges) / sizeof(s_ranges[0]))
static stbtt_packedchar s_chars[NUM_RANGES][224];
static SDL_Texture* s_fontTexture;
static float s_ascent;

static int s_outW = 1280, s_outH = 720;

static bool FontInit()
{
    PlFontData font;
    if (R_FAILED(plInitialize(PlServiceType_User))) {
        return false;
    }
    if (R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
        return false;
    }
    const unsigned char* data = (const unsigned char*)font.address;
    std::vector<unsigned char> alpha(FONT_ATLAS * FONT_ATLAS);
    stbtt_pack_context pack;
    if (!stbtt_PackBegin(&pack, alpha.data(), FONT_ATLAS, FONT_ATLAS, 0, 1, nullptr)) {
        return false;
    }
    stbtt_PackSetOversampling(&pack, 1, 1);
    for (int i = 0; i < NUM_RANGES; i++) {
        stbtt_PackFontRange(&pack, data, 0, FONT_PX, s_ranges[i].first, s_ranges[i].count, s_chars[i]);
    }
    stbtt_PackEnd(&pack);
    stbtt_fontinfo info;
    stbtt_InitFont(&info, data, stbtt_GetFontOffsetForIndex(data, 0));
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
    s_ascent = ascent * stbtt_ScaleForPixelHeight(&info, FONT_PX);
    std::vector<uint32_t> rgba(alpha.size());
    for (size_t i = 0; i < alpha.size(); i++) {
        rgba[i] = 0x00FFFFFFu | ((uint32_t)alpha[i] << 24);
    }
    s_fontTexture = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, FONT_ATLAS, FONT_ATLAS);
    SDL_UpdateTexture(s_fontTexture, nullptr, rgba.data(), FONT_ATLAS * 4);
    SDL_SetTextureBlendMode(s_fontTexture, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(s_fontTexture, SDL_ScaleModeLinear);
    return true;
}

bool VideoInit()
{
    s_window = SDL_CreateWindow("Vib-Ribbon", 0, 0, 1920, 1080, SDL_WINDOW_FULLSCREEN);
    if (s_window == nullptr) {
        Log("video: %s\n", SDL_GetError());
        return false;
    }
    s_renderer = SDL_CreateRenderer(s_window, -1, SDL_RENDERER_ACCELERATED);
    if (s_renderer == nullptr) {
        Log("video: %s\n", SDL_GetError());
        return false;
    }
    if (!FontInit()) {
        Log("video: no font\n");
    }
    SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
    SDL_RenderClear(s_renderer);
    SDL_RenderPresent(s_renderer);
    return true;
}

void VideoQuit()
{
    if (s_renderer) {
        SDL_DestroyRenderer(s_renderer);
    }
    if (s_window) {
        SDL_DestroyWindow(s_window);
    }
    plExit();
}

void VideoSetFrame(const uint8_t* rgba, int w, int h, const int32_t* ops, int n, int fallback)
{
    s_w = w;
    s_h = h;
    s_rgba.assign(rgba, rgba + (size_t)w * h * 4);
    s_ops.assign(ops, ops + (ops ? n : 0));
    s_fallback = fallback || ops == nullptr;
}

/* --- the lines, drawn as triangles --- */

static std::vector<SDL_Vertex> s_vertices;
static SDL_BlendMode s_mode = SDL_BLENDMODE_BLEND;

static void Flush()
{
    if (!s_vertices.empty()) {
        SDL_SetRenderDrawBlendMode(s_renderer, s_mode);
        SDL_RenderGeometry(s_renderer, nullptr, s_vertices.data(), (int)s_vertices.size(), nullptr, 0);
        s_vertices.clear();
    }
}

static void SetMode(SDL_BlendMode mode)
{
    if (mode != s_mode) {
        Flush();
        s_mode = mode;
    }
}

static SDL_Color Color(uint32_t rgb, int alpha)
{
    return SDL_Color { (Uint8)(rgb & 255), (Uint8)((rgb >> 8) & 255), (Uint8)((rgb >> 16) & 255), (Uint8)alpha };
}

static void Vertex(float x, float y, SDL_Color c)
{
    SDL_Vertex v;
    v.position.x = x;
    v.position.y = y;
    v.color = c;
    v.tex_coord.x = v.tex_coord.y = 0;
    s_vertices.push_back(v);
}

static void Quad(float ax, float ay, SDL_Color ac, float bx, float by, SDL_Color bc,
                 float cx, float cy, SDL_Color cc, float dx, float dy, SDL_Color dc)
{
    /* a, b, c, d around */
    Vertex(ax, ay, ac);
    Vertex(bx, by, bc);
    Vertex(cx, cy, cc);
    Vertex(ax, ay, ac);
    Vertex(cx, cy, cc);
    Vertex(dx, dy, dc);
}

static void Rect(float x, float y, float w, float h, SDL_Color c)
{
    Quad(x, y, c, x + w, y, c, x + w, y + h, c, x, y + h, c);
}

/* a line `width` pixels wide, its edges smoothed over a pixel unless `hard` */
static void Line(float x0, float y0, float x1, float y1, SDL_Color c0, SDL_Color c1, float width, bool hard)
{
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    float ux = 1, uy = 0;
    if (len > 0.001f) {
        ux = dx / len;
        uy = dy / len;
    }
    float half = width / 2;
    /* round enough at the ends: as long again as half its width */
    x0 -= ux * half, y0 -= uy * half;
    x1 += ux * half, y1 += uy * half;
    float nx = -uy, ny = ux;
    if (hard) {
        float h = half + 0.5f;
        Quad(x0 + nx * h, y0 + ny * h, c0, x1 + nx * h, y1 + ny * h, c1, x1 - nx * h, y1 - ny * h, c1, x0 - nx * h, y0 - ny * h, c0);
        return;
    }
    float in = half > 0.5f ? half - 0.5f : 0;
    float out = half + 0.5f;
    SDL_Color e0 = c0, e1 = c1;
    e0.a = e1.a = 0;
    Quad(x0 + nx * in, y0 + ny * in, c0, x1 + nx * in, y1 + ny * in, c1, x1 - nx * in, y1 - ny * in, c1, x0 - nx * in, y0 - ny * in, c0);
    Quad(x0 + nx * out, y0 + ny * out, e0, x1 + nx * out, y1 + ny * out, e1, x1 + nx * in, y1 + ny * in, c1, x0 + nx * in, y0 + ny * in, c0);
    Quad(x0 - nx * in, y0 - ny * in, c0, x1 - nx * in, y1 - ny * in, c1, x1 - nx * out, y1 - ny * out, e1, x0 - nx * out, y0 - ny * out, e0);
}

/* the blending of a primitive's semi-transparency (flags: bit 0 on, bits 1-2 the mode); the colour and alpha to draw with */
static uint32_t Blend(int flags, uint32_t rgb, int& alpha, bool& hard)
{
    alpha = 255;
    hard = false;
    if (!(flags & 1)) {
        SetMode(SDL_BLENDMODE_BLEND);
        return rgb;
    }
    switch ((flags >> 1) & 3) {
    case 0: /* half the picture, half the primitive */
        SetMode(SDL_BLENDMODE_BLEND);
        alpha = 128;
        return rgb;
    case 1: /* added */
        SetMode(SDL_BLENDMODE_ADD);
        return rgb;
    case 2: /* subtracted: multiplied by what is left */
        SetMode(SDL_BLENDMODE_MOD);
        hard = true;
        return (255 - (rgb & 255)) | ((255 - ((rgb >> 8) & 255)) << 8) | ((255 - ((rgb >> 16) & 255)) << 16);
    default: /* a quarter added */
        SetMode(SDL_BLENDMODE_ADD);
        alpha = 64;
        return rgb;
    }
}

static bool HasSprites()
{
    static const int sizes[] = { 0, 6, 8, 7, 14 };
    for (size_t i = 0; i < s_ops.size();) {
        int op = s_ops[i];
        if (op == OP_SPRITE) {
            return true;
        }
        if (op < OP_FILL || op > OP_SPRITE) {
            break;
        }
        i += sizes[op];
    }
    return false;
}

static void DrawSharp(const SDL_Rect& dest)
{
    float sx = (float)dest.w / s_w, sy = (float)dest.h / s_h;
    float ox = (float)dest.x, oy = (float)dest.y;
    /* as thick as the console's lines, but thin on large screens: they are vectors now */
    float width = fmaxf(1.0f, fminf(0.75f * fminf(sx, sy), 2.5f * s_outH / 720.0f));
    SDL_RenderSetClipRect(s_renderer, &dest);
    s_mode = SDL_BLENDMODE_BLEND;
    const int32_t* ops = s_ops.data();
    size_t n = s_ops.size();
    for (size_t i = 0; i < n;) {
        int alpha;
        bool hard;
        switch (ops[i]) {
        case OP_FILL: {
            SetMode(SDL_BLENDMODE_BLEND);
            Rect(ox + ops[i + 1] * sx, oy + ops[i + 2] * sy, ops[i + 3] * sx, ops[i + 4] * sy, Color(ops[i + 5], 255));
            i += 6;
            break;
        }
        case OP_LINE: {
            int flags = ops[i + 7];
            bool gouraud = (flags & 8) && ops[i + 5] != ops[i + 6];
            uint32_t c0 = Blend(flags, ops[i + 5], alpha, hard);
            uint32_t c1 = gouraud ? Blend(flags, ops[i + 6], alpha, hard) : c0;
            Line(ox + (ops[i + 1] + 0.5f) * sx, oy + (ops[i + 2] + 0.5f) * sy,
                 ox + (ops[i + 3] + 0.5f) * sx, oy + (ops[i + 4] + 0.5f) * sy,
                 Color(c0, alpha), Color(c1, alpha), width, hard);
            i += 8;
            break;
        }
        case OP_TILE: {
            uint32_t rgb = Blend(ops[i + 6], ops[i + 5], alpha, hard);
            Rect(ox + ops[i + 1] * sx, oy + ops[i + 2] * sy, ops[i + 3] * sx, ops[i + 4] * sy, Color(rgb, alpha));
            i += 7;
            break;
        }
        default:
            i = n;
            break;
        }
    }
    Flush();
    SDL_RenderSetClipRect(s_renderer, nullptr);
}

static void DrawNative(const SDL_Rect& dest, bool smooth)
{
    if (s_frameTexture == nullptr || s_textureW != s_w || s_textureH != s_h) {
        if (s_frameTexture) {
            SDL_DestroyTexture(s_frameTexture);
        }
        s_frameTexture = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, s_w, s_h);
        SDL_SetTextureBlendMode(s_frameTexture, SDL_BLENDMODE_NONE);
        s_textureW = s_w;
        s_textureH = s_h;
    }
    SDL_UpdateTexture(s_frameTexture, nullptr, s_rgba.data(), s_w * 4);
    SDL_SetTextureScaleMode(s_frameTexture, smooth ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
    SDL_RenderCopy(s_renderer, s_frameTexture, nullptr, &dest);
}

void VideoDrawFrame(int picture, int screen)
{
    SDL_GetRendererOutputSize(s_renderer, &s_outW, &s_outH);
    SDL_SetRenderDrawBlendMode(s_renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(s_renderer, 0, 0, 0, 255);
    SDL_RenderClear(s_renderer);
    if (s_w <= 0 || s_h <= 0) {
        return;
    }
    SDL_Rect dest = { 0, 0, s_outW, s_outH };
    if (screen == SCREEN_4_3) {
        dest.w = s_outH * 4 / 3;
        dest.x = (s_outW - dest.w) / 2;
    }
    if (picture == PICTURE_SHARP && !s_fallback && !HasSprites()) {
        DrawSharp(dest);
    } else {
        /* pictures (the logos are sprites side by side) are scaled whole */
        DrawNative(dest, picture == PICTURE_SHARP);
    }
}

void VideoPresent()
{
    SDL_RenderPresent(s_renderer);
}

/* --- the messages' drawing, in 1280 x 720 --- */

void VideoRect(int x, int y, int w, int h, uint32_t rgb, int alpha)
{
    float k = s_outH / 720.0f;
    SDL_Rect r = { (int)(x * k), (int)(y * k), (int)(w * k), (int)(h * k) };
    SDL_SetRenderDrawBlendMode(s_renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(s_renderer, rgb >> 16, (rgb >> 8) & 255, rgb & 255, alpha);
    SDL_RenderFillRect(s_renderer, &r);
}

/* the next character of UTF-8 text (a bad sequence: '?') */
static int NextCodepoint(const char*& p)
{
    const unsigned char* s = (const unsigned char*)p;
    int c = s[0], n = 0;
    if (c < 0x80) {
        n = 0;
    } else if ((c & 0xE0) == 0xC0) {
        c &= 0x1F, n = 1;
    } else if ((c & 0xF0) == 0xE0) {
        c &= 0x0F, n = 2;
    } else if ((c & 0xF8) == 0xF0) {
        c &= 0x07, n = 3;
    } else {
        p++;
        return '?';
    }
    for (int i = 1; i <= n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            p += i;
            return '?';
        }
        c = c << 6 | (s[i] & 0x3F);
    }
    p += n + 1;
    return c;
}

/* the quad of a character, the pen moved on; '?' for one the font does not have */
static void Quad(int c, float* x, stbtt_aligned_quad* q)
{
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < NUM_RANGES; i++) {
            if (c >= s_ranges[i].first && c < s_ranges[i].first + s_ranges[i].count) {
                float y = 0;
                stbtt_GetPackedQuad(s_chars[i], FONT_ATLAS, FONT_ATLAS, c - s_ranges[i].first, x, &y, q, 0);
                return;
            }
        }
        c = '?';
    }
}

int VideoTextWidth(const char* text, int size)
{
    float x = 0;
    for (const char* p = text; *p;) {
        stbtt_aligned_quad q;
        Quad(NextCodepoint(p), &x, &q);
    }
    return (int)(x * size / FONT_PX);
}

int VideoText(int x, int y, const char* text, uint32_t rgb, int size)
{
    if (s_fontTexture == nullptr) {
        return 0;
    }
    float k = s_outH / 720.0f;
    float scale = (float)size / FONT_PX;
    float px = 0;
    SDL_SetTextureColorMod(s_fontTexture, rgb >> 16, (rgb >> 8) & 255, rgb & 255);
    for (const char* p = text; *p;) {
        stbtt_aligned_quad q;
        Quad(NextCodepoint(p), &px, &q);
        SDL_Rect src = { (int)(q.s0 * FONT_ATLAS + 0.5f), (int)(q.t0 * FONT_ATLAS + 0.5f),
                         (int)((q.s1 - q.s0) * FONT_ATLAS + 0.5f), (int)((q.t1 - q.t0) * FONT_ATLAS + 0.5f) };
        SDL_FRect dst = { (x + q.x0 * scale) * k, (y + (q.y0 + s_ascent) * scale) * k,
                          (q.x1 - q.x0) * scale * k, (q.y1 - q.y0) * scale * k };
        SDL_RenderCopyF(s_renderer, s_fontTexture, &src, &dst);
    }
    return (int)(px * scale);
}
