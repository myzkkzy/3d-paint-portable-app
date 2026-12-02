find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_executable(ppa3d_core_tests
    core/LogTest.cpp
    core/VersionTest.cpp
    core/StrokeSampleTest.cpp
)
target_link_libraries(ppa3d_core_tests PRIVATE
    ppa3d::core
    GTest::gtest_main
    ppa3d_compile_options)

# GPU を必要とするテストには LABELS gpu を付ける（CI では除外）
gtest_discover_tests(ppa3d_core_tests PROPERTIES LABELS "core")

# rhi/vulkan：GPU を使わないテスト（GPU の選択の規則など）。CI でも実行する
add_executable(ppa3d_rhi_vulkan_tests
    rhi/GpuSelectionTest.cpp
    rhi/SwapchainConfigTest.cpp
)
target_link_libraries(ppa3d_rhi_vulkan_tests PRIVATE
    ppa3d::rhi_vulkan
    GTest::gtest_main
    ppa3d_compile_options)
gtest_discover_tests(ppa3d_rhi_vulkan_tests PROPERTIES LABELS "rhi")

# rhi/vulkan：実際の Vulkan ローダーとドライバが必要なテスト。gpu ラベル（CI では実行しない）
add_executable(ppa3d_rhi_vulkan_gpu_tests
    rhi/VulkanTestSupport.h
    rhi/VulkanInstanceTest.cpp
    rhi/VulkanDeviceTest.cpp
    rhi/VulkanPipelineTest.cpp
    rhi/VulkanSurfaceTest.cpp
)
target_include_directories(ppa3d_rhi_vulkan_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# 三角形のシェーダー（#27）はビルドした .spv を読む
target_compile_definitions(ppa3d_rhi_vulkan_gpu_tests PRIVATE
    PPA3D_SHADER_DIR="${PPA3D_SHADER_OUTPUT_DIR}")
add_dependencies(ppa3d_rhi_vulkan_gpu_tests ppa3d_shaders)
target_link_libraries(ppa3d_rhi_vulkan_gpu_tests PRIVATE
    ppa3d::rhi_vulkan
    GTest::gtest_main
    ppa3d_compile_options)
# ラベルは 1 つだけにする。PROPERTIES に "rhi;gpu" のようなリストを渡すと ; で分かれ、
# gpu が別のプロパティ名として扱われてラベルが付かない（CI で gpu を除外できなくなる）
gtest_discover_tests(ppa3d_rhi_vulkan_gpu_tests PROPERTIES LABELS "gpu")

# shaders：glslc で作った .spv がそろっているか（#26）。GPU は使わないので CI でも実行する
add_executable(ppa3d_shader_tests
    shaders/ShaderBuildTest.cpp
)
target_link_libraries(ppa3d_shader_tests PRIVATE
    GTest::gtest_main
    ppa3d_compile_options)
target_compile_definitions(ppa3d_shader_tests PRIVATE
    PPA3D_SHADER_DIR="${PPA3D_SHADER_OUTPUT_DIR}")
add_dependencies(ppa3d_shader_tests ppa3d_shaders)
gtest_discover_tests(ppa3d_shader_tests PROPERTIES LABELS "shaders")
