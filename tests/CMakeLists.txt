find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_executable(
    ppa3d_core_tests
    core/BrushTest.cpp
    core/CameraTest.cpp
    core/ColorSpaceTest.cpp
    core/CommandTest.cpp
    core/DocumentTest.cpp
    core/ImageResampleTest.cpp
    core/LayerCommandsTest.cpp
    core/LogTest.cpp
    core/MeshTest.cpp
    core/MeshBvhTest.cpp
    core/NewDocumentTest.cpp
    core/OrbitCameraTest.cpp
    core/PathTextTest.cpp
    core/LightingTest.cpp
    core/PrimitivesTest.cpp
    core/VersionTest.cpp
    core/StrokeInterpolatorTest.cpp
    core/StrokeSampleTest.cpp
    core/StrokeTimingTest.cpp
    core/StrokeTilesTest.cpp
    core/TangentsTest.cpp
    core/TextureSetCommandsTest.cpp
    core/UvCheckTest.cpp
)
target_link_libraries(ppa3d_core_tests PRIVATE ppa3d::core GTest::gtest_main ppa3d_compile_options)

# GPU を必要とするテストには LABELS gpu を付ける（CI では lavapipe で別に実行する。ADR-031）
gtest_discover_tests(ppa3d_core_tests PROPERTIES LABELS "core")

# io：モデルの読み込みなど（GPU 不要）。CI でも実行する
#   テストモデルは assets/test/models/（LFS。tools/test-models/make_gltf_models.py で作る）
add_executable(
    ppa3d_io_tests
    io/AssimpImporterTest.cpp
    io/EnvironmentReaderTest.cpp
    io/ModelTextureTest.cpp
    io/PngWriterTest.cpp
    io/ProjectJsonTest.cpp
    io/ProjectReaderTest.cpp
    io/ProjectWriterTest.cpp
)
# 同梱の環境光の HDRI（#107）
set(PPA3D_ENVIRONMENT_FILE "${CMAKE_SOURCE_DIR}/assets/environments/studio_small_09_1k.hdr")
target_compile_definitions(
    ppa3d_io_tests
    PRIVATE
        PPA3D_TEST_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets/test"
        PPA3D_ENVIRONMENT_FILE="${PPA3D_ENVIRONMENT_FILE}"
)
# 書いたプロジェクトファイルを読み直して確かめるため、zip・JSON・PNG を読むライブラリを直接使う
find_package(zip CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(
    ppa3d_io_tests
    PRIVATE
        ppa3d::io
        ppa3d_render_test_support
        ppa3d_stb_image
        ppa3d_stb_image_write
        zip::zip
        nlohmann_json::nlohmann_json
        GTest::gtest_main
        ppa3d_compile_options
)
gtest_discover_tests(ppa3d_io_tests PROPERTIES LABELS "io")

# rhi/vulkan：GPU を使わないテスト（GPU の選択の規則など）。CI でも実行する
add_executable(
    ppa3d_rhi_vulkan_tests rhi/ConvertTest.cpp rhi/GpuSelectionTest.cpp rhi/ResourcePoolTest.cpp
    rhi/DepthFormatTest.cpp rhi/SwapchainConfigTest.cpp
)
target_link_libraries(
    ppa3d_rhi_vulkan_tests
    PRIVATE ppa3d::rhi_vulkan GTest::gtest_main ppa3d_compile_options
)
gtest_discover_tests(ppa3d_rhi_vulkan_tests PROPERTIES LABELS "rhi")

# rhi/vulkan：実際の Vulkan ローダーとドライバが必要なテスト。gpu ラベル（CI では lavapipe で実行する。ADR-031）
add_executable(
    ppa3d_rhi_vulkan_gpu_tests
    rhi/VulkanTestSupport.h
    rhi/VulkanInstanceTest.cpp
    rhi/VulkanDeviceTest.cpp
    rhi/VulkanPipelineTest.cpp
    rhi/VulkanRhiDeviceTest.cpp
    rhi/VulkanSurfaceTest.cpp
    rhi/VulkanUploadTest.cpp
)
target_include_directories(ppa3d_rhi_vulkan_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# 三角形のシェーダー（#27）はビルドした .spv を読む
target_compile_definitions(
    ppa3d_rhi_vulkan_gpu_tests
    PRIVATE PPA3D_SHADER_DIR="${PPA3D_SHADER_OUTPUT_DIR}"
)
add_dependencies(ppa3d_rhi_vulkan_gpu_tests ppa3d_shaders)
target_link_libraries(
    ppa3d_rhi_vulkan_gpu_tests
    PRIVATE ppa3d::render ppa3d::rhi_vulkan GTest::gtest_main ppa3d_compile_options
)
# ラベルは 1 つだけにする。PROPERTIES に "rhi;gpu" のようなリストを渡すと ; で分かれ、
# gpu が別のプロパティ名として扱われてラベルが付かない（CI で gpu を除外できなくなる）
gtest_discover_tests(ppa3d_rhi_vulkan_gpu_tests PROPERTIES LABELS "gpu")

# render：描画テストの道具（#28、ADR-021）
#   Image：PNG の読み書きと比較（GPU 不要）。OffscreenRenderer：オフスクリーンに描いて読み戻す（テスト専用）
#   PNG の読み書きは、本体と同じ stb の実装（src/io の ppa3d_stb_image・ppa3d_stb_image_write）を使う

add_library(
    ppa3d_render_test_support
    STATIC render/Image.h render/Image.cpp render/OffscreenRenderer.h render/OffscreenRenderer.cpp
)
target_include_directories(ppa3d_render_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(
    ppa3d_render_test_support
    PUBLIC ppa3d::rhi_vulkan
    PRIVATE ppa3d_stb_image ppa3d_stb_image_write ppa3d_compile_options
)

# render：画像の比較の規則（GPU 不要）。CI でも実行する
add_executable(ppa3d_render_tests render/ImageTest.cpp)
target_link_libraries(
    ppa3d_render_tests
    PRIVATE ppa3d_render_test_support GTest::gtest_main ppa3d_compile_options
)
gtest_discover_tests(ppa3d_render_tests PROPERTIES LABELS "render")

# render：オフスクリーンに描いて基準画像と比べる。gpu ラベル（CI では lavapipe で実行する。ADR-031）
#   基準画像は assets/test/render/（LFS）。一致しないときの画像はビルドフォルダの test-output/render/ に出す
#   テスト専用のシェーダー（render/shaders/）は配布物に入れないので、ビルドフォルダの test-shaders/ に置く
include(Ppa3dShaders)
ppa3d_add_shaders(
    ppa3d_test_shaders
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/test-shaders"
    SOURCES render/shaders/overlap.vert render/shaders/overlap.frag
)
add_executable(
    ppa3d_render_gpu_tests
    render/ReferenceImage.h
    render/ReferenceImage.cpp
    render/TestEnvironment.h
    render/TestEnvironment.cpp
    render/EnvironmentLightingTest.cpp
    render/HeightNormalTest.cpp
    render/OffscreenDepthTest.cpp
    render/OffscreenMeshTest.cpp
    render/OffscreenTriangleTest.cpp
    render/PaintCompositeTest.cpp
    render/PaintStrokeTest.cpp
    render/PbrShadingTest.cpp
    render/UndoTilesTest.cpp
)
target_compile_definitions(
    ppa3d_render_gpu_tests
    PRIVATE
        PPA3D_SHADER_DIR="${PPA3D_SHADER_OUTPUT_DIR}"
        PPA3D_TEST_SHADER_DIR="${CMAKE_CURRENT_BINARY_DIR}/test-shaders"
        PPA3D_TEST_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets/test"
        PPA3D_TEST_OUTPUT_DIR="${CMAKE_BINARY_DIR}/test-output"
        PPA3D_ENVIRONMENT_FILE="${PPA3D_ENVIRONMENT_FILE}"
)
add_dependencies(ppa3d_render_gpu_tests ppa3d_shaders ppa3d_test_shaders)
target_link_libraries(
    ppa3d_render_gpu_tests
    PRIVATE
        ppa3d_render_test_support ppa3d::render ppa3d::io GTest::gtest_main ppa3d_compile_options
)
gtest_discover_tests(ppa3d_render_gpu_tests PROPERTIES LABELS "gpu")

# shaders：glslc で作った .spv がそろっているか（#26）。GPU は使わないので CI でも実行する
add_executable(ppa3d_shader_tests shaders/ShaderBuildTest.cpp)
target_link_libraries(ppa3d_shader_tests PRIVATE GTest::gtest_main ppa3d_compile_options)
target_compile_definitions(ppa3d_shader_tests PRIVATE PPA3D_SHADER_DIR="${PPA3D_SHADER_OUTPUT_DIR}")
add_dependencies(ppa3d_shader_tests ppa3d_shaders)
gtest_discover_tests(ppa3d_shader_tests PROPERTIES LABELS "shaders")

# app：Qt のウィジェット（#84）。画面を出さない offscreen で動かすので CI でも実行する
#   Qt の DLL の場所は実行時に渡す。ビルド時に exe を動かす gtest_discover_tests は使わず、1 つのテストとして登録する
add_executable(
    ppa3d_app_tests
    app/BrushPanelTest.cpp
    app/ChannelViewMenuTest.cpp
    app/ExportNamesTest.cpp
    app/GpuMemoryTest.cpp
    app/LayerPanelTest.cpp
    app/ModelTextureImportTest.cpp
    app/PanelScrollAreaTest.cpp
    app/TextureExporterTest.cpp
    app/ProjectSaverTest.cpp
    app/ProjectLoaderTest.cpp
    app/AutosaveStoreTest.cpp
    app/RecentFilesTest.cpp
    app/StartupOptionsTest.cpp
    ${CMAKE_SOURCE_DIR}/src/app/BrushPanel.h
    ${CMAKE_SOURCE_DIR}/src/app/BrushPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ChannelViewMenu.h
    ${CMAKE_SOURCE_DIR}/src/app/ChannelViewMenu.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ColorPicker.h
    ${CMAKE_SOURCE_DIR}/src/app/ColorPicker.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ExportNames.h
    ${CMAKE_SOURCE_DIR}/src/app/ExportNames.cpp
    ${CMAKE_SOURCE_DIR}/src/app/GpuMemory.h
    ${CMAKE_SOURCE_DIR}/src/app/GpuMemory.cpp
    ${CMAKE_SOURCE_DIR}/src/app/LayerPanel.h
    ${CMAKE_SOURCE_DIR}/src/app/LayerPanel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/PanelScrollArea.h
    ${CMAKE_SOURCE_DIR}/src/app/PanelScrollArea.cpp
    ${CMAKE_SOURCE_DIR}/src/app/TextureExporter.h
    ${CMAKE_SOURCE_DIR}/src/app/TextureExporter.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ModelTextureImport.h
    ${CMAKE_SOURCE_DIR}/src/app/ModelTextureImport.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ProjectLoader.h
    ${CMAKE_SOURCE_DIR}/src/app/ProjectLoader.cpp
    ${CMAKE_SOURCE_DIR}/src/app/ProjectSaver.h
    ${CMAKE_SOURCE_DIR}/src/app/ProjectSaver.cpp
    ${CMAKE_SOURCE_DIR}/src/app/AutosaveStore.h
    ${CMAKE_SOURCE_DIR}/src/app/AutosaveStore.cpp
    ${CMAKE_SOURCE_DIR}/src/app/RecentFiles.h
    ${CMAKE_SOURCE_DIR}/src/app/RecentFiles.cpp
    ${CMAKE_SOURCE_DIR}/src/app/StartupOptions.h
    ${CMAKE_SOURCE_DIR}/src/app/StartupOptions.cpp
)
target_link_libraries(
    ppa3d_app_tests
    PRIVATE
        ppa3d::core
        ppa3d::io
        ppa3d::render
        Qt6::Widgets
        zip::zip # 保存したプロジェクトファイルの中身を確かめる
        GTest::gtest
        ppa3d_compile_options
)
target_compile_definitions(
    ppa3d_app_tests
    PRIVATE PPA3D_TEST_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets/test"
)
add_test(NAME AppWidgetTests COMMAND ppa3d_app_tests)
set_tests_properties(
    AppWidgetTests
    PROPERTIES
        LABELS "app" ENVIRONMENT "QT_QPA_PLATFORM=offscreen" ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
)
