# rhi: 描画 API の抽象（ADR-001）
#   RHI は先に作り込まない。まず vulkan/ に Vulkan で直接書き、共通部分が見えたらここへ切り出す
add_subdirectory(vulkan)
