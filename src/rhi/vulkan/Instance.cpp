#include "rhi/vulkan/Instance.h"

#include "core/Log.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";
constexpr const char* kValidationLayerName = "VK_LAYER_KHRONOS_validation";
constexpr const char* kEngineName = "ppa3d";

std::vector<VkLayerProperties> availableLayers()
{
    std::uint32_t count = 0;
    if (vkEnumerateInstanceLayerProperties(&count, nullptr) != VK_SUCCESS) {
        return {};
    }
    std::vector<VkLayerProperties> layers(count);
    if (vkEnumerateInstanceLayerProperties(&count, layers.data()) != VK_SUCCESS) {
        return {};
    }
    layers.resize(count);
    return layers;
}

/// layer_name が nullptr ならローダーと暗黙のレイヤーが提供する拡張
std::vector<VkExtensionProperties> availableExtensions(const char* layer_name)
{
    std::uint32_t count = 0;
    if (vkEnumerateInstanceExtensionProperties(layer_name, &count, nullptr) != VK_SUCCESS) {
        return {};
    }
    std::vector<VkExtensionProperties> extensions(count);
    if (vkEnumerateInstanceExtensionProperties(layer_name, &count, extensions.data())
        != VK_SUCCESS) {
        return {};
    }
    extensions.resize(count);
    return extensions;
}

bool hasLayer(const std::vector<VkLayerProperties>& layers, std::string_view name)
{
    return std::ranges::any_of(layers, [name](const VkLayerProperties& layer) {
        return std::string_view(static_cast<const char*>(layer.layerName)) == name;
    });
}

bool hasExtension(const std::vector<VkExtensionProperties>& extensions, std::string_view name)
{
    return std::ranges::any_of(extensions, [name](const VkExtensionProperties& extension) {
        return std::string_view(static_cast<const char*>(extension.extensionName)) == name;
    });
}

core::LogLevel toLogLevel(VkDebugUtilsMessageSeverityFlagBitsEXT severity) noexcept
{
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0) {
        return core::LogLevel::Error;
    }
    if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) != 0) {
        return core::LogLevel::Warning;
    }
    // INFO はローダーの探索経過などで 1 回の起動に 100 行を超えるため、Trace にする
    //   （Debug ビルドの既定では出さない。必要なときだけ LogConfig::level を Trace にする）
    return core::LogLevel::Trace;
}

std::string_view typeText(VkDebugUtilsMessageTypeFlagsEXT type) noexcept
{
    if ((type & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) != 0) {
        return "validation";
    }
    if ((type & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) != 0) {
        return "performance";
    }
    return "general";
}

/// Validation Layer などからのメッセージをログに出す。
/// Vulkan（C の API）の中から呼ばれるので、例外を外に出さない
VKAPI_ATTR VkBool32 VKAPI_CALL debugMessageCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                    VkDebugUtilsMessageTypeFlagsEXT type,
                                                    const VkDebugUtilsMessengerCallbackDataEXT* data,
                                                    void* /*user_data*/)
{
    try {
        const core::LogLevel level = toLogLevel(severity);
        if (data != nullptr && core::shouldLog(level)) {
            const std::string_view message_id = data->pMessageIdName != nullptr
                                                    ? data->pMessageIdName
                                                    : "-";
            const std::string_view message = data->pMessage != nullptr ? data->pMessage : "";
            log::write(level, kLogCategory, "[{}] {}: {}", typeText(type), message_id, message);
        }
    } catch (...) { // NOLINT(bugprone-empty-catch): ログに出せなくても描画は続ける
    }
    // VK_FALSE：呼び出し元の Vulkan の関数を中断しない
    return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT messengerCreateInfo() noexcept
{
    VkDebugUtilsMessengerCreateInfoEXT info{};
    info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    info.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT
                           | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                           | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    info.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                       | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                       | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    info.pfnUserCallback = debugMessageCallback;
    return info;
}

/// Validation Layer と debug utils が使えるか。使えなければ理由をログに出して false
bool validationAvailable()
{
    if (!hasLayer(availableLayers(), kValidationLayerName)) {
        log::warning(kLogCategory,
                     "{} is not installed; continuing without validation",
                     kValidationLayerName);
        return false;
    }
    if (!hasExtension(availableExtensions(nullptr), VK_EXT_DEBUG_UTILS_EXTENSION_NAME)
        && !hasExtension(availableExtensions(kValidationLayerName),
                         VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
        log::warning(kLogCategory,
                     "{} is not available; continuing without validation",
                     VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        return false;
    }
    return true;
}

} // namespace

std::string apiVersionText(std::uint32_t version)
{
    return std::format("{}.{}.{}",
                       VK_API_VERSION_MAJOR(version),
                       VK_API_VERSION_MINOR(version),
                       VK_API_VERSION_PATCH(version));
}

std::unique_ptr<Instance> Instance::create(const InstanceDesc& desc)
{
    // ローダーを読み込む（vulkan-1.dll。配布物には入れず、ドライバが入れたものを使う）
    if (volkInitialize() != VK_SUCCESS) {
        throw InitError(InitErrorCode::LoaderNotFound, "Vulkan loader (vulkan-1.dll) not found");
    }

    const std::uint32_t loader_version = volkGetInstanceVersion();
    log::info(kLogCategory, "Loader supports Vulkan {}", apiVersionText(loader_version));
    if (loader_version < kRequiredApiVersion) {
        throw InitError(InitErrorCode::ApiVersionTooOld,
                        std::format("Vulkan {} is required but the loader supports only {}",
                                    apiVersionText(kRequiredApiVersion),
                                    apiVersionText(loader_version)));
    }

    const bool validation = desc.enableValidation && validationAvailable();

    std::vector<const char*> layers;
    // 画面への表示（surface）に使う拡張。Win32 の表示対応の確認（GPU の選択）にも使う
    std::vector<const char*> extensions{VK_KHR_SURFACE_EXTENSION_NAME};
#ifdef VK_USE_PLATFORM_WIN32_KHR
    extensions.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
#endif
    if (validation) {
        layers.push_back(kValidationLayerName);
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = desc.applicationName.c_str();
    app_info.applicationVersion = desc.applicationVersion;
    app_info.pEngineName = kEngineName;
    app_info.engineVersion = desc.applicationVersion;
    app_info.apiVersion = kRequiredApiVersion;

    // instance の作成・破棄の間のメッセージも受け取るため、pNext にも messenger の設定を渡す
    const VkDebugUtilsMessengerCreateInfoEXT messenger_info = messengerCreateInfo();

    VkInstanceCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    create_info.pNext = validation ? &messenger_info : nullptr;
    create_info.pApplicationInfo = &app_info;
    create_info.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    create_info.ppEnabledLayerNames = layers.data();
    create_info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    create_info.ppEnabledExtensionNames = extensions.data();

    // ここから先で例外が出ても、作ったものはデストラクタで破棄される
    auto instance = std::make_unique<Instance>(Key{});
    instance->m_loaderVersion = loader_version;

    const VkResult result = vkCreateInstance(&create_info, nullptr, &instance->m_instance);
    if (result != VK_SUCCESS) {
        instance->m_instance = VK_NULL_HANDLE;
        throw InitError(InitErrorCode::CreateFailed,
                        std::format("vkCreateInstance failed (VkResult {})",
                                    static_cast<int>(result)));
    }
    volkLoadInstanceOnly(instance->m_instance);

    if (validation) {
        if (vkCreateDebugUtilsMessengerEXT(instance->m_instance,
                                           &messenger_info,
                                           nullptr,
                                           &instance->m_messenger)
            == VK_SUCCESS) {
            instance->m_validationEnabled = true;
        } else {
            instance->m_messenger = VK_NULL_HANDLE;
            log::warning(kLogCategory, "Failed to create the debug utils messenger");
        }
    }

    log::info(kLogCategory,
              "Instance created (API {}, validation {})",
              apiVersionText(kRequiredApiVersion),
              instance->m_validationEnabled ? "on" : "off");
    return instance;
}

Instance::~Instance()
{
    // 作成と逆の順序で破棄する：messenger → instance
    if (m_messenger != VK_NULL_HANDLE) {
        vkDestroyDebugUtilsMessengerEXT(m_instance, m_messenger, nullptr);
    }
    if (m_instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_instance, nullptr);
    }
}

} // namespace ppa3d::rhi::vk
