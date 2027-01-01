// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// The part of SDL's drawing calls that we use, drawn by the PS3's graphics chip.
// Its SDL (2.0.13) has no SDL_RenderGeometry, and its renderer draws little on
// the chip. Include this in place of calling SDL's: the names are turned into
// ours, and SDL_Renderer and SDL_Texture are our own objects. SDL is still used
// for surfaces, sound and controllers.
#pragma once
#include <SDL.h>
#include <SDL_image.h>

typedef struct SDL_Vertex {  // as SDL 2.0.18 has it
    SDL_FPoint position;
    SDL_Color color;
    SDL_FPoint tex_coord;
} SDL_Vertex;

// Newer than its SDL.
inline Uint64 SDL_GetTicks64() { return SDL_GetTicks(); }
#define SDL_SoftStretchLinear SDL_SoftStretch
// A picture from its file's bytes, shrunk as it is read towards the limit.
SDL_Surface* ps3LoadPicture(const void* file, int size, int limit);
// As IMG_Load_RW, reading WebP besides.
SDL_Surface* ps3LoadImage(SDL_RWops*, int close);
// The console's SDL counts pads but never says that one has appeared, and what
// opens them waits to be told.
inline int ps3PollEvent(SDL_Event* e) {
    static int told = 0;
    if (SDL_NumJoysticks() > told) {
        SDL_Event added;
        SDL_memset(&added, 0, sizeof added);
        added.type = SDL_JOYDEVICEADDED;
        added.jdevice.which = told++;
        SDL_PushEvent(&added);
    }
    return SDL_PollEvent(e);
}
// There is no window.
inline SDL_Window* ps3RenderGetWindow(SDL_Renderer*) { return nullptr; }

// Sets the screen up; SDL's video is not to be started. Null if it cannot.
SDL_Renderer* ps3CreateRenderer();
void ps3DestroyRenderer(SDL_Renderer*);
int ps3GetRendererInfo(SDL_Renderer*, SDL_RendererInfo*);
int ps3GetRendererOutputSize(SDL_Renderer*, int* w, int* h);
SDL_Texture* ps3CreateTexture(SDL_Renderer*, Uint32 format, int access, int w, int h);
SDL_Texture* ps3CreateTextureFromSurface(SDL_Renderer*, SDL_Surface*);
void ps3DestroyTexture(SDL_Texture*);
int ps3UpdateTexture(SDL_Texture*, const SDL_Rect*, const void* pixels, int pitch);
int ps3QueryTexture(SDL_Texture*, Uint32* format, int* access, int* w, int* h);
int ps3SetTextureBlendMode(SDL_Texture*, SDL_BlendMode);
int ps3SetTextureScaleMode(SDL_Texture*, SDL_ScaleMode);
int ps3SetTextureAlphaMod(SDL_Texture*, Uint8);
int ps3SetTextureColorMod(SDL_Texture*, Uint8, Uint8, Uint8);
int ps3SetRenderTarget(SDL_Renderer*, SDL_Texture*);
SDL_Texture* ps3GetRenderTarget(SDL_Renderer*);
int ps3SetRenderDrawColor(SDL_Renderer*, Uint8, Uint8, Uint8, Uint8);
int ps3GetRenderDrawColor(SDL_Renderer*, Uint8*, Uint8*, Uint8*, Uint8*);
int ps3SetRenderDrawBlendMode(SDL_Renderer*, SDL_BlendMode);
int ps3RenderSetClipRect(SDL_Renderer*, const SDL_Rect*);
int ps3RenderSetViewport(SDL_Renderer*, const SDL_Rect*);
int ps3RenderClear(SDL_Renderer*);
int ps3RenderFillRect(SDL_Renderer*, const SDL_Rect*);
int ps3RenderFillRectF(SDL_Renderer*, const SDL_FRect*);
int ps3RenderFillRectsF(SDL_Renderer*, const SDL_FRect*, int);
int ps3RenderDrawRectF(SDL_Renderer*, const SDL_FRect*);
int ps3RenderCopyF(SDL_Renderer*, SDL_Texture*, const SDL_Rect* from, const SDL_FRect* to);
int ps3RenderCopyEx(SDL_Renderer*, SDL_Texture*, const SDL_Rect* from, const SDL_Rect* to, double angle,
                    const SDL_Point* centre, SDL_RendererFlip);
int ps3RenderGeometry(SDL_Renderer*, SDL_Texture*, const SDL_Vertex*, int count, const int* indices, int indexCount);
int ps3RenderReadPixels(SDL_Renderer*, const SDL_Rect*, Uint32 format, void* pixels, int pitch);
int ps3RenderFlush(SDL_Renderer*);
void ps3RenderPresent(SDL_Renderer*);

#ifndef VXPINBALL_PS3_RENDERER
#define IMG_Load_RW ps3LoadImage
#define SDL_DestroyRenderer ps3DestroyRenderer
#define SDL_RenderGetWindow ps3RenderGetWindow
#define SDL_PollEvent ps3PollEvent
#define SDL_GetRendererInfo ps3GetRendererInfo
#define SDL_GetRendererOutputSize ps3GetRendererOutputSize
#define SDL_CreateTexture ps3CreateTexture
#define SDL_CreateTextureFromSurface ps3CreateTextureFromSurface
#define SDL_DestroyTexture ps3DestroyTexture
#define SDL_UpdateTexture ps3UpdateTexture
#define SDL_QueryTexture ps3QueryTexture
#define SDL_SetTextureBlendMode ps3SetTextureBlendMode
#define SDL_SetTextureScaleMode ps3SetTextureScaleMode
#define SDL_SetTextureAlphaMod ps3SetTextureAlphaMod
#define SDL_SetTextureColorMod ps3SetTextureColorMod
#define SDL_SetRenderTarget ps3SetRenderTarget
#define SDL_GetRenderTarget ps3GetRenderTarget
#define SDL_SetRenderDrawColor ps3SetRenderDrawColor
#define SDL_GetRenderDrawColor ps3GetRenderDrawColor
#define SDL_SetRenderDrawBlendMode ps3SetRenderDrawBlendMode
#define SDL_RenderSetClipRect ps3RenderSetClipRect
#define SDL_RenderSetViewport ps3RenderSetViewport
#define SDL_RenderClear ps3RenderClear
#define SDL_RenderFillRect ps3RenderFillRect
#define SDL_RenderFillRectF ps3RenderFillRectF
#define SDL_RenderFillRectsF ps3RenderFillRectsF
#define SDL_RenderDrawRectF ps3RenderDrawRectF
#define SDL_RenderCopyF ps3RenderCopyF
#define SDL_RenderCopyEx ps3RenderCopyEx
#define SDL_RenderGeometry ps3RenderGeometry
#define SDL_RenderReadPixels ps3RenderReadPixels
#define SDL_RenderFlush ps3RenderFlush
#define SDL_RenderPresent ps3RenderPresent
#endif
