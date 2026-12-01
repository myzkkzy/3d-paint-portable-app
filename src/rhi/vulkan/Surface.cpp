#include "rhi/vulkan/Surface.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Instance.h"

#include <format>
#include <memory>
#include <string_view>

namespace p3d::rhi::vk {

namespace {

constexpr std::string_view kLogCategory = "vulkan";

} // namespace

std::unique_ptr<Surface> Surface::create(const Instance& instance,
                                         const Device& device,
                                         const rhi::SurfaceDesc& desc)
{
    if (desc.window == nullptr) {
        throw InitError(InitErrorCode::SurfaceCreateFailed, "No native window for the surface");
    }

    // ここから先で例外が出ても、作ったものはデストラクタで破棄される
    auto surface = std::make_unique<Surface>(Key{});
    surface->m_instance = instance.handle();

#ifdef VK_USE_PLATFORM_WIN32_KHR
    VkWin32SurfaceCreateInfoKHR create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
    create_info.hinstance = static_cast<HINSTANCE>(desc.instance);
    create_info.hwnd = static_cast<HWND>(desc.window);
    const VkResult result = vkCreateWin32SurfaceKHR(instance.handle(),
                                                    &create_info,
                                                    nullptr,
                                                    &surface->m_surface);
#else
    const VkResult result = VK_ERROR_EXTENSION_NOT_PRESENT; // Windows 以外は未対応（ADR-004）
#endif
    if (result != VK_SUCCESS) {
        surface->m_surface = VK_NULL_HANDLE;
        throw InitError(InitErrorCode::SurfaceCreateFailed,
                        std::format("Failed to create the window surface (VkResult {})",
                                    static_cast<int>(result)));
    }

    // GPU の選択では Win32 の表示対応を確かめたが、実際のウィンドウでも表示できるかを確かめる
    VkBool32 supported = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(device.physicalDevice(),
                                             device.queueFamily(),
                                             surface->m_surface,
                                             &supported)
            != VK_SUCCESS
        || supported != VK_TRUE) {
        throw InitError(InitErrorCode::SurfaceCreateFailed,
                        std::format("{} cannot present to this window (queue family {})",
                                    device.gpu().name,
                                    device.queueFamily()));
    }

    device.setObjectName(VK_OBJECT_TYPE_SURFACE_KHR, surface->m_surface, "Viewport surface");
    core::log::debug(kLogCategory, "Window surface created");
    return surface;
}

Surface::~Surface()
{
    if (m_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_instance, m_surface, nullptr);
        core::log::debug(kLogCategory, "Window surface destroyed");
    }
}

} // namespace p3d::rhi::vk
