// VMA の実装をここでビルドする（Volk.cpp と同じ形）。
// Vulkan の関数は Device が vmaImportVulkanFunctionsFromVolk で渡すので、VMA 自身には読み込ませない
// （VMA_STATIC_VULKAN_FUNCTIONS=0、VMA_DYNAMIC_VULKAN_FUNCTIONS=0 を CMake でこのファイルだけに定義する）
#define VMA_IMPLEMENTATION
#include "rhi/vulkan/Vma.h"
