/*
 * stb_image で、モデルに付いているテクスチャ（PNG・JPEG）を読む（#110、ADR-076）。
 *   glTF の標準の画像の形式は PNG と JPEG なので、この 2 つだけを読めるようにし、大きさの上限をテクスチャの最大（8K）にする。
 *   stb の関数は STB_IMAGE_STATIC でこのファイルの中だけにし、StbImage.c と名前がぶつからないようにする。
 *   clang-tidy の静的解析のときだけ stb を呼ばない理由は、StbImageHdr.c と同じ。
 */
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "io/StbImageModel.h"

#include <stddef.h>

int ppa3dCanLoadModelImage(const void* data, int length)
{
#ifdef __clang_analyzer__
    (void) data;
    (void) length;
    return 0;
#else
    int width = 0;
    int height = 0;
    int components = 0;
    return stbi_info_from_memory((const stbi_uc*) data, length, &width, &height, &components) != 0
           && width > 0 && height > 0 && width <= STBI_MAX_DIMENSIONS
           && height <= STBI_MAX_DIMENSIONS;
#endif
}

int ppa3dLoadModelImage(const void* data, int length, struct Ppa3dModelImage* image)
{
    image->pixels = NULL;
    image->width = 0;
    image->height = 0;
#ifdef __clang_analyzer__
    (void) data;
    (void) length;
    return 0;
#else
    int components = 0;
    image->pixels = stbi_load_from_memory((const stbi_uc*) data,
                                          length,
                                          &image->width,
                                          &image->height,
                                          &components,
                                          4);
    return image->pixels != NULL;
#endif
}

void ppa3dFreeModelImage(struct Ppa3dModelImage* image)
{
#ifndef __clang_analyzer__
    stbi_image_free(image->pixels);
#endif
    image->pixels = NULL;
    image->width = 0;
    image->height = 0;
}

const char* ppa3dModelImageFailureReason(void)
{
    return stbi_failure_reason();
}
