#include "rhi/vulkan/Device.h"

#include "core/Log.h"
#include "core/SpanAt.h"
#include "rhi/vulkan/DepthFormat.h"
#include "rhi/vulkan/GpuSelection.h"
#include "rhi/vulkan/Instance.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// device に必ず有効にする拡張
constexpr std::array<const char*, 1> kRequiredDeviceExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};

/// GPU 1 つ分の調査結果
struct PhysicalDeviceReport
{
    VkPhysicalDevice handle = VK_NULL_HANDLE;
    GpuCandidate candidate;
    GpuInfo info;
    std::uint32_t queueFamily = 0;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    /// 異方性フィルタで読む点の数の上限（対応していなければ 1）
    float maxSamplerAnisotropy = 1.0F;
};

/// GPU メモリの allocator（VMA）を作る。Vulkan の関数は volk で読み込んだものを渡す
VmaAllocator createAllocator(VkInstance instance,
                             VkPhysicalDevice physical_device,
                             VkDevice device,
                             bool memory_budget,
                             std::uint64_t memory_limit)
{
    VmaAllocatorCreateInfo create_info{};
    // GPU 側のヒープの大きさを制限する（確認用。#102）。VMA はヒープがその大きさだとみなし、budget も抑える。
    // 外部 GPU では、超えた分を CPU 側のメモリに置くことがある
    std::array<VkDeviceSize, VK_MAX_MEMORY_HEAPS> heap_limits{};
    if (memory_limit > 0) {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical_device, &properties);
        const auto heaps = std::span(properties.memoryHeaps).first(properties.memoryHeapCount);
        for (std::size_t i = 0; i < heaps.size(); ++i) {
            const VkMemoryHeap& heap = core::spanAt(heaps, i);
            const bool device_local = (heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
            heap_limits.at(i) = device_local ? std::min<VkDeviceSize>(memory_limit, heap.size)
                                             : VK_WHOLE_SIZE;
        }
        create_info.pHeapSizeLimit = heap_limits.data();
        log::info(kLogCategory,
                  "GPU memory is limited to {} bytes per heap (--gpu-memory-limit)",
                  memory_limit);
    }
    // 使える量をドライバから取る（#102、ADR-066）。無ければ VMA がヒープの大きさから見積もる
    if (memory_budget) {
        create_info.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
    }
    create_info.instance = instance;
    create_info.physicalDevice = physical_device;
    create_info.device = device;
    create_info.vulkanApiVersion = kRequiredApiVersion;

    VmaVulkanFunctions functions{};
    VkResult result = vmaImportVulkanFunctionsFromVolk(&create_info, &functions);
    VmaAllocator allocator = nullptr;
    if (result == VK_SUCCESS) {
        create_info.pVulkanFunctions = &functions;
        result = vmaCreateAllocator(&create_info, &allocator);
    }
    if (result != VK_SUCCESS) {
        throw InitError(InitErrorCode::DeviceCreateFailed,
                        std::format("Failed to create the GPU memory allocator (VkResult {})",
                                    static_cast<int>(result)));
    }
    return allocator;
}

std::vector<VkPhysicalDevice> enumeratePhysicalDevices(VkInstance instance)
{
    std::uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS) {
        return {};
    }
    std::vector<VkPhysicalDevice> devices(count);
    if (vkEnumeratePhysicalDevices(instance, &count, devices.data()) != VK_SUCCESS) {
        return {};
    }
    devices.resize(count);
    return devices;
}

bool hasDeviceExtension(VkPhysicalDevice device, std::string_view name)
{
    std::uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateDeviceExtensionProperties(device, nullptr, &count, extensions.data())
        != VK_SUCCESS) {
        return false;
    }
    extensions.resize(count);
    return std::ranges::any_of(extensions, [name](const VkExtensionProperties& extension) {
        return std::string_view(static_cast<const char*>(extension.extensionName)) == name;
    });
}

/// GPU の時計を QueryPerformanceCounter に直すための拡張（#87）。使えなければ nullptr
const char* calibratedTimestampsExtension(VkPhysicalDevice device)
{
    const char* extension = nullptr;
    PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR get_domains = nullptr;
    if (hasDeviceExtension(device, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
        extension = VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
        get_domains = vkGetPhysicalDeviceCalibrateableTimeDomainsKHR;
    } else if (hasDeviceExtension(device, VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) {
        extension = VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
        get_domains = vkGetPhysicalDeviceCalibrateableTimeDomainsEXT;
    }
    if (get_domains == nullptr) {
        return nullptr;
    }
    std::uint32_t count = 0;
    if (get_domains(device, &count, nullptr) != VK_SUCCESS) {
        return nullptr;
    }
    std::vector<VkTimeDomainKHR> domains(count);
    if (get_domains(device, &count, domains.data()) != VK_SUCCESS) {
        return nullptr;
    }
    domains.resize(count);
    const auto supports = [&domains](VkTimeDomainKHR domain) {
        return std::ranges::find(domains, domain) != domains.end();
    };
    const bool usable = supports(VK_TIME_DOMAIN_DEVICE_KHR)
                        && supports(VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR);
    return usable ? extension : nullptr;
}

bool supportsPresentation([[maybe_unused]] VkPhysicalDevice device,
                          [[maybe_unused]] std::uint32_t family)
{
#ifdef VK_USE_PLATFORM_WIN32_KHR
    return vkGetPhysicalDeviceWin32PresentationSupportKHR(device, family) == VK_TRUE;
#else
    return true; // Windows 以外は surface を作るときに確認する（現状は対象外。ADR-004）
#endif
}

/// 描画と表示の両方ができる queue family
std::optional<std::uint32_t> findQueueFamily(VkPhysicalDevice device)
{
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, families.data());

    for (std::uint32_t i = 0; i < count; ++i) {
        if ((families.at(i).queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0
            && supportsPresentation(device, i)) {
            return i;
        }
    }
    return std::nullopt;
}

/// 深度バッファに使える形式（ADR-024）
std::optional<VkFormat> findDepthFormat(VkPhysicalDevice device)
{
    return chooseDepthFormat([device](VkFormat format) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(device, format, &properties);
        return properties.optimalTilingFeatures;
    });
}

/// ペイントのレイヤーのテクスチャの形式（ADR-012、ADR-069）。どれも描き込み・混ぜ方・サンプリング・コピーに使う。
///   チャンネルごとの合成（ADR-071）は同じ形式でミップマップを縮小コピーで作るので、blit にも使う。
///   RG8 と RG16 は Vulkan の必須の機能ではないので、GPU を選ぶときに確かめる
constexpr std::array kPaintFormats{
    VK_FORMAT_R8G8_UNORM,
    VK_FORMAT_R16G16_UNORM,
    VK_FORMAT_R8G8B8A8_UNORM,
    VK_FORMAT_R8G8B8A8_SRGB,
};

/// ペイントの形式に要る機能が無いものの名前。すべてあれば空
std::string unsupportedPaintFormat(VkPhysicalDevice device)
{
    constexpr VkFormatFeatureFlags kRequired = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT
                                               | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT
                                               | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT
                                               | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT
                                               | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT
                                               | VK_FORMAT_FEATURE_TRANSFER_DST_BIT
                                               | VK_FORMAT_FEATURE_BLIT_SRC_BIT
                                               | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    for (const VkFormat format : kPaintFormats) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(device, format, &properties);
        if ((properties.optimalTilingFeatures & kRequired) != kRequired) {
            return std::format("format {} cannot be rendered to, blended and sampled",
                               static_cast<int>(format));
        }
    }
    return {};
}

/// 必須の機能を確かめる。足りないものがあれば理由（英語）を返す
std::string unsupportedReason(VkPhysicalDevice device,
                              std::uint32_t api_version,
                              const std::optional<std::uint32_t>& queue_family,
                              const std::optional<VkFormat>& depth_format)
{
    if (api_version < kRequiredApiVersion) {
        return std::format("supports only Vulkan {} ({} required)",
                           apiVersionText(api_version),
                           apiVersionText(kRequiredApiVersion));
    }

    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features.pNext = &features13;
    vkGetPhysicalDeviceFeatures2(device, &features);
    if (features13.dynamicRendering != VK_TRUE) {
        return "dynamicRendering is not supported";
    }
    if (features13.synchronization2 != VK_TRUE) {
        return "synchronization2 is not supported";
    }
    if (features.features.shaderClipDistance != VK_TRUE) {
        return "shaderClipDistance is not supported"; // 投影スタンプの範囲を絞るのに使う（ADR-050）
    }

    for (const char* extension : kRequiredDeviceExtensions) {
        if (!hasDeviceExtension(device, extension)) {
            return std::format("{} is not supported", extension);
        }
    }

    if (!queue_family) {
        return "no queue family supports both graphics and presentation";
    }
    if (!depth_format) {
        return "no depth format can be both rendered to and sampled";
    }
    return unsupportedPaintFormat(device);
}

PhysicalDeviceReport inspect(VkPhysicalDevice device, std::uint32_t index)
{
    PhysicalDeviceReport report;
    report.handle = device;

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(device, &properties);
    report.info.index = index;
    report.info.name = static_cast<const char*>(properties.deviceName);
    report.info.type = properties.deviceType;
    report.info.apiVersion = properties.apiVersion;
    report.info.maxImageDimension2D = properties.limits.maxImageDimension2D;

    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(device, &features);
    if (features.samplerAnisotropy == VK_TRUE) {
        report.maxSamplerAnisotropy = properties.limits.maxSamplerAnisotropy;
    }

    // ドライバの名前と版（Vulkan 1.2 で core）。ドライバの版の数値はベンダーごとに形式が違うため、文字列を使う
    if (properties.apiVersion >= VK_API_VERSION_1_2) {
        VkPhysicalDeviceDriverProperties driver{};
        driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
        VkPhysicalDeviceProperties2 properties2{};
        properties2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        properties2.pNext = &driver;
        vkGetPhysicalDeviceProperties2(device, &properties2);
        report.info.driverName = static_cast<const char*>(driver.driverName);
        report.info.driverInfo = static_cast<const char*>(driver.driverInfo);
        report.candidate.driverId = driver.driverID;
        report.info.driverId = driver.driverID;
    }

    const std::optional<std::uint32_t> queue_family = findQueueFamily(device);
    report.queueFamily = queue_family.value_or(0);
    const std::optional<VkFormat> depth_format = findDepthFormat(device);
    report.depthFormat = depth_format.value_or(VK_FORMAT_UNDEFINED);

    report.candidate.index = index;
    report.candidate.name = report.info.name;
    report.candidate.type = properties.deviceType;
    report.candidate.unsupportedReason = unsupportedReason(device,
                                                           properties.apiVersion,
                                                           queue_family,
                                                           depth_format);
    return report;
}

std::string describe(const GpuInfo& info)
{
    return std::format("{} ({}, Vulkan {}, driver {} {})",
                       info.name,
                       gpuTypeName(info.type),
                       apiVersionText(info.apiVersion),
                       info.driverName.empty() ? "unknown" : info.driverName,
                       info.driverInfo);
}

} // namespace

std::string_view gpuTypeName(VkPhysicalDeviceType type) noexcept
{
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return "discrete";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
        return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU:
        return "cpu";
    default:
        return "other";
    }
}

std::unique_ptr<Device> Device::create(const Instance& instance, const DeviceDesc& desc)
{
    const std::vector<VkPhysicalDevice> devices = enumeratePhysicalDevices(instance.handle());
    if (devices.empty()) {
        throw InitError(InitErrorCode::NoSuitableGpu, "No GPU with Vulkan support was found");
    }

    std::vector<PhysicalDeviceReport> reports;
    std::vector<GpuCandidate> candidates;
    reports.reserve(devices.size());
    candidates.reserve(devices.size());
    for (std::uint32_t i = 0; i < devices.size(); ++i) {
        PhysicalDeviceReport report = inspect(devices.at(i), i);
        if (report.candidate.suitable()) {
            log::info(kLogCategory, "GPU {}: {}", i, describe(report.info));
        } else {
            log::info(kLogCategory,
                      "GPU {}: {} - unsupported: {}",
                      i,
                      describe(report.info),
                      report.candidate.unsupportedReason);
        }
        candidates.push_back(report.candidate);
        reports.push_back(std::move(report));
    }

    const std::optional<std::size_t> chosen = chooseGpu(candidates, desc.gpuIndex);
    if (!chosen) {
        std::string reasons;
        for (const GpuCandidate& candidate : candidates) {
            reasons += std::format("\n- {}: {}", candidate.name, candidate.unsupportedReason);
        }
        throw InitError(
            InitErrorCode::NoSuitableGpu,
            std::format("No GPU supports the required features (Vulkan {}, dynamic rendering, "
                        "synchronization2, shader clip distance, swapchain):{}",
                        apiVersionText(kRequiredApiVersion),
                        reasons));
    }
    const PhysicalDeviceReport& report = reports.at(*chosen);
    if (desc.gpuIndex && *desc.gpuIndex != report.info.index) {
        log::warning(kLogCategory,
                     "GPU {} cannot be used; using GPU {} instead",
                     *desc.gpuIndex,
                     report.info.index);
    }

    const float queue_priority = 1.0F;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = report.queueFamily;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &queue_priority;

    VkPhysicalDeviceVulkan13Features features13{};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceFeatures features{};
    features.shaderClipDistance = VK_TRUE;
    // 必須ではない。無ければ異方性フィルタを使わずに描く（ADR-052）
    features.samplerAnisotropy = report.maxSamplerAnisotropy > 1.0F ? VK_TRUE : VK_FALSE;

    std::vector<const char*> extensions(kRequiredDeviceExtensions.begin(),
                                        kRequiredDeviceExtensions.end());
    const char* const timing_extension = desc.frameTiming
                                             ? calibratedTimestampsExtension(report.handle)
                                             : nullptr;
    // GPU メモリの使える量（#102、ADR-066）。無くても動く
    const bool memory_budget = hasDeviceExtension(report.handle,
                                                  VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (memory_budget) {
        extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    } else {
        log::warning(kLogCategory,
                     "{} is not supported; the GPU memory budget is estimated",
                     VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }
    if (timing_extension != nullptr) {
        extensions.push_back(timing_extension);
    } else if (desc.frameTiming) {
        log::warning(kLogCategory,
                     "Frame timing is not available: GPU timestamps cannot be calibrated");
    }

    VkDeviceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    create_info.pNext = &features13;
    create_info.pEnabledFeatures = &features;
    create_info.queueCreateInfoCount = 1;
    create_info.pQueueCreateInfos = &queue_info;
    create_info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    create_info.ppEnabledExtensionNames = extensions.data();

    // ここから先で例外が出ても、作ったものはデストラクタで破棄される
    auto device = std::make_unique<Device>(Key{});
    device->m_physicalDevice = report.handle;
    device->m_queueFamily = report.queueFamily;
    device->m_depthFormat = report.depthFormat;
    device->m_gpu = report.info;
    device->m_debugUtils = instance.validationEnabled();
    device->m_frameTiming = timing_extension != nullptr;
    device->m_maxSamplerAnisotropy = report.maxSamplerAnisotropy;
    device->m_memoryBudget = memory_budget;

    const VkResult result = vkCreateDevice(report.handle, &create_info, nullptr, &device->m_device);
    if (result != VK_SUCCESS) {
        device->m_device = VK_NULL_HANDLE;
        throw InitError(InitErrorCode::DeviceCreateFailed,
                        std::format("vkCreateDevice failed for {} (VkResult {})",
                                    report.info.name,
                                    static_cast<int>(result)));
    }
    // device の関数をこの device 専用の入口で読み込む（ローダーの振り分けを省く）。device は 1 つだけ作る
    volkLoadDevice(device->m_device);
    vkGetDeviceQueue(device->m_device, report.queueFamily, 0, &device->m_queue);
    device->m_allocator = createAllocator(instance.handle(),
                                          report.handle,
                                          device->m_device,
                                          memory_budget,
                                          desc.memoryLimitBytes);

    device->setObjectName(VK_OBJECT_TYPE_INSTANCE, instance.handle(), "Instance");
    device->setObjectName(VK_OBJECT_TYPE_PHYSICAL_DEVICE, report.handle, report.info.name);
    device->setObjectName(VK_OBJECT_TYPE_DEVICE, device->m_device, "Device");
    device->setObjectName(VK_OBJECT_TYPE_QUEUE, device->m_queue, "Graphics/present queue");

    log::info(kLogCategory,
              "Using GPU {}: {} (queue family {}, depth VkFormat {})",
              report.info.index,
              report.info.name,
              report.queueFamily,
              static_cast<int>(report.depthFormat));
    return device;
}

Device::~Device()
{
    if (m_device != VK_NULL_HANDLE) {
        // GPU の処理が残っていると破棄できないので、完了を待つ
        vkDeviceWaitIdle(m_device);
        destroyResources(); // VMA で確保したものがあるので allocator より先に
        if (m_allocator != nullptr) {
            vmaDestroyAllocator(m_allocator); // device より先に破棄する
        }
        vkDestroyDevice(m_device, nullptr);
    }
}

void Device::setObjectName(VkObjectType type, std::uint64_t handle, std::string_view name) const
{
    if (!m_debugUtils || vkSetDebugUtilsObjectNameEXT == nullptr || m_device == VK_NULL_HANDLE) {
        return;
    }
    // Mesa の lavapipe（CI の描画テストで使う。#68）は、VkSurfaceKHR の名前を付けるとクラッシュする
    // （デバイスのオブジェクトとして扱うため）。surface は 1 つしかないので名前が無くても困らない
    if (type == VK_OBJECT_TYPE_SURFACE_KHR && m_gpu.driverId == VK_DRIVER_ID_MESA_LLVMPIPE) {
        return;
    }
    const std::string terminated(name); // Vulkan には null 終端の文字列を渡す
    VkDebugUtilsObjectNameInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    info.objectType = type;
    info.objectHandle = handle;
    info.pObjectName = terminated.c_str();
    vkSetDebugUtilsObjectNameEXT(m_device, &info);
}

} // namespace ppa3d::rhi::vk
