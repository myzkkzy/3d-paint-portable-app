#include "rhi/vulkan/ShaderModule.h"

#include "core/Log.h"
#include "core/PathText.h"
#include "rhi/InitError.h"
#include "rhi/vulkan/Device.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <fstream>
#include <ios>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

/// SPIR-V の先頭の語
constexpr std::uint32_t kSpirvMagic = 0x07230203U;

[[noreturn]] void fail(const std::filesystem::path& path, std::string_view reason)
{
    throw InitError(InitErrorCode::ShaderLoadFailed,
                    std::format("Failed to load shader {}: {}", core::toUtf8(path), reason));
}

/// .spv を 32bit の語の並びとして読む
std::vector<std::uint32_t> readSpirv(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        fail(path, "cannot open the file");
    }
    const std::streamoff size = file.tellg();
    if (size <= 0 || size % static_cast<std::streamoff>(sizeof(std::uint32_t)) != 0) {
        fail(path, std::format("{} bytes is not SPIR-V", static_cast<long long>(size)));
    }
    std::vector<std::uint32_t> words(static_cast<std::size_t>(size) / sizeof(std::uint32_t));
    file.seekg(0);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) バイト列として読み込む
    if (!file.read(reinterpret_cast<char*>(words.data()), size)) {
        fail(path, "cannot read the file");
    }
    if (words.front() != kSpirvMagic) {
        fail(path, "the file does not start with the SPIR-V magic number");
    }
    return words;
}

} // namespace

ShaderModule ShaderModule::load(const Device& device, const std::filesystem::path& path)
{
    const std::vector<std::uint32_t> code = readSpirv(path);
    std::optional<ShaderModule> shader = create(device, code, core::toUtf8(path.filename()));
    if (!shader) {
        fail(path, "vkCreateShaderModule failed");
    }
    return std::move(*shader);
}

std::optional<ShaderModule> ShaderModule::create(const Device& device,
                                                 std::span<const std::uint32_t> code,
                                                 std::string_view name)
{
    if (code.empty() || code.front() != kSpirvMagic) {
        log::error(kLogCategory, "Cannot create shader {}: the code is not SPIR-V", name);
        return std::nullopt;
    }
    VkShaderModuleCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create_info.codeSize = code.size_bytes();
    create_info.pCode = code.data();

    ShaderModule shader;
    shader.m_device = device.handle();
    const VkResult result = vkCreateShaderModule(device.handle(),
                                                 &create_info,
                                                 nullptr,
                                                 &shader.m_module);
    if (result != VK_SUCCESS) {
        shader.m_module = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateShaderModule failed for {} (VkResult {})",
                   name,
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_SHADER_MODULE, shader.m_module, name);
    return shader;
}

ShaderModule::~ShaderModule()
{
    reset();
}

ShaderModule::ShaderModule(ShaderModule&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_module(std::exchange(other.m_module, VK_NULL_HANDLE))
{}

ShaderModule& ShaderModule::operator=(ShaderModule&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_module = std::exchange(other.m_module, VK_NULL_HANDLE);
    }
    return *this;
}

void ShaderModule::reset() noexcept
{
    if (m_module != VK_NULL_HANDLE) {
        vkDestroyShaderModule(m_device, m_module, nullptr);
        m_module = VK_NULL_HANDLE;
    }
}

} // namespace ppa3d::rhi::vk
