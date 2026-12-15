# rhi/vulkan: Vulkan 1.3 バックエンド（ADR-001。Qt は使わない）
#   関数は volk 経由で読み込む。VK_NO_PROTOTYPES を使う側にも伝え、vulkan-1.lib はリンクしない
#
#   volk はヘッダだけを使い、実装（VOLK_IMPLEMENTATION）は Volk.cpp でビルドする（#21）。
#   vcpkg の volk の静的ライブラリは VK_USE_PLATFORM_WIN32_KHR なしでビルドされていて、
#   Win32 の表示対応の確認や surface の作成に使う関数を読み込めないため。
#   VK_USE_PLATFORM_WIN32_KHR は windows.h を読み込むので、このライブラリの中だけ（PRIVATE）で定義する
add_library(
    ppa3d_rhi_vulkan
    STATIC
        BindGroup.h
        BindGroup.cpp
        Buffer.h
        Buffer.cpp
        CommandList.h
        CommandList.cpp
        Convert.h
        Convert.cpp
        DepthBuffer.h
        DepthBuffer.cpp
        DepthFormat.h
        DepthFormat.cpp
        Device.h
        Device.cpp
        DeviceResources.cpp
        FrameTimer.h
        FrameTimer.cpp
        GpuSelection.h
        GpuSelection.cpp
        GraphicsPipeline.h
        GraphicsPipeline.cpp
        Instance.h
        Instance.cpp
        Sampler.h
        Sampler.cpp
        ShaderModule.h
        ShaderModule.cpp
        Surface.h
        Surface.cpp
        SwapchainConfig.h
        SwapchainConfig.cpp
        Texture.h
        Texture.cpp
        TextureReadback.h
        TextureReadback.cpp
        Uploader.h
        Uploader.cpp
        Vma.h
        Vma.cpp
        Volk.cpp
)
add_library(ppa3d::rhi_vulkan ALIAS ppa3d_rhi_vulkan)

target_include_directories(ppa3d_rhi_vulkan PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(ppa3d_rhi_vulkan PUBLIC VK_NO_PROTOTYPES)
if(WIN32)
    target_compile_definitions(ppa3d_rhi_vulkan PRIVATE VK_USE_PLATFORM_WIN32_KHR)
endif()
target_link_libraries(
    ppa3d_rhi_vulkan
    PUBLIC ppa3d::rhi volk::volk_headers GPUOpen::VulkanMemoryAllocator
    PRIVATE ppa3d_compile_options
)

# GPU メモリは VMA で確保する（#28）。実装は Vma.cpp でビルドする。
#   Vulkan の関数は Device が volk から渡す（vmaImportVulkanFunctionsFromVolk）ので、
#   VMA 自身には読み込ませない
set_source_files_properties(
    Vma.cpp
    PROPERTIES COMPILE_DEFINITIONS "VMA_STATIC_VULKAN_FUNCTIONS=0;VMA_DYNAMIC_VULKAN_FUNCTIONS=0"
)
