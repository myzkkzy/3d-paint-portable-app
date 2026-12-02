#pragma once

// Vulkan の instance（#20）
//   volk でローダー（vulkan-1.dll）を実行時に読み込み、Vulkan 1.3 の instance を作る。
//   Debug ビルドでは Validation Layer と VK_EXT_debug_utils を有効にし、
//   メッセージを core のログ（分類 "vulkan"）に出す。

#include "rhi/vulkan/InitError.h"

#include <volk.h>

#include <cstdint>
#include <memory>
#include <string>

namespace ppa3d::rhi::vk {

/// 要求する Vulkan のバージョン
inline constexpr std::uint32_t kRequiredApiVersion = VK_API_VERSION_1_3;

#ifdef NDEBUG
inline constexpr bool kValidationByDefault = false;
#else
inline constexpr bool kValidationByDefault = true;
#endif

struct InstanceDesc
{
    /// VkApplicationInfo に渡す名前（ドライバやツールの表示用）
    std::string applicationName;
    /// VK_MAKE_API_VERSION(0, major, minor, patch) の形
    std::uint32_t applicationVersion = 0;

    /// Validation Layer と debug utils を有効にする。
    /// Validation Layer が入っていない環境では、警告を出して無効のまま続ける
    bool enableValidation = kValidationByDefault;
};

/// VkInstance と debug utils messenger を持つ（RAII）。
/// 破棄の順序：messenger → instance。
/// volk の関数ポインタはプロセスで 1 組なので、同時に作るのは 1 つだけにする
class Instance
{
    /// create() の中でだけ作れるようにするための鍵（make_unique から呼べる公開コンストラクタ用）
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// 失敗したら InitError を投げる
    [[nodiscard]] static std::unique_ptr<Instance> create(const InstanceDesc& desc);

    explicit Instance(Key /*key*/) {}
    ~Instance();

    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    Instance(Instance&&) = delete;
    Instance& operator=(Instance&&) = delete;

    [[nodiscard]] VkInstance handle() const noexcept { return m_instance; }

    /// ローダーが対応している Vulkan のバージョン（vkEnumerateInstanceVersion）
    [[nodiscard]] std::uint32_t loaderVersion() const noexcept { return m_loaderVersion; }

    /// Validation Layer と debug utils が有効か
    [[nodiscard]] bool validationEnabled() const noexcept { return m_validationEnabled; }

private:
    VkInstance m_instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
    std::uint32_t m_loaderVersion = 0;
    bool m_validationEnabled = false;
};

/// VK_MAKE_API_VERSION の形の値を "1.3.0" のような文字列にする
[[nodiscard]] std::string apiVersionText(std::uint32_t version);

} // namespace ppa3d::rhi::vk
