#include "render/ShaderLoading.h"

#include "core/PathText.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"

#include <filesystem>
#include <string>

namespace ppa3d::render {

rhi::ShaderHandle loadShaderOrThrow(rhi::Device& device, const std::filesystem::path& path)
{
    const rhi::ShaderHandle shader = device.loadShader(path);
    if (!shader.valid()) {
        // 詳しい理由は Device がログに出している
        throw rhi::InitError(rhi::InitErrorCode::ShaderLoadFailed,
                             "Failed to load shader " + core::toUtf8(path));
    }
    return shader;
}

} // namespace ppa3d::render
