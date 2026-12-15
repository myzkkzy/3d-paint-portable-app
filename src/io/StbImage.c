/*
 * stb_image の実装（#28、#97、ADR-021、ADR-058）。プロジェクトファイルのレイヤーの画像（ProjectReader.cpp）と、
 * テストで PNG を読むのに使う（書く側は StbImageWrite.c）。
 *   stb は C のライブラリなので C でビルドする。このファイルは clang-tidy の対象だが、stb の中のコードは
 *   vcpkg のヘッダ（システムヘッダ）にあるので解析しない（.clang-tidy の SystemHeaders: false）。
 *   人から受け取ったファイルも読むので、PNG だけにし、大きさの上限をテクスチャの最大（8K）にする（ADR-058）。
 *   ファイルは自前で読み、メモリから画素に戻す（stb にパスを渡すと、Windows で日本語のパスを扱えないため）。
 */
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_MAX_DIMENSIONS 8192
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
