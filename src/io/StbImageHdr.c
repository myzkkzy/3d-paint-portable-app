/*
 * stb_image で Radiance HDR（.hdr）を読む（#107、ADR-073）。環境光の HDRI（EnvironmentReader.cpp）に使う。
 *   HDR だけを読めるようにし、大きさの上限をテクスチャの最大（8K）にする。
 *   stb の関数は STB_IMAGE_STATIC でこのファイルの中だけにし、PNG を読む StbImage.c と名前がぶつからないようにする。
 *   ファイルは自前で読み、メモリから画素に戻す（stb にパスを渡すと、Windows で日本語のパスを扱えないため）。
 *   clang-tidy の静的解析（clang-analyzer）は、stb の中（vcpkg のシステムヘッダ）の誤検出を、このファイルから
 *   呼ぶ経路として報告してしまう。解析のとき（__clang_analyzer__）だけ stb を呼ばないようにする
 *   （stb の中は解析しない。StbImage.c と同じ扱い）。
 */
#define STBI_NO_STDIO
#define STBI_ONLY_HDR
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include "io/StbImageHdr.h"

#include <stddef.h>

int ppa3dLoadHdr(const void* data, int length, struct Ppa3dHdrImage* image)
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
    /* RGB の 3 成分にそろえて読む */
    image->pixels = stbi_loadf_from_memory((const stbi_uc*) data,
                                           length,
                                           &image->width,
                                           &image->height,
                                           &components,
                                           3);
    return image->pixels != NULL;
#endif
}

void ppa3dFreeHdr(struct Ppa3dHdrImage* image)
{
#ifndef __clang_analyzer__
    stbi_image_free(image->pixels);
#endif
    image->pixels = NULL;
    image->width = 0;
    image->height = 0;
}

const char* ppa3dHdrFailureReason(void)
{
    return stbi_failure_reason();
}
