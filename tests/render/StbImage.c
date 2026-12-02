/*
 * stb_image / stb_image_write の実装（#28、ADR-021）。描画テストの PNG の読み書きだけに使う。
 *   stb は C のライブラリなので C でビルドする。stb の中のコードは自前のコードではないので、
 *   clang-tidy の対象（src/・tests/ の .cpp）に入れない（静的解析の警告が stb の中で出るため）。
 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
