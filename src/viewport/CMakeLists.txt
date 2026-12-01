# viewport: Vulkan の描画先になるネイティブウィンドウ（#23。architecture.md 3 章）
#   Vulkan のヘッダは使わない。p3d::rhi（抽象）だけにリンクし、p3d::rhi_vulkan にはリンクしないので、
#   volk.h などを読み込もうとするとビルドエラーになる
add_library(p3d_viewport STATIC
    ViewportWidget.h
    ViewportWidget.cpp
)
add_library(p3d::viewport ALIAS p3d_viewport)

target_include_directories(p3d_viewport PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(p3d_viewport
    PUBLIC p3d::rhi Qt6::Widgets
    PRIVATE p3d_compile_options)
