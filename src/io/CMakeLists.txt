# io: ファイルの読み書き（ADR-006）。Qt にも Vulkan にも依存しない
#   assimp は PRIVATE でリンクし、ヘッダを io/ の外に出さない（aiScene は AssimpImporter.cpp の中だけ）
find_package(assimp CONFIG REQUIRED)

add_library(ppa3d_io STATIC
    AssimpImporter.h
    AssimpImporter.cpp
    IImporter.h
)
add_library(ppa3d::io ALIAS ppa3d_io)

target_include_directories(ppa3d_io PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ppa3d_io
    PUBLIC ppa3d::core
    PRIVATE assimp::assimp ppa3d_compile_options)
