#pragma once

// ウィンドウの Vulkan surface（#23）

#include "rhi/Surface.h"
#include "rhi/vulkan/InitError.h"

#include <volk.h>

#include <memory>

namespace p3d::rhi::vk {

class Device;
class Instance;

/// VkSurfaceKHR を持つ（RAII）。Instance より先に破棄し、作ったウィンドウより先に破棄すること
class Surface final : public rhi::Surface
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// ウィンドウ（desc）の surface を作り、device の queue で表示できることを確かめる。
    /// 失敗したら InitError（SurfaceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<Surface> create(const Instance& instance,
                                                         const Device& device,
                                                         const rhi::SurfaceDesc& desc);

    explicit Surface(Key /*key*/) {}
    ~Surface() override;

    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    Surface(Surface&&) = delete;
    Surface& operator=(Surface&&) = delete;

    [[nodiscard]] VkSurfaceKHR handle() const noexcept { return m_surface; }

private:
    VkInstance m_instance = VK_NULL_HANDLE;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
};

} // namespace p3d::rhi::vk
