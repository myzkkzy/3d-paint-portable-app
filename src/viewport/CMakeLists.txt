# viewport: Vulkan の描画先になるネイティブウィンドウ（#23。architecture.md 3 章）
#   Vulkan のヘッダは使わない。ppa3d::rhi（抽象）だけにリンクし、ppa3d::rhi_vulkan にはリンクしないので、
#   volk.h などを読み込もうとするとビルドエラーになる
add_library(ppa3d_viewport STATIC
    ViewportWidget.h
    ViewportWidget.cpp
)
add_library(ppa3d::viewport ALIAS ppa3d_viewport)

target_include_directories(ppa3d_viewport PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ppa3d_viewport
    PUBLIC ppa3d::rhi Qt6::Widgets
    PRIVATE ppa3d_compile_options)
