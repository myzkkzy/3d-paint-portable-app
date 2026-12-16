/*
 * libpng による 16bit の PNG の書き出し（#112、ADR-068）。8bit は stb_image_write（StbImageWrite.c）のまま。
 *   libpng はエラーのときに longjmp で戻るので、libpng を呼ぶのはこの C のファイルの中だけにする（LibPngWrite.h）。
 *   C のファイルも clang-tidy の対象（C++ 専用のチェックは clang-tidy が外す）。
 *   ファイルには PngWriter.cpp が書く（libpng にパスを渡さない。Windows で日本語のパスを扱うため）。
 */
#include "io/LibPngWrite.h"

#include <png.h>

/* 1 つの値のビット数（C には constexpr が無いので、列挙の定数にする） */
enum { kBitDepth = 16 };

typedef struct Ppa3dPngSink
{
    int (*write)(void* context, const unsigned char* data, size_t size);
    void* context;
} Ppa3dPngSink;

static void writeData(png_structp png, png_bytep data, size_t length)
{
    Ppa3dPngSink* sink = (Ppa3dPngSink*) png_get_io_ptr(png);
    if (!sink->write(sink->context, data, length)) {
        png_error(png, "cannot store the PNG bytes");
    }
}

static void flushData(png_structp png)
{
    (void) png; /* メモリに書くので、することは無い */
}

/* 標準のエラー処理は stderr に書くので、書かずに setjmp の場所へ戻る */
static void onError(png_structp png, png_const_charp message)
{
    (void) message;
    png_longjmp(png, 1);
}

static void onWarning(png_structp png, png_const_charp message)
{
    (void) png;
    (void) message;
}

/* 大きさ・値の数・sRGB は、どれも整数で隣り合う（libpng と同じ並び） */
/* NOLINTBEGIN(bugprone-easily-swappable-parameters) */
int ppa3dWritePng16(const uint16_t* pixels,
                    uint32_t width,
                    uint32_t height,
                    uint32_t components,
                    int srgb,
                    int (*write)(void* context, const unsigned char* data, size_t size),
                    void* context)
/* NOLINTEND(bugprone-easily-swappable-parameters) */
{
    if (pixels == NULL || write == NULL || width == 0 || height == 0
        || (components != 1 && components != 2 && components != 4)) {
        return 0;
    }
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, onError, onWarning);
    if (png == NULL) {
        return 0;
    }
    png_infop info = png_create_info_struct(png);
    if (info == NULL) {
        png_destroy_write_struct(&png, NULL);
        return 0;
    }
    int color_type = PNG_COLOR_TYPE_GRAY;
    if (components == 2) {
        color_type = PNG_COLOR_TYPE_GRAY_ALPHA;
    } else if (components == 4) {
        color_type = PNG_COLOR_TYPE_RGBA;
    }
    Ppa3dPngSink sink = {write, context};
    /* png と info は setjmp の後で書き換えないので、戻ってきた後もそのまま使える */
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        return 0;
    }

    png_set_write_fn(png, &sink, writeData, flushData);
    png_set_IHDR(png,
                 info,
                 width,
                 height,
                 kBitDepth,
                 color_type,
                 PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    if (srgb) {
        png_set_sRGB(png, info, PNG_sRGB_INTENT_PERCEPTUAL);
    }
    png_write_info(png, info);
    /* PNG の 16bit の値はビッグエンディアン。Windows x64 はリトルエンディアンなので並べ替える */
    png_set_swap(png);

    const size_t row_values = (size_t) width * components;
    for (uint32_t row = 0; row < height; ++row) {
        png_write_row(png, (png_const_bytep) (pixels + (row_values * row)));
    }
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    return 1;
}
