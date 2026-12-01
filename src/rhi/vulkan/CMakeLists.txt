# rhi/vulkan: Vulkan 1.3 バックエンド（ADR-001。Qt は使わない）
#   関数は volk 経由で読み込む。VK_NO_PROTOTYPES を使う側にも伝え、vulkan-1.lib はリンクしない
add_library(p3d_rhi_vulkan STATIC
    Instance.h
    Instance.cpp
)
add_library(p3d::rhi_vulkan ALIAS p3d_rhi_vulkan)

target_include_directories(p3d_rhi_vulkan PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(p3d_rhi_vulkan PUBLIC VK_NO_PROTOTYPES)
target_link_libraries(p3d_rhi_vulkan
    PUBLIC p3d::core volk::volk
    PRIVATE p3d_compile_options)
