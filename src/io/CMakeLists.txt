# io: ファイルの読み書き（ADR-006）。Qt にも Vulkan にも依存しない
#   assimp は PRIVATE でリンクし、ヘッダを io/ の外に出さない（aiScene は AssimpImporter.cpp の中だけ）
#   stb_image_write も PRIVATE（PngWriter.cpp の中だけ。ADR-048）。stb_image も PRIVATE（ProjectReader.cpp の中だけ。ADR-058）
#   プロジェクトファイルの zip（kubazip）と JSON（nlohmann-json）も PRIVATE（ADR-057）
#   libpng も PRIVATE（16bit の PNG。LibPngWrite.c の中だけ。ADR-068）
#   環境光の HDRI（.hdr）も stb_image で読む（StbImageHdr.c の中だけ。ADR-073）
#   モデルに付いているテクスチャ（PNG・JPEG）も stb_image で読む（StbImageModel.c の中だけ。ADR-076）
find_package(assimp CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_package(zip CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(PNG REQUIRED)

# stb の実装は C の小さなライブラリでビルドする（StbImageWrite.c）。自前のコードではないので、
# C++ のコンパイル設定（ppa3d_compile_options）を付けない。描画テストも同じものを使う
add_library(ppa3d_stb_image_write STATIC StbImageWrite.c)
set_target_properties(ppa3d_stb_image_write PROPERTIES AUTOMOC OFF) # Qt を使わない
# stb のヘッダは外部のヘッダとして扱い、警告を出さない（vcpkg のほかのヘッダと同じ）
target_include_directories(ppa3d_stb_image_write SYSTEM PUBLIC ${Stb_INCLUDE_DIR})
if(MSVC)
    target_compile_options(ppa3d_stb_image_write PRIVATE /utf-8) # コメントが日本語なので
endif()

# 読む側（StbImage.c。PNG だけ）。プロジェクトを開くのと、テストで PNG を読むのに使う
add_library(ppa3d_stb_image STATIC StbImage.c)
set_target_properties(ppa3d_stb_image PROPERTIES AUTOMOC OFF)
target_include_directories(ppa3d_stb_image SYSTEM PUBLIC ${Stb_INCLUDE_DIR})
if(MSVC)
    target_compile_options(ppa3d_stb_image PRIVATE /utf-8)
endif()

# HDR を読む側（StbImageHdr.c。.hdr だけ）。環境光の HDRI を読むのに使う（ADR-073）。
# stb の関数は static にして、PNG を読む ppa3d_stb_image と名前がぶつからないようにする
add_library(ppa3d_stb_image_hdr STATIC StbImageHdr.h StbImageHdr.c)
set_target_properties(ppa3d_stb_image_hdr PROPERTIES AUTOMOC OFF)
target_include_directories(ppa3d_stb_image_hdr PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_include_directories(ppa3d_stb_image_hdr SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
if(MSVC)
    target_compile_options(ppa3d_stb_image_hdr PRIVATE /utf-8)
endif()

# モデルに付いているテクスチャ（PNG・JPEG）を読む側（StbImageModel.c。ADR-076）。stb の関数は static にする
add_library(ppa3d_stb_image_model STATIC StbImageModel.h StbImageModel.c)
set_target_properties(ppa3d_stb_image_model PROPERTIES AUTOMOC OFF)
target_include_directories(ppa3d_stb_image_model PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_include_directories(ppa3d_stb_image_model SYSTEM PRIVATE ${Stb_INCLUDE_DIR})
if(MSVC)
    target_compile_options(ppa3d_stb_image_model PRIVATE /utf-8)
endif()

# 16bit の PNG を libpng で書く C の関数（LibPngWrite.c）。libpng はエラーのときに longjmp で戻るので、
# C++ のコードと分けて C でビルドする（ADR-068）。C のコードなので、C++ のコンパイル設定は付けない
add_library(ppa3d_libpng_write STATIC LibPngWrite.h LibPngWrite.c)
set_target_properties(ppa3d_libpng_write PROPERTIES AUTOMOC OFF)
target_include_directories(ppa3d_libpng_write PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ppa3d_libpng_write PRIVATE PNG::PNG)
if(MSVC)
    target_compile_options(ppa3d_libpng_write PRIVATE /W4 /utf-8)
endif()

add_library(
    ppa3d_io
    STATIC
        AssimpImporter.h
        AssimpImporter.cpp
        EnvironmentReader.h
        EnvironmentReader.cpp
        IImporter.h
        ModelTextureReader.h
        ModelTextureReader.cpp
        PngWriter.h
        PngWriter.cpp
        ProjectJson.h
        ProjectJson.cpp
        ProjectReader.h
        ProjectReader.cpp
        ProjectWriter.h
        ProjectWriter.cpp
)
add_library(ppa3d::io ALIAS ppa3d_io)

target_include_directories(ppa3d_io PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(
    ppa3d_io
    PUBLIC ppa3d::core
    PRIVATE
        assimp::assimp
        ppa3d_stb_image_write
        ppa3d_stb_image
        ppa3d_stb_image_hdr
        ppa3d_stb_image_model
        ppa3d_libpng_write
        zip::zip
        nlohmann_json::nlohmann_json
        ppa3d_compile_options
)
# 暗黙の型変換を使わない（型の誤りをコンパイルで見つける。ADR-057）
target_compile_definitions(ppa3d_io PRIVATE JSON_USE_IMPLICIT_CONVERSIONS=0)
