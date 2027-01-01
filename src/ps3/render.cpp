// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// See render.h. The setup follows PSL1GHT's headers and the PS3 renderer
// proposed for SDL3 (zlib licence, libsdl-org/SDL pull request 16171).
#define VXPINBALL_PS3_RENDERER
#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <malloc.h>
#include <unistd.h>
#include <vector>

#include <rsx/rsx.h>
#include <sysutil/video.h>

#include "draw_vpo.h"
#include "plain_fpo.h"
#include "textured_fpo.h"

struct SDL_Texture {
    int w = 0, h = 0, access = 0;
    Uint32 pitch = 0, offset = 0;
    uint8_t* pixels = nullptr;  // in graphics memory
    SDL_BlendMode blend = SDL_BLENDMODE_NONE;
    bool smooth = false;
    SDL_Color mod{255, 255, 255, 255};
    bool busy = false;  // the chip may still be reading or writing it
};

namespace {
constexpr int kBuffers = 2;
// The list of what the chip is to do, and the main memory it can read: the console
// has little to spare.
constexpr Uint32 kCommands = 0x80000, kHost = 2 * 0x100000;
constexpr Uint32 kVertexBytes = 8 * 0x100000;
constexpr u8 kLabel = 64;  // the first of those left to programs

struct Program {
    rsxFragmentProgram* program = nullptr;
    u32 offset = 0;
};
}  // namespace

struct SDL_Renderer {
    gcmContextData* context = nullptr;
    int w = 0, h = 0;  // of the screen
    Uint32 pitch = 0, screen[kBuffers] = {}, depth = 0;
    uint8_t* buffer[kBuffers] = {};
    int back = 0;

    rsxVertexProgram* vertices = nullptr;
    void* vertexCode = nullptr;
    const rsxProgramConst* place = nullptr;
    u8 position = 0, color = 0, uv = 0;
    Program plain, textured;

    uint8_t* ring = nullptr;  // vertices on their way to the chip
    Uint32 ringOffset = 0, used = 0;
    u32 label = 0;
    std::vector<SDL_Texture*> inUse;

    SDL_Texture* target = nullptr;
    SDL_Color draw{0, 0, 0, 255};
    SDL_BlendMode drawBlend = SDL_BLENDMODE_NONE, premultiplied = SDL_BLENDMODE_NONE;
    SDL_Rect clip{}, view{};
    bool clipped = false, viewed = false;
    std::vector<SDL_Vertex> scratch;

    int width() const { return target ? target->w : w; }
    int height() const { return target ? target->h : h; }
};

namespace {
SDL_Renderer* only = nullptr;  // textures are destroyed without saying whose

// Waits until the chip has done all it was given.
void finish(SDL_Renderer* r) {
    ++r->label;
    rsxSetWriteBackendLabel(r->context, kLabel, r->label);
    rsxFlushBuffer(r->context);
    while (*reinterpret_cast<volatile u32*>(gcmGetLabelAddress(kLabel)) != r->label) usleep(30);
    for (SDL_Texture* t : r->inUse) t->busy = false;
    r->inUse.clear();
    r->used = 0;
}

void uses(SDL_Renderer* r, SDL_Texture* t) {
    if (t->busy) return;
    t->busy = true;
    r->inUse.push_back(t);
}

// Points the chip at what is drawn on, and limits it to the view and the clip.
void aim(SDL_Renderer* r) {
    gcmSurface s;
    std::memset(&s, 0, sizeof s);
    s.type = GCM_SURFACE_TYPE_LINEAR;
    s.antiAlias = GCM_SURFACE_CENTER_1;
    s.colorFormat = GCM_SURFACE_A8R8G8B8;
    s.colorTarget = GCM_SURFACE_TARGET_0;
    for (u32 i = 0; i < GCM_MAX_MRT_COUNT; ++i) {
        s.colorLocation[i] = GCM_LOCATION_RSX;
        s.colorOffset[i] = r->screen[r->back];
        s.colorPitch[i] = 64;
    }
    s.colorOffset[0] = r->target ? r->target->offset : r->screen[r->back];
    s.colorPitch[0] = r->target ? r->target->pitch : r->pitch;
    // Depth is not used, but a surface must name somewhere for it.
    s.depthFormat = GCM_SURFACE_ZETA_Z16;
    s.depthLocation = GCM_LOCATION_RSX;
    s.depthOffset = r->depth;
    s.depthPitch = 64;
    s.width = u16(r->width());
    s.height = u16(r->height());
    if (r->target) uses(r, r->target);
    rsxSetSurface(r->context, &s);

    const u16 w = s.width, h = s.height;
    const f32 scale[4] = {w * 0.5f, h * -0.5f, 0.5f, 0.f};
    const f32 offset[4] = {w * 0.5f, h * 0.5f, 0.5f, 0.f};
    rsxSetViewport(r->context, 0, 0, w, h, 0.f, 1.f, scale, offset);

    SDL_Rect area{0, 0, w, h};
    if (r->viewed && !SDL_IntersectRect(&area, &r->view, &area)) area = {0, 0, 0, 0};
    if (r->clipped) {
        SDL_Rect clip = r->clip;
        if (r->viewed) clip.x += r->view.x, clip.y += r->view.y;
        if (!SDL_IntersectRect(&area, &clip, &area)) area = {0, 0, 0, 0};
    }
    rsxSetScissor(r->context, u16(area.x), u16(area.y), u16(area.w), u16(area.h));
}

void setBlend(SDL_Renderer* r, SDL_BlendMode mode) {
    if (mode == SDL_BLENDMODE_NONE) {
        rsxSetBlendEnable(r->context, GCM_FALSE);
        return;
    }
    u16 from = GCM_SRC_ALPHA, to = GCM_ONE_MINUS_SRC_ALPHA, fromAlpha = GCM_ONE, toAlpha = GCM_ONE_MINUS_SRC_ALPHA;
    if (mode == SDL_BLENDMODE_ADD) to = GCM_ONE, fromAlpha = GCM_ZERO, toAlpha = GCM_ONE;
    else if (mode == SDL_BLENDMODE_MOD) from = GCM_ZERO, to = GCM_SRC_COLOR, fromAlpha = GCM_ZERO, toAlpha = GCM_ONE;
    else if (mode == r->premultiplied) from = GCM_ONE;
    rsxSetBlendFunc(r->context, from, to, fromAlpha, toAlpha);
    rsxSetBlendEquation(r->context, GCM_FUNC_ADD, GCM_FUNC_ADD);
    rsxSetBlendEnable(r->context, GCM_TRUE);
}

// Draws triangles, three vertices each, given in pixels of the view.
// Into graphics memory, a word at a time. It may not go through memcpy, which
// clears whole cache lines first when there is much to copy: that memory is not
// cached, and what is written comes out blank.
void store(void* to, const void* from, size_t bytes) {
    volatile uint32_t* out = static_cast<volatile uint32_t*>(to);
    const uint8_t* in = static_cast<const uint8_t*>(from);
    for (size_t i = 0; i < bytes / 4; ++i) {
        uint32_t word;
        __builtin_memcpy(&word, in + i * 4, 4);
        out[i] = word;
    }
}

int triangles(SDL_Renderer* r, SDL_Texture* texture, const SDL_Vertex* vertices, const int* indices, int count,
              SDL_BlendMode blend, SDL_Color mod) {
    count -= count % 3;
    const int most = int(kVertexBytes / sizeof(SDL_Vertex)) / 3 * 3;
    for (int done = 0; done < count;) {
        const int now = std::min(count - done, most);
        const Uint32 bytes = (Uint32(now) * sizeof(SDL_Vertex) + 127) & ~127u;
        if (r->used + bytes > kVertexBytes) finish(r);
        SDL_Vertex* out = reinterpret_cast<SDL_Vertex*>(r->ring + r->used);
        const float dx = r->viewed ? float(r->view.x) : 0.f, dy = r->viewed ? float(r->view.y) : 0.f;
        const bool tinted = mod.r != 255 || mod.g != 255 || mod.b != 255 || mod.a != 255;
        for (int i = 0; i < now; ++i) {
            SDL_Vertex v = vertices[indices ? indices[done + i] : done + i];
            v.position.x += dx;
            v.position.y += dy;
            if (tinted) {
                v.color.r = Uint8(v.color.r * mod.r / 255);
                v.color.g = Uint8(v.color.g * mod.g / 255);
                v.color.b = Uint8(v.color.b * mod.b / 255);
                v.color.a = Uint8(v.color.a * mod.a / 255);
            }
            out[i] = v;  // whole, as graphics memory is slow to write piece by piece
        }
        aim(r);
        setBlend(r, blend);
        const Program& fragment = texture ? r->textured : r->plain;
        rsxLoadVertexProgram(r->context, r->vertices, r->vertexCode);
        const f32 place[4] = {2.f / r->width(), -2.f / r->height(), -1.f, 1.f};
        rsxSetVertexProgramParameter(r->context, r->vertices, r->place, place);
        rsxLoadFragmentProgramLocation(r->context, fragment.program, fragment.offset, GCM_LOCATION_RSX);
        const Uint32 at = r->ringOffset + r->used;
        rsxBindVertexArrayAttrib(r->context, r->position, 0, at + offsetof(SDL_Vertex, position), sizeof(SDL_Vertex), 2,
                                 GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(r->context, r->color, 0, at + offsetof(SDL_Vertex, color), sizeof(SDL_Vertex), 4,
                                 GCM_VERTEX_DATA_TYPE_U8, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(r->context, r->uv, 0, at + offsetof(SDL_Vertex, tex_coord), sizeof(SDL_Vertex), 2,
                                 GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        if (texture) {
            gcmTexture t;
            std::memset(&t, 0, sizeof t);
            t.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
            t.mipmap = 1;
            t.dimension = GCM_TEXTURE_DIMS_2D;
            t.cubemap = GCM_FALSE;
            t.remap = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
                       (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
                       (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
                       (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
                       (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
                       (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
                       (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
                       (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));
            t.width = u16(texture->w);
            t.height = u16(texture->h);
            t.depth = 1;
            t.location = GCM_LOCATION_RSX;
            t.pitch = texture->pitch;
            t.offset = texture->offset;
            uses(r, texture);
            rsxInvalidateTextureCache(r->context, GCM_INVALIDATE_TEXTURE);
            rsxLoadTexture(r->context, 0, &t);
            rsxTextureControl(r->context, 0, GCM_TRUE, 0, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
            const u8 filter = texture->smooth ? GCM_TEXTURE_LINEAR : GCM_TEXTURE_NEAREST;
            rsxTextureFilter(r->context, 0, 0, filter, filter, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
            rsxTextureWrapMode(r->context, 0, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE,
                               GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
        }
        rsxDrawVertexArray(r->context, GCM_TYPE_TRIANGLES, 0, u32(now));
        r->used += bytes;
        done += now;
    }
    return 0;
}

// A rectangle, its corners in turn, as two triangles.
int quad(SDL_Renderer* r, SDL_Texture* texture, const SDL_FPoint (&corner)[4], const SDL_FRect& part,
         SDL_Color color, SDL_BlendMode blend) {
    const SDL_FPoint uv[4] = {{part.x, part.y}, {part.x + part.w, part.y},
                              {part.x + part.w, part.y + part.h}, {part.x, part.y + part.h}};
    SDL_Vertex v[6];
    const int order[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 6; ++i) v[i] = {corner[order[i]], color, uv[order[i]]};
    return triangles(r, texture, v, nullptr, 6, blend, {255, 255, 255, 255});
}

bool program(const void* binary, Program& out) {
    out.program = reinterpret_cast<rsxFragmentProgram*>(const_cast<void*>(binary));
    void* code = nullptr;
    u32 size = 0;
    rsxFragmentProgramGetUCode(out.program, &code, &size);
    void* held = rsxMemalign(64, size);
    if (!held) return false;
    store(held, code, (size + 3) & ~3u);
    rsxAddressToOffset(held, &out.offset);
    return true;
}
}  // namespace

SDL_Renderer* ps3CreateRenderer() {
    static SDL_Renderer renderer;
    SDL_Renderer* r = &renderer;
    if (only) return only;

    void* host = memalign(0x100000, kHost);
    if (!host || rsxInit(&r->context, kCommands, kHost, host)) {
        SDL_SetError("the graphics chip will not start");
        return nullptr;
    }
    videoState state;
    videoResolution size;
    if (videoGetState(0, 0, &state) || videoGetResolution(state.displayMode.resolution, &size)) {
        SDL_SetError("no screen");
        return nullptr;
    }
    r->w = size.width;
    r->h = size.height;
    r->pitch = Uint32(r->w) * 4;
    videoConfiguration config;
    std::memset(&config, 0, sizeof config);
    config.resolution = state.displayMode.resolution;
    config.format = VIDEO_BUFFER_FORMAT_XRGB;
    config.aspect = state.displayMode.aspect;
    config.pitch = r->pitch;
    videoConfigure(0, &config, nullptr, 0);
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (int i = 0; i < kBuffers; ++i) {
        r->buffer[i] = static_cast<uint8_t*>(rsxMemalign(64, r->pitch * Uint32(r->h)));
        if (!r->buffer[i]) return nullptr;
        rsxAddressToOffset(r->buffer[i], &r->screen[i]);
        gcmSetDisplayBuffer(u8(i), r->screen[i], r->pitch, u32(r->w), u32(r->h));
    }
    void* depth = rsxMemalign(64, 64 * 4096);
    r->ring = static_cast<uint8_t*>(rsxMemalign(128, kVertexBytes));
    if (!depth || !r->ring) return nullptr;
    rsxAddressToOffset(depth, &r->depth);
    rsxAddressToOffset(r->ring, &r->ringOffset);

    r->vertices = reinterpret_cast<rsxVertexProgram*>(const_cast<u8*>(draw_vpo));
    u32 length = 0;
    rsxVertexProgramGetUCode(r->vertices, &r->vertexCode, &length);
    r->place = rsxVertexProgramGetConst(r->vertices, "place");
    const rsxProgramAttrib* position = rsxVertexProgramGetAttrib(r->vertices, "position");
    const rsxProgramAttrib* color = rsxVertexProgramGetAttrib(r->vertices, "color");
    const rsxProgramAttrib* uv = rsxVertexProgramGetAttrib(r->vertices, "uv");
    if (!r->place || !position || !color || !uv || !program(plain_fpo, r->plain) ||
        !program(textured_fpo, r->textured)) {
        SDL_SetError("the shaders cannot be used");
        return nullptr;
    }
    r->position = u8(position->index);
    r->color = u8(color->index);
    r->uv = u8(uv->index);
    r->premultiplied = SDL_ComposeCustomBlendMode(
        SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ONE,
        SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_BLENDOPERATION_ADD);

    rsxSetColorMask(r->context, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(r->context, 0);
    rsxSetDepthTestEnable(r->context, GCM_FALSE);
    rsxSetDepthWriteEnable(r->context, GCM_FALSE);
    rsxSetCullFaceEnable(r->context, GCM_FALSE);
    rsxSetShadeModel(r->context, GCM_SHADE_MODEL_SMOOTH);
    gcmResetFlipStatus();
    only = r;
    return r;
}

void ps3DestroyRenderer(SDL_Renderer* r) {
    if (r) finish(r);
}

int ps3GetRendererInfo(SDL_Renderer*, SDL_RendererInfo* info) {
    std::memset(info, 0, sizeof *info);
    info->name = "rsx";
    info->flags = SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE;
    info->num_texture_formats = 1;
    info->texture_formats[0] = SDL_PIXELFORMAT_ARGB8888;
    info->max_texture_width = info->max_texture_height = 4096;
    return 0;
}

int ps3GetRendererOutputSize(SDL_Renderer* r, int* w, int* h) {
    if (w) *w = r->width();
    if (h) *h = r->height();
    return 0;
}

SDL_Texture* ps3CreateTexture(SDL_Renderer* r, Uint32 format, int access, int w, int h) {
    if (format != SDL_PIXELFORMAT_ARGB8888 || w < 1 || h < 1 || w > 4096 || h > 4096) {
        SDL_SetError("a texture of %dx%d in that format cannot be made", w, h);
        return nullptr;
    }
    const Uint32 pitch = (Uint32(w) * 4 + 63) & ~63u;  // what can be drawn on needs this
    // What is drawn onto has whole pages to itself: the emulator follows drawing
    // by the page, and a picture sharing one with it came out blank.
    const bool drawnOn = access == SDL_TEXTUREACCESS_TARGET;
    const Uint32 align = drawnOn ? 4096 : 64;
    const Uint32 bytes = drawnOn ? (pitch * Uint32(h) + 4095) & ~4095u : pitch * Uint32(h);
    uint8_t* pixels = static_cast<uint8_t*>(rsxMemalign(align, bytes));
    if (!pixels) {
        SDL_SetError("out of graphics memory");
        return nullptr;
    }
    SDL_Texture* t = new SDL_Texture;
    t->w = w;
    t->h = h;
    t->access = access;
    t->pitch = pitch;
    t->pixels = pixels;
    rsxAddressToOffset(pixels, &t->offset);
    (void)r;
    return t;
}

void ps3DestroyTexture(SDL_Texture* t) {
    if (!t || !only) return;
    if (only->target == t) only->target = nullptr;
    if (t->busy) finish(only);
    rsxFree(t->pixels);
    delete t;
}

int ps3UpdateTexture(SDL_Texture* t, const SDL_Rect* rect, const void* pixels, int pitch) {
    const SDL_Rect all{0, 0, t->w, t->h};
    const SDL_Rect to = rect ? *rect : all;
    if (t->busy) finish(only);
    for (int y = 0; y < to.h; ++y)
        store(t->pixels + Uint32(to.y + y) * t->pitch + to.x * 4,
              static_cast<const uint8_t*>(pixels) + y * pitch, size_t(to.w) * 4);
    return 0;
}

SDL_Texture* ps3CreateTextureFromSurface(SDL_Renderer* r, SDL_Surface* surface) {
    SDL_Surface* converted = SDL_ConvertSurfaceFormat(surface, SDL_PIXELFORMAT_ARGB8888, 0);
    if (!converted) return nullptr;
    SDL_Texture* t = ps3CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, converted->w, converted->h);
    if (t) {
        ps3UpdateTexture(t, nullptr, converted->pixels, converted->pitch);
        // As SDL does: see-through if the surface was.
        if (surface->format->Amask || SDL_HasColorKey(surface)) t->blend = SDL_BLENDMODE_BLEND;
    }
    SDL_FreeSurface(converted);
    return t;
}

int ps3QueryTexture(SDL_Texture* t, Uint32* format, int* access, int* w, int* h) {
    if (!t) return -1;
    if (format) *format = SDL_PIXELFORMAT_ARGB8888;
    if (access) *access = t->access;
    if (w) *w = t->w;
    if (h) *h = t->h;
    return 0;
}

int ps3SetTextureBlendMode(SDL_Texture* t, SDL_BlendMode mode) {
    if (!t) return -1;
    t->blend = mode;
    return 0;
}
int ps3SetTextureScaleMode(SDL_Texture* t, SDL_ScaleMode mode) {
    if (!t) return -1;
    t->smooth = mode != SDL_ScaleModeNearest;
    return 0;
}
int ps3SetTextureAlphaMod(SDL_Texture* t, Uint8 a) {
    if (!t) return -1;
    t->mod.a = a;
    return 0;
}
int ps3SetTextureColorMod(SDL_Texture* t, Uint8 red, Uint8 green, Uint8 blue) {
    if (!t) return -1;
    t->mod = {red, green, blue, t->mod.a};
    return 0;
}

// As SDL does, a target has its own view and clip: the screen's come back with it.
int ps3SetRenderTarget(SDL_Renderer* r, SDL_Texture* t) {
    static SDL_Rect clip, view;
    static bool clipped, viewed;
    if (t == r->target) return 0;
    if (!r->target) {
        clip = r->clip, view = r->view, clipped = r->clipped, viewed = r->viewed;
        r->clipped = r->viewed = false;
    }
    r->target = t;
    if (!t) r->clip = clip, r->view = view, r->clipped = clipped, r->viewed = viewed;
    else r->clipped = r->viewed = false;
    return 0;
}
SDL_Texture* ps3GetRenderTarget(SDL_Renderer* r) { return r->target; }

int ps3SetRenderDrawColor(SDL_Renderer* r, Uint8 red, Uint8 green, Uint8 blue, Uint8 alpha) {
    r->draw = {red, green, blue, alpha};
    return 0;
}
int ps3GetRenderDrawColor(SDL_Renderer* r, Uint8* red, Uint8* green, Uint8* blue, Uint8* alpha) {
    if (red) *red = r->draw.r;
    if (green) *green = r->draw.g;
    if (blue) *blue = r->draw.b;
    if (alpha) *alpha = r->draw.a;
    return 0;
}
int ps3SetRenderDrawBlendMode(SDL_Renderer* r, SDL_BlendMode mode) {
    r->drawBlend = mode;
    return 0;
}
int ps3RenderSetClipRect(SDL_Renderer* r, const SDL_Rect* rect) {
    r->clipped = rect != nullptr;
    if (rect) r->clip = *rect;
    return 0;
}
int ps3RenderSetViewport(SDL_Renderer* r, const SDL_Rect* rect) {
    r->viewed = rect != nullptr;
    if (rect) r->view = *rect;
    return 0;
}

int ps3RenderClear(SDL_Renderer* r) {
    // The whole of what is drawn on, whatever the view and clip.
    const bool clipped = r->clipped, viewed = r->viewed;
    r->clipped = r->viewed = false;
    const float w = float(r->width()), h = float(r->height());
    const SDL_FPoint corner[4] = {{0, 0}, {w, 0}, {w, h}, {0, h}};
    quad(r, nullptr, corner, {0, 0, 0, 0}, r->draw, SDL_BLENDMODE_NONE);
    r->clipped = clipped;
    r->viewed = viewed;
    return 0;
}

int ps3RenderFillRectF(SDL_Renderer* r, const SDL_FRect* rect) {
    const SDL_FRect all{0, 0, float(r->viewed ? r->view.w : r->width()), float(r->viewed ? r->view.h : r->height())};
    const SDL_FRect& f = rect ? *rect : all;
    const SDL_FPoint corner[4] = {{f.x, f.y}, {f.x + f.w, f.y}, {f.x + f.w, f.y + f.h}, {f.x, f.y + f.h}};
    return quad(r, nullptr, corner, {0, 0, 0, 0}, r->draw, r->drawBlend);
}
int ps3RenderFillRect(SDL_Renderer* r, const SDL_Rect* rect) {
    if (!rect) return ps3RenderFillRectF(r, nullptr);
    const SDL_FRect f{float(rect->x), float(rect->y), float(rect->w), float(rect->h)};
    return ps3RenderFillRectF(r, &f);
}
int ps3RenderFillRectsF(SDL_Renderer* r, const SDL_FRect* rects, int count) {
    // All at once: a display is hundreds of small squares.
    r->scratch.clear();
    for (int i = 0; i < count; ++i) {
        const SDL_FRect& f = rects[i];
        const SDL_FPoint c[4] = {{f.x, f.y}, {f.x + f.w, f.y}, {f.x + f.w, f.y + f.h}, {f.x, f.y + f.h}};
        for (int k : {0, 1, 2, 0, 2, 3}) r->scratch.push_back({c[k], r->draw, {0, 0}});
    }
    return triangles(r, nullptr, r->scratch.data(), nullptr, int(r->scratch.size()), r->drawBlend,
                     {255, 255, 255, 255});
}
int ps3RenderDrawRectF(SDL_Renderer* r, const SDL_FRect* f) {
    if (!f) return -1;
    const SDL_FRect sides[4] = {{f->x, f->y, f->w, 1}, {f->x, f->y + f->h - 1, f->w, 1},
                                {f->x, f->y + 1, 1, f->h - 2}, {f->x + f->w - 1, f->y + 1, 1, f->h - 2}};
    return ps3RenderFillRectsF(r, sides, 4);
}

int ps3RenderCopyF(SDL_Renderer* r, SDL_Texture* t, const SDL_Rect* from, const SDL_FRect* to) {
    if (!t) return -1;
    const SDL_FRect all{0, 0, float(r->viewed ? r->view.w : r->width()), float(r->viewed ? r->view.h : r->height())};
    const SDL_FRect& f = to ? *to : all;
    const SDL_Rect whole{0, 0, t->w, t->h};
    const SDL_Rect& s = from ? *from : whole;
    const SDL_FPoint corner[4] = {{f.x, f.y}, {f.x + f.w, f.y}, {f.x + f.w, f.y + f.h}, {f.x, f.y + f.h}};
    return quad(r, t, corner,
                {float(s.x) / t->w, float(s.y) / t->h, float(s.w) / t->w, float(s.h) / t->h}, t->mod, t->blend);
}

int ps3RenderCopyEx(SDL_Renderer* r, SDL_Texture* t, const SDL_Rect* from, const SDL_Rect* to, double angle,
                    const SDL_Point* centre, SDL_RendererFlip flip) {
    if (!t) return -1;
    const SDL_Rect screen{0, 0, r->viewed ? r->view.w : r->width(), r->viewed ? r->view.h : r->height()};
    const SDL_Rect& d = to ? *to : screen;
    const SDL_Rect whole{0, 0, t->w, t->h};
    const SDL_Rect& s = from ? *from : whole;
    const float cx = d.x + (centre ? float(centre->x) : d.w / 2.f), cy = d.y + (centre ? float(centre->y) : d.h / 2.f);
    const float turn = float(angle * M_PI / 180), c = std::cos(turn), sn = std::sin(turn);
    SDL_FPoint corner[4] = {{float(d.x), float(d.y)}, {float(d.x + d.w), float(d.y)},
                            {float(d.x + d.w), float(d.y + d.h)}, {float(d.x), float(d.y + d.h)}};
    for (SDL_FPoint& p : corner) {
        const float x = p.x - cx, y = p.y - cy;
        p = {cx + x * c - y * sn, cy + x * sn + y * c};
    }
    SDL_FRect part{float(s.x) / t->w, float(s.y) / t->h, float(s.w) / t->w, float(s.h) / t->h};
    if (flip & SDL_FLIP_HORIZONTAL) part.x += part.w, part.w = -part.w;
    if (flip & SDL_FLIP_VERTICAL) part.y += part.h, part.h = -part.h;
    return quad(r, t, corner, part, t->mod, t->blend);
}

int ps3RenderGeometry(SDL_Renderer* r, SDL_Texture* t, const SDL_Vertex* vertices, int count, const int* indices,
                      int indexCount) {
    if (!vertices) return -1;
    return triangles(r, t, vertices, indices, indices ? indexCount : count, t ? t->blend : r->drawBlend,
                     t ? t->mod : SDL_Color{255, 255, 255, 255});
}

int ps3RenderReadPixels(SDL_Renderer* r, const SDL_Rect* rect, Uint32 format, void* pixels, int pitch) {
    if (format && format != SDL_PIXELFORMAT_ARGB8888) return SDL_SetError("only ARGB8888 can be read");
    const SDL_Rect all{0, 0, r->width(), r->height()};
    const SDL_Rect& from = rect ? *rect : all;
    finish(r);
    const uint8_t* source = r->target ? r->target->pixels : r->buffer[r->back];
    const Uint32 stride = r->target ? r->target->pitch : r->pitch;
    for (int y = 0; y < from.h; ++y)
        std::memcpy(static_cast<uint8_t*>(pixels) + y * pitch, source + Uint32(from.y + y) * stride + from.x * 4,
                    size_t(from.w) * 4);
    return 0;
}

int ps3RenderFlush(SDL_Renderer* r) {
    rsxFlushBuffer(r->context);
    return 0;
}

void ps3RenderPresent(SDL_Renderer* r) {
    gcmSetFlip(r->context, u8(r->back));
    rsxFlushBuffer(r->context);
    gcmSetWaitFlip(r->context);
    finish(r);
    // The flip happens at the screen's next refresh: wait for it, so that the
    // buffer drawn on next is not the one still shown.
    while (gcmGetFlipStatus()) usleep(200);
    gcmResetFlipStatus();
    r->back = (r->back + 1) % kBuffers;
}
