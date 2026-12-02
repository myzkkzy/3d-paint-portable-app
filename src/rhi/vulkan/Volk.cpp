// volk の実装（関数ポインタの定義と読み込み処理）をここでビルドする。
// VK_USE_PLATFORM_WIN32_KHR は CMake で ppa3d_rhi_vulkan の中だけに定義する（CMakeLists.txt 参照）
#define VOLK_IMPLEMENTATION
#include <volk.h>
