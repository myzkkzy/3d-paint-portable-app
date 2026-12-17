#pragma once

/*
 * stb_image で Radiance HDR（.hdr）を読む C の関数（#107、ADR-073）。実装は StbImageHdr.c。
 *   プロジェクトファイルの PNG を読む stb_image（StbImage.c。PNG だけ）とは別に、HDR だけを読めるようにして
 *   ビルドする（stb の関数は StbImageHdr.c の中だけで見える static にする）。EnvironmentReader.cpp だけが使う。
 */

#ifdef __cplusplus
extern "C" {
#endif

/* 読んだ画像。pixels はリニアの RGB の float（1 画素 3 個、上の行から） */
struct Ppa3dHdrImage
{
    float* pixels;
    int width;
    int height;
};

/*
 * data（length バイトの .hdr ファイルの中身）を image に読む。読めたら 1、読めなければ 0 を返す
 *   （理由は ppa3dHdrFailureReason。image は空になる）。読めた画素は ppa3dFreeHdr で解放する。
 */
int ppa3dLoadHdr(const void* data, int length, struct Ppa3dHdrImage* image);

/* image の画素を解放し、image を空にする */
void ppa3dFreeHdr(struct Ppa3dHdrImage* image);

/* 最後に読めなかった理由（英語。stb の文言） */
const char* ppa3dHdrFailureReason(void);

#ifdef __cplusplus
}
#endif
