find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

add_executable(p3d_core_tests
    core/LogTest.cpp
    core/VersionTest.cpp
    core/StrokeSampleTest.cpp
)
target_link_libraries(p3d_core_tests PRIVATE
    p3d::core
    GTest::gtest_main
    p3d_compile_options)

# GPU を必要とするテストには LABELS gpu を付ける（CI では除外）
gtest_discover_tests(p3d_core_tests PROPERTIES LABELS "core")

# rhi/vulkan：GPU を使わないテスト（GPU の選択の規則など）。CI でも実行する
add_executable(p3d_rhi_vulkan_tests
    rhi/GpuSelectionTest.cpp
    rhi/SwapchainConfigTest.cpp
)
target_link_libraries(p3d_rhi_vulkan_tests PRIVATE
    p3d::rhi_vulkan
    GTest::gtest_main
    p3d_compile_options)
gtest_discover_tests(p3d_rhi_vulkan_tests PROPERTIES LABELS "rhi")

# rhi/vulkan：実際の Vulkan ローダーとドライバが必要なテスト。gpu ラベル（CI では実行しない）
add_executable(p3d_rhi_vulkan_gpu_tests
    rhi/VulkanTestSupport.h
    rhi/VulkanInstanceTest.cpp
    rhi/VulkanDeviceTest.cpp
    rhi/VulkanSurfaceTest.cpp
)
target_include_directories(p3d_rhi_vulkan_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(p3d_rhi_vulkan_gpu_tests PRIVATE
    p3d::rhi_vulkan
    GTest::gtest_main
    p3d_compile_options)
# ラベルは 1 つだけにする。PROPERTIES に "rhi;gpu" のようなリストを渡すと ; で分かれ、
# gpu が別のプロパティ名として扱われてラベルが付かない（CI で gpu を除外できなくなる）
gtest_discover_tests(p3d_rhi_vulkan_gpu_tests PROPERTIES LABELS "gpu")
