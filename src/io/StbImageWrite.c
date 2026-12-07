/*
 * stb_image_write の実装（#86、ADR-048）。PNG の書き出し（PngWriter.cpp と描画テスト）に使う。
 *   stb は C のライブラリなので C でビルドする。stb の中のコードは自前のコードではないので、
 *   clang-tidy の対象（src/・tests/ の .cpp）に入れない（静的解析の警告が stb の中で出るため）。
 *   ファイルには自前で書く（stb にパスを渡すと、Windows で日本語のパスを扱えないため）。
 */
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
