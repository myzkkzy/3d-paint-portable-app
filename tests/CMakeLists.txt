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

# rhi/vulkan：実際の Vulkan ローダーとドライバが必要なので gpu ラベル
add_executable(p3d_rhi_vulkan_tests
    rhi/VulkanInstanceTest.cpp
)
target_link_libraries(p3d_rhi_vulkan_tests PRIVATE
    p3d::rhi_vulkan
    GTest::gtest_main
    p3d_compile_options)
gtest_discover_tests(p3d_rhi_vulkan_tests PROPERTIES LABELS "rhi;gpu")
