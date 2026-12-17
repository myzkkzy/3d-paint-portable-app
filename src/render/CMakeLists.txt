# render: 描く中身（#36、ADR-030）。rhi の抽象（rhi::Device・rhi::CommandList）と core だけを使う。
#   Qt と Vulkan のヘッダは使わない（ppa3d::rhi は Vulkan に依存しない INTERFACE ライブラリ）
add_library(
    ppa3d_render
    STATIC
        EnvironmentLighting.h
        EnvironmentLighting.cpp
        LayerThumbnails.h
        LayerThumbnails.cpp
        MeshRenderer.h
        MeshRenderer.cpp
        PaintTextures.h
        PaintTextures.cpp
        GpuMesh.h
        SeamPadding.h
        SeamPadding.cpp
        ShaderLoading.h
        ShaderLoading.cpp
        StrokePainter.h
        StrokePainter.cpp
        TriangleRenderer.h
        TriangleRenderer.cpp
        UndoTiles.h
        UndoTiles.cpp
)
add_library(ppa3d::render ALIAS ppa3d_render)

target_include_directories(ppa3d_render PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ppa3d_render PUBLIC ppa3d::rhi ppa3d::core PRIVATE ppa3d_compile_options)
