# rhi: 描画 API の抽象（ADR-001）。Qt と Vulkan のヘッダは使わない
#   RHI は先に作り込まない。まず vulkan/ に Vulkan で直接書き、共通部分が見えたらここへ切り出す。
#   今はヘッダだけ（Vulkan のヘッダを見られない viewport が使う型）なので INTERFACE ライブラリ
add_library(ppa3d_rhi INTERFACE)
add_library(ppa3d::rhi ALIAS ppa3d_rhi)
target_include_directories(ppa3d_rhi INTERFACE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ppa3d_rhi INTERFACE ppa3d::core)

add_subdirectory(vulkan)
