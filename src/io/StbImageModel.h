#pragma once

/*
 * stb_image で、モデルに付いているテクスチャ（PNG・JPEG）を読む C の関数（#110、ADR-076）。実装は StbImageModel.c。
 *   プロジェクトファイルの PNG を読む stb_image（StbImage.c。PNG だけ）とは別に、JPEG も読めるようにしてビルドする
 *   （stb の関数は StbImageModel.c の中だけで見える static にする）。ModelTextureReader.cpp だけが使う。
 */

#ifdef __cplusplus
extern "C" {
#endif

/* 読んだ画像。pixels は 8bit の RGBA（1 画素 4 バイト、上の行から）。16bit の PNG も 8bit に直す */
struct Ppa3dModelImage
{
    unsigned char* pixels;
    int width;
    int height;
};

/* data（length バイトのファイルの中身）が読める形式の画像か（見出しだけを調べる）。読めそうなら 1、違えば 0 */
int ppa3dCanLoadModelImage(const void* data, int length);

/*
 * data（length バイトのファイルの中身）を image に読む。読めたら 1、読めなければ 0 を返す
 *   （理由は ppa3dModelImageFailureReason。image は空になる）。読めた画素は ppa3dFreeModelImage で解放する。
 */
int ppa3dLoadModelImage(const void* data, int length, struct Ppa3dModelImage* image);

/* image の画素を解放し、image を空にする */
void ppa3dFreeModelImage(struct Ppa3dModelImage* image);

/* 最後に読めなかった理由（英語。stb の文言。スレッドごと） */
const char* ppa3dModelImageFailureReason(void);

#ifdef __cplusplus
}
#endif
