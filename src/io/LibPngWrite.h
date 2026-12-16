#pragma once

/*
 * libpng で 16bit の PNG を書く C の関数（#112、ADR-068）。実装は LibPngWrite.c。
 *   libpng はエラーのときに longjmp で戻る。C++ の関数の途中を longjmp で飛び越えると
 *   デストラクタが呼ばれない（未定義の動作）ので、libpng を呼ぶのは C のファイルの中だけにする。
 *   エラーは戻り値で返す。PngWriter.cpp だけが使う。
 */

#include <stddef.h> // NOLINT(modernize-deprecated-headers): C のファイルからも読む
#include <stdint.h> // NOLINT(modernize-deprecated-headers): C のファイルからも読む

#ifdef __cplusplus
extern "C" {
#endif

/*
 * pixels（上の行から隙間なく並ぶ 16bit の値。1 画素 components 個）を PNG にし、write に少しずつ渡す。
 *   components は 1（グレー）、2（グレーとアルファ）、4（RGBA）のどれか。srgb が 0 でなければ sRGB チャンクを付ける。
 *   write は書けたら 0 以外、書けなければ 0 を返す（0 を返したら、そこでやめる）。例外を出してはいけない。
 *   成功したら 1、失敗したら 0 を返す。
 */
int ppa3dWritePng16(const uint16_t* pixels,
                    uint32_t width,
                    uint32_t height,
                    uint32_t components,
                    int srgb,
                    int (*write)(void* context, const unsigned char* data, size_t size),
                    void* context);

#ifdef __cplusplus
}
#endif
