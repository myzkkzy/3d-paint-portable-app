# rhi/vulkan: Vulkan 1.3 バックエンド（ADR-001。Qt は使わない）
#   関数は volk 経由で読み込む。VK_NO_PROTOTYPES を使う側にも伝え、vulkan-1.lib はリンクしない
#
#   volk はヘッダだけを使い、実装（VOLK_IMPLEMENTATION）は Volk.cpp でビルドする（#21）。
#   vcpkg の volk の静的ライブラリは VK_USE_PLATFORM_WIN32_KHR なしでビルドされていて、
#   Win32 の表示対応の確認や surface の作成に使う関数を読み込めないため。
#   VK_USE_PLATFORM_WIN32_KHR は windows.h を読み込むので、このライブラリの中だけ（PRIVATE）で定義する
add_library(p3d_rhi_vulkan STATIC
    Device.h
    Device.cpp
    GpuSelection.h
    GpuSelection.cpp
    InitError.h
    Instance.h
    Instance.cpp
    Surface.h
    Surface.cpp
    SwapchainConfig.h
    SwapchainConfig.cpp
    Volk.cpp
)
add_library(p3d::rhi_vulkan ALIAS p3d_rhi_vulkan)

target_include_directories(p3d_rhi_vulkan PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(p3d_rhi_vulkan PUBLIC VK_NO_PROTOTYPES)
if(WIN32)
    target_compile_definitions(p3d_rhi_vulkan PRIVATE VK_USE_PLATFORM_WIN32_KHR)
endif()
target_link_libraries(p3d_rhi_vulkan
    PUBLIC p3d::rhi volk::volk_headers
    PRIVATE p3d_compile_options)
