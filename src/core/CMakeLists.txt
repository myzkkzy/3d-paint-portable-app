# core: Qt にも Vulkan にも依存しないドメイン層
#   spdlog はログの窓口（Log.cpp）の実装だけに使い、PRIVATE でリンクする（ADR-016）
#   mikktspace はタンジェントの計算（Tangents.cpp）の実装だけに使い、PRIVATE でリンクする（ADR-034）
add_library(
    ppa3d_core
    STATIC
        Bounds.h
        Brush.h
        Brush.cpp
        Camera.h
        Camera.cpp
        Channel.h
        Channel.cpp
        ColorSpace.h
        ColorSpace.cpp
        Command.h
        Command.cpp
        Document.h
        Document.cpp
        Image.h
        ImageResample.h
        ImageResample.cpp
        LayerCommands.h
        LayerCommands.cpp
        Lighting.h
        Lighting.cpp
        Log.h
        Log.cpp
        Mesh.h
        Mesh.cpp
        MeshBvh.h
        MeshBvh.cpp
        NewDocument.h
        NewDocument.cpp
        OrbitCamera.h
        OrbitCamera.cpp
        PathText.h
        PathText.cpp
        Primitives.h
        Primitives.cpp
        Ray.h
        Ray.cpp
        SpanAt.h
        StrokeCommand.h
        StrokeCommand.cpp
        StrokeInterpolator.h
        StrokeInterpolator.cpp
        StrokeSample.h
        StrokeTiming.h
        StrokeTiming.cpp
        StrokeTiles.h
        StrokeTiles.cpp
        Tangents.h
        Tangents.cpp
        TextureSetCommands.h
        TextureSetCommands.cpp
        UvCheck.h
        UvCheck.cpp
        Version.h
        Version.cpp
)
add_library(ppa3d::core ALIAS ppa3d_core)

target_include_directories(ppa3d_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(
    ppa3d_core
    PUBLIC glm::glm
    PRIVATE spdlog::spdlog mikktspace::mikktspace ppa3d_compile_options
)
target_compile_definitions(ppa3d_core PRIVATE PPA3D_VERSION_STRING="${PPA3D_VERSION_FULL}")
