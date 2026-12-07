# io: ファイルの読み書き（ADR-006）。Qt にも Vulkan にも依存しない
#   assimp は PRIVATE でリンクし、ヘッダを io/ の外に出さない（aiScene は AssimpImporter.cpp の中だけ）
#   stb_image_write も PRIVATE（PngWriter.cpp の中だけ。ADR-048）
find_package(assimp CONFIG REQUIRED)
find_package(Stb REQUIRED)

# stb の実装は C の小さなライブラリでビルドする（StbImageWrite.c）。自前のコードではないので、
# C++ のコンパイル設定（ppa3d_compile_options）を付けない。描画テストも同じものを使う
add_library(ppa3d_stb_image_write STATIC StbImageWrite.c)
set_target_properties(ppa3d_stb_image_write PROPERTIES AUTOMOC OFF)  # Qt を使わない
# stb のヘッダは外部のヘッダとして扱い、警告を出さない（vcpkg のほかのヘッダと同じ）
target_include_directories(ppa3d_stb_image_write SYSTEM PUBLIC ${Stb_INCLUDE_DIR})
if(MSVC)
    target_compile_options(ppa3d_stb_image_write PRIVATE /utf-8)  # コメントが日本語なので
endif()

add_library(ppa3d_io STATIC
    AssimpImporter.h
    AssimpImporter.cpp
    IImporter.h
    PngWriter.h
    PngWriter.cpp
)
add_library(ppa3d::io ALIAS ppa3d_io)

target_include_directories(ppa3d_io PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ppa3d_io
    PUBLIC ppa3d::core
    PRIVATE assimp::assimp ppa3d_stb_image_write ppa3d_compile_options)
