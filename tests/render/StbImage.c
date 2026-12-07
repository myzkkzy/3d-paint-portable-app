/*
 * stb_image の実装（#28、ADR-021）。テストで PNG を読むのに使う（書く側は src/io/StbImageWrite.c）。
 *   stb は C のライブラリなので C でビルドする。stb の中のコードは自前のコードではないので、
 *   clang-tidy の対象（src/・tests/ の .cpp）に入れない（静的解析の警告が stb の中で出るため）。
 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>
