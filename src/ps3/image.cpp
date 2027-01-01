// SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
// Pictures, shrunk as they are read. The console has too little memory to hold a
// large one at full size on its way to a smaller texture: a playfield can be 100
// MB unpacked. It also reads WebP, which the console's SDL_image cannot.
#include <SDL.h>
#include <SDL_image.h>
#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <vector>
#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>

namespace {

// Averages squares of n by n pixels of the rows it is given into one surface.
class Shrunk {
public:
    Shrunk(int w, int h, int limit) : wide_(w), n_(std::max(1, std::max(w, h) / std::max(1, limit))) {
        surface_ = SDL_CreateRGBSurfaceWithFormat(0, std::max(1, w / n_), std::max(1, h / n_), 32,
                                                  SDL_PIXELFORMAT_ARGB8888);
        if (surface_) sum_.assign(size_t(surface_->w) * 5, 0);  // red, green, blue by alpha, alpha, pixels
    }
    ~Shrunk() { SDL_FreeSurface(surface_); }
    bool made() const { return surface_ != nullptr; }

    // The next row: red, green, blue and, if step is 4, alpha.
    void row(const uint8_t* p, int step) {
        const int out = at_ / n_;
        if (out < surface_->h) {
            for (int x = 0; x < wide_; ++x, p += step) {
                const int into = x / n_;
                if (into >= surface_->w) break;
                const uint32_t a = step == 4 ? p[3] : 255;
                uint32_t* s = &sum_[size_t(into) * 5];
                s[0] += p[0] * a, s[1] += p[1] * a, s[2] += p[2] * a, s[3] += a, s[4] += 1;
            }
            if (++at_ % n_ == 0) finish(out);
        }
    }
    SDL_Surface* take() {
        SDL_Surface* s = surface_;
        surface_ = nullptr;
        return s;
    }

private:
    void finish(int y) {
        uint32_t* out = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(surface_->pixels) + y * surface_->pitch);
        for (int x = 0; x < surface_->w; ++x) {
            uint32_t* s = &sum_[size_t(x) * 5];
            const uint32_t a = s[3];
            out[x] = !a ? 0 : (a / s[4]) << 24 | (s[0] / a) << 16 | (s[1] / a) << 8 | (s[2] / a);
            std::memset(s, 0, 5 * sizeof *s);
        }
    }

    int wide_, n_, at_ = 0;
    SDL_Surface* surface_ = nullptr;
    std::vector<uint32_t> sum_;
};

struct Memory {
    const uint8_t* at;
    size_t left;
};

void readMemory(png_structp png, png_bytep to, png_size_t count) {
    Memory& m = *static_cast<Memory*>(png_get_io_ptr(png));
    if (count > m.left) png_error(png, "cut short");
    std::memcpy(to, m.at, count);
    m.at += count;
    m.left -= count;
}

// Null for one stored interlaced, which cannot be read a row at a time.
SDL_Surface* readPng(const uint8_t* data, size_t size, int limit) {
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    if (!info) {
        png_destroy_read_struct(&png, nullptr, nullptr);
        return nullptr;
    }
    Memory from{data, size};
    // Held outside the jump's reach, so that they are let go of after it.
    std::vector<uint8_t> row;
    Shrunk* volatile shrunk = nullptr;
    SDL_Surface* result = nullptr;
    if (!setjmp(png_jmpbuf(png))) {
        png_set_read_fn(png, &from, readMemory);
        png_read_info(png, info);
        const int w = int(png_get_image_width(png, info)), h = int(png_get_image_height(png, info));
        if (png_get_interlace_type(png, info) == PNG_INTERLACE_NONE) {
            png_set_expand(png);  // palettes, few bits, and see-through colours
            png_set_strip_16(png);
            png_set_gray_to_rgb(png);
            png_set_add_alpha(png, 255, PNG_FILLER_AFTER);
            png_read_update_info(png, info);
            row.resize(size_t(w) * 4);
            shrunk = new Shrunk(w, h, limit);
            if (shrunk->made()) {
                for (int y = 0; y < h; ++y) {
                    png_read_row(png, row.data(), nullptr);
                    shrunk->row(row.data(), 4);
                }
                result = shrunk->take();
            }
        }
    }
    delete shrunk;
    png_destroy_read_struct(&png, &info, nullptr);
    return result;
}

struct JpegError {
    jpeg_error_mgr base;
    jmp_buf back;
};

void jpegFailed(j_common_ptr jpeg) { longjmp(reinterpret_cast<JpegError*>(jpeg->err)->back, 1); }

SDL_Surface* readJpeg(const uint8_t* data, size_t size, int limit) {
    jpeg_decompress_struct jpeg;
    JpegError error;
    jpeg.err = jpeg_std_error(&error.base);
    error.base.error_exit = jpegFailed;  // not to end the program, as it would
    std::vector<uint8_t> row;
    Shrunk* volatile shrunk = nullptr;
    SDL_Surface* result = nullptr;
    if (!setjmp(error.back)) {
        jpeg_create_decompress(&jpeg);
        jpeg_mem_src(&jpeg, const_cast<unsigned char*>(data), size);
        jpeg_read_header(&jpeg, TRUE);
        jpeg.out_color_space = JCS_RGB;
        jpeg_start_decompress(&jpeg);
        const int w = int(jpeg.output_width), h = int(jpeg.output_height);
        row.resize(size_t(w) * 3);
        shrunk = new Shrunk(w, h, limit);
        if (shrunk->made()) {
            while (int(jpeg.output_scanline) < h) {
                JSAMPROW into = row.data();
                jpeg_read_scanlines(&jpeg, &into, 1);
                shrunk->row(row.data(), 3);
            }
            jpeg_finish_decompress(&jpeg);
            result = shrunk->take();
        }
    }
    delete shrunk;
    jpeg_destroy_decompress(&jpeg);
    return result;
}

SDL_Surface* readWebp(const uint8_t* data, size_t size, int limit) {
    WebPDecoderConfig config;
    if (!WebPInitDecoderConfig(&config) || WebPGetFeatures(data, size, &config.input) != VP8_STATUS_OK) return nullptr;
    int w = config.input.width, h = config.input.height;
    const float k = std::min(1.f, float(limit) / std::max(w, h));
    if (k < 1) {
        w = std::max(1, int(w * k)), h = std::max(1, int(h * k));
        config.options.use_scaling = 1;
        config.options.scaled_width = w;
        config.options.scaled_height = h;
    }
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return nullptr;
    // The console is big-endian, so ARGB in memory is the order it wants.
    config.output.colorspace = MODE_ARGB;
    config.output.is_external_memory = 1;
    config.output.u.RGBA.rgba = static_cast<uint8_t*>(s->pixels);
    config.output.u.RGBA.stride = s->pitch;
    config.output.u.RGBA.size = size_t(s->pitch) * size_t(h);
    if (WebPDecode(data, size, &config) != VP8_STATUS_OK) {
        SDL_FreeSurface(s);
        return nullptr;
    }
    return s;
}

}  // namespace

// A picture from its file's bytes, no more than about twice the limit wide or
// high; the caller brings it down the rest of the way.
SDL_Surface* ps3LoadPicture(const void* file, int size, int limit) {
    const uint8_t* data = static_cast<const uint8_t*>(file);
    SDL_Surface* s = nullptr;
    if (size > 12 && !std::memcmp(data, "RIFF", 4) && !std::memcmp(data + 8, "WEBP", 4))
        s = readWebp(data, size_t(size), limit);
    else if (size > 8 && !png_sig_cmp(const_cast<png_bytep>(data), 0, 8)) s = readPng(data, size_t(size), limit);
    else if (size > 2 && data[0] == 0xff && data[1] == 0xd8) s = readJpeg(data, size_t(size), limit);
    if (!s) {  // the rest, and what the above would not take
        s = IMG_Load_RW(SDL_RWFromConstMem(file, size), 1);
        if (!s) return nullptr;
    }
    return s;
}

SDL_Surface* ps3LoadImage(SDL_RWops* source, int close) {
    if (!source) return nullptr;
    const Sint64 start = SDL_RWtell(source), size = SDL_RWsize(source) - start;
    std::vector<uint8_t> file(size > 0 ? size_t(size) : 0);
    const bool read = !file.empty() && SDL_RWread(source, file.data(), 1, file.size()) == file.size();
    if (close) SDL_RWclose(source);
    if (!read) return nullptr;
    return ps3LoadPicture(file.data(), int(file.size()), 4096);
}
