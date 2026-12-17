#include "render/EnvironmentLighting.h"

#include "core/Lighting.h"
#include "core/Log.h"
#include "render/ShaderLoading.h"
#include "rhi/CommandList.h"
#include "rhi/Device.h"
#include "rhi/InitError.h"
#include "rhi/Types.h"

#include <glm/gtc/packing.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ppa3d::render {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "render";

/// 鏡面反射の環境の 1 画素で選ぶ向きの数（元の HDRI のミップマップで、少ない数でも粒が出にくい）
constexpr std::uint32_t kPrefilterSamples = 128;
/// BRDF の表の 1 画素で選ぶ向きの数
constexpr std::uint32_t kBrdfSamples = 256;
/// 拡散反射の前計算で読む、元の HDRI の縮小した段の幅の上限（高さはその半分）
constexpr std::uint32_t kIrradianceColumns = 64;
/// 半精度の浮動小数点で表せる最大
constexpr float kMaxHalf = 65504.0F;
/// RGBA の成分の数
constexpr std::size_t kRgbaComponents = 4;

/// 前計算のシェーダーの push constant（どれも vec4 1 つ。値の意味はシェーダーごと）
struct PrecomputeConstants
{
    glm::vec4 values{0.0F};
};

constexpr std::array kPushConstantRanges{
    rhi::PushConstantRange{.stages = rhi::ShaderStage::Fragment,
                           .offset = 0,
                           .size = sizeof(PrecomputeConstants)},
};

/// 前計算の set 0：binding 0 に元の HDRI
constexpr std::array kSourceLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

/// メッシュの set 2：鏡面反射の環境・拡散反射の環境・BRDF の表
constexpr std::array kMeshLayoutEntries{
    rhi::BindGroupLayoutEntry{.binding = 0,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
    rhi::BindGroupLayoutEntry{.binding = 1,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
    rhi::BindGroupLayoutEntry{.binding = 2,
                              .type = rhi::BindingType::SampledTexture,
                              .stages = rhi::ShaderStage::Fragment},
};

[[noreturn]] void throwResourceError(std::string_view what)
{
    throw rhi::InitError(rhi::InitErrorCode::ResourceCreateFailed,
                         std::format("Failed to create {} for the environment lighting", what));
}

/// 半精度にする値（負・NaN は 0、大きすぎる値は半精度の最大にする）
float toHalfRange(float value) noexcept
{
    if (!(value > 0.0F)) {
        return 0.0F;
    }
    return std::min(value, kMaxHalf);
}

/// image の画素を RGBA16F のバイト列にする（A は 1）
std::vector<std::byte> toHalfRgba(const core::EnvironmentImage& image)
{
    std::vector<std::uint16_t> halves;
    halves.reserve(image.pixels.size() * kRgbaComponents);
    const std::uint16_t one = glm::packHalf1x16(1.0F);
    for (const glm::vec3& pixel : image.pixels) {
        halves.push_back(glm::packHalf1x16(toHalfRange(pixel.r)));
        halves.push_back(glm::packHalf1x16(toHalfRange(pixel.g)));
        halves.push_back(glm::packHalf1x16(toHalfRange(pixel.b)));
        halves.push_back(one);
    }
    const std::span<const std::byte> bytes = std::as_bytes(std::span(halves));
    return {bytes.begin(), bytes.end()};
}

/// 縮小した段 level の大きさ（1 より小さくしない）
std::uint32_t levelSize(std::uint32_t size, std::uint32_t level) noexcept
{
    return std::max(size >> level, 1U);
}

/// image を使えるか（大きさが GPU の最大を超えない）
bool fitsDevice(const core::EnvironmentImage& image, const rhi::Device& device) noexcept
{
    const std::uint32_t max_size = device.maxTextureDimension();
    return core::isValid(image) && image.width <= max_size && image.height <= max_size;
}

} // namespace

std::unique_ptr<EnvironmentLighting> EnvironmentLighting::create(
    rhi::Device& device,
    const std::filesystem::path& shader_dir,
    const core::EnvironmentImage& image)
{
    auto lighting = std::make_unique<EnvironmentLighting>(Key{}, device);
    lighting->loadShaders(shader_dir);
    bool uploaded = false;
    if (fitsDevice(image, device)) {
        uploaded = lighting->uploadSource(image);
    } else {
        log::warning(kLogCategory,
                     "The environment image is empty or too large ({}x{}); using uniform light",
                     image.width,
                     image.height);
    }
    if (!uploaded) {
        const core::EnvironmentImage uniform = core::makeUniformEnvironment(
            glm::vec3(core::kFallbackEnvironmentRadiance));
        if (!lighting->uploadSource(uniform)) {
            throwResourceError("the environment texture");
        }
    }
    lighting->createTargets();
    lighting->createBindings();
    lighting->createPipelines();
    return lighting;
}

EnvironmentLighting::~EnvironmentLighting()
{
    // 使う側から順に壊す：pipeline → BindGroup → layout → サンプラー → テクスチャ → シェーダー
    m_device->destroyPipeline(m_brdfPipeline);
    m_device->destroyPipeline(m_irradiancePipeline);
    m_device->destroyPipeline(m_prefilterPipeline);
    m_device->destroyBindGroup(m_group);
    m_device->destroyBindGroup(m_sourceGroup);
    m_device->destroyBindGroupLayout(m_layout);
    m_device->destroyBindGroupLayout(m_sourceLayout);
    m_device->destroySampler(m_tableSampler);
    m_device->destroySampler(m_environmentSampler);
    m_device->destroyTexture(m_brdfTable);
    m_device->destroyTexture(m_diffuse);
    m_device->destroyTexture(m_specular);
    m_device->destroyTexture(m_source);
    m_device->destroyShader(m_brdfShader);
    m_device->destroyShader(m_irradianceShader);
    m_device->destroyShader(m_prefilterShader);
    m_device->destroyShader(m_vertexShader);
}

void EnvironmentLighting::loadShaders(const std::filesystem::path& shader_dir)
{
    // 全体を 1 枚の三角形で覆う頂点シェーダーは、レイヤーの合成と同じもの
    m_vertexShader = loadShaderOrThrow(*m_device, shader_dir / "composite.vert.spv");
    m_prefilterShader = loadShaderOrThrow(*m_device, shader_dir / "env_prefilter.frag.spv");
    m_irradianceShader = loadShaderOrThrow(*m_device, shader_dir / "env_irradiance.frag.spv");
    m_brdfShader = loadShaderOrThrow(*m_device, shader_dir / "brdf_lut.frag.spv");
}

bool EnvironmentLighting::uploadSource(const core::EnvironmentImage& image)
{
    const rhi::TextureHandle texture = m_device->createTexture(
        rhi::TextureDesc{.width = image.width,
                         .height = image.height,
                         .format = rhi::Format::R16G16B16A16Float,
                         .usage = rhi::TextureUsage::Sampled,
                         .mipLevels = rhi::mipLevelCount(image.width, image.height),
                         .name = "Environment source texture"});
    if (!texture.valid()) {
        return false; // 理由はログに出ている
    }
    if (!m_device->uploadTexture(texture, toHalfRgba(image))) {
        m_device->destroyTexture(texture);
        return false;
    }
    m_source = texture;
    m_sourceWidth = image.width;
    m_sourceHeight = image.height;
    m_sourceLevels = rhi::mipLevelCount(image.width, image.height);
    return true;
}

void EnvironmentLighting::createTargets()
{
    const rhi::TextureUsage usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::ColorTarget;
    m_specular = m_device->createTexture(rhi::TextureDesc{.width = kSpecularEnvironmentWidth,
                                                          .height = kSpecularEnvironmentHeight,
                                                          .format = rhi::Format::R16G16B16A16Float,
                                                          .usage = usage,
                                                          .mipLevels = kSpecularEnvironmentLevels,
                                                          .name = "Specular environment texture"});
    m_diffuse = m_device->createTexture(rhi::TextureDesc{.width = kDiffuseEnvironmentWidth,
                                                         .height = kDiffuseEnvironmentHeight,
                                                         .format = rhi::Format::R16G16B16A16Float,
                                                         .usage = usage,
                                                         .mipLevels = 1,
                                                         .name = "Diffuse environment texture"});
    m_brdfTable = m_device->createTexture(
        rhi::TextureDesc{.width = kBrdfTableSize,
                         .height = kBrdfTableSize,
                         .format = rhi::Format::R16G16Float,
                         .usage = usage | rhi::TextureUsage::TransferSource,
                         .mipLevels = 1,
                         .name = "BRDF table texture"});
    if (!m_specular.valid() || !m_diffuse.valid() || !m_brdfTable.valid()) {
        throwResourceError("the precomputed textures");
    }
}

void EnvironmentLighting::createBindings()
{
    m_environmentSampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Linear,
                         .addressMode = rhi::AddressMode::Repeat,
                         .mipmaps = true,
                         .name = "Environment sampler"});
    m_tableSampler = m_device->createSampler(
        rhi::SamplerDesc{.filter = rhi::Filter::Linear,
                         .addressMode = rhi::AddressMode::ClampToEdge,
                         .mipmaps = false,
                         .name = "BRDF table sampler"});
    if (!m_environmentSampler.valid() || !m_tableSampler.valid()) {
        throwResourceError("samplers");
    }

    m_sourceLayout = m_device->createBindGroupLayout(kSourceLayoutEntries,
                                                     "Environment source bind group layout");
    m_layout = m_device->createBindGroupLayout(kMeshLayoutEntries, "Environment bind group layout");
    if (!m_sourceLayout.valid() || !m_layout.valid()) {
        throwResourceError("bind group layouts");
    }
    const std::array source_entries{
        rhi::BindGroupEntry{.binding = 0, .texture = m_source, .sampler = m_environmentSampler},
    };
    m_sourceGroup = m_device->createBindGroup(m_sourceLayout,
                                              source_entries,
                                              "Environment source bind group");
    const std::array entries{
        rhi::BindGroupEntry{.binding = 0, .texture = m_specular, .sampler = m_environmentSampler},
        rhi::BindGroupEntry{.binding = 1, .texture = m_diffuse, .sampler = m_environmentSampler},
        rhi::BindGroupEntry{.binding = 2, .texture = m_brdfTable, .sampler = m_tableSampler},
    };
    m_group = m_device->createBindGroup(m_layout, entries, "Environment bind group");
    if (!m_sourceGroup.valid() || !m_group.valid()) {
        throwResourceError("bind groups");
    }
}

void EnvironmentLighting::createPipelines()
{
    const std::array source_layouts{m_sourceLayout};
    rhi::GraphicsPipelineDesc desc;
    desc.vertexShader = m_vertexShader;
    desc.pushConstantRanges = kPushConstantRanges;

    desc.fragmentShader = m_prefilterShader;
    desc.targets = rhi::RenderTargetFormats{.color = rhi::Format::R16G16B16A16Float};
    desc.bindGroupLayouts = source_layouts;
    desc.name = "Specular environment pipeline";
    m_prefilterPipeline = m_device->createGraphicsPipeline(desc);

    desc.fragmentShader = m_irradianceShader;
    desc.name = "Diffuse environment pipeline";
    m_irradiancePipeline = m_device->createGraphicsPipeline(desc);

    desc.fragmentShader = m_brdfShader;
    desc.targets = rhi::RenderTargetFormats{.color = rhi::Format::R16G16Float};
    desc.bindGroupLayouts = {};
    desc.name = "BRDF table pipeline";
    m_brdfPipeline = m_device->createGraphicsPipeline(desc);
    if (!m_prefilterPipeline.valid() || !m_irradiancePipeline.valid() || !m_brdfPipeline.valid()) {
        throwResourceError("pipelines");
    }
}

void EnvironmentLighting::recordPrecompute(rhi::CommandList& commands)
{
    if (m_precomputed) {
        return;
    }
    m_precomputed = true; // 記録に失敗しても繰り返さない（理由はログに出る）
    const auto push = [&commands](const glm::vec4& values) {
        const PrecomputeConstants constants{.values = values};
        commands.pushConstants(rhi::ShaderStage::Fragment,
                               0,
                               std::as_bytes(std::span(&constants, 1)));
    };
    const auto begin = [&commands](rhi::TextureHandle target, std::uint32_t level) {
        return commands.beginRendering(rhi::TextureRenderDesc{.target = target,
                                                              .mipLevel = level,
                                                              .clearColor = rhi::Color{},
                                                              .depthTarget = rhi::TextureHandle{},
                                                              .clearDepth = std::nullopt});
    };

    // 元の HDRI のミップマップ（鏡面反射のぼかしと、拡散反射の縮小した段で読む）
    commands.generateMipmaps(m_source);

    // 拡散反射：元の HDRI を、幅 kIrradianceColumns 以下に縮小した段の画素ごとに読む
    std::uint32_t level = 0;
    while (level + 1 < m_sourceLevels && levelSize(m_sourceWidth, level) > kIrradianceColumns) {
        ++level;
    }
    if (begin(m_diffuse, 0)) {
        commands.bindPipeline(m_irradiancePipeline);
        commands.bindBindGroup(0, m_sourceGroup);
        push(glm::vec4(static_cast<float>(level),
                       static_cast<float>(levelSize(m_sourceWidth, level)),
                       static_cast<float>(levelSize(m_sourceHeight, level)),
                       0.0F));
        commands.draw(3, 0);
        commands.endRendering();
    }

    // 鏡面反射：段ごとにラフネスを上げてぼかす
    for (std::uint32_t mip = 0; mip < kSpecularEnvironmentLevels; ++mip) {
        if (!begin(m_specular, mip)) {
            continue;
        }
        const float roughness = static_cast<float>(mip)
                                / static_cast<float>(kSpecularEnvironmentLevels - 1);
        commands.bindPipeline(m_prefilterPipeline);
        commands.bindBindGroup(0, m_sourceGroup);
        push(glm::vec4(roughness,
                       static_cast<float>(kPrefilterSamples),
                       static_cast<float>(m_sourceWidth),
                       static_cast<float>(m_sourceHeight)));
        commands.draw(3, 0);
        commands.endRendering();
    }

    // BRDF の表
    if (begin(m_brdfTable, 0)) {
        commands.bindPipeline(m_brdfPipeline);
        push(glm::vec4(static_cast<float>(kBrdfSamples), 0.0F, 0.0F, 0.0F));
        commands.draw(3, 0);
        commands.endRendering();
    }
    log::debug(kLogCategory,
               "Environment precompute recorded (source {}x{}, {} mip levels)",
               m_sourceWidth,
               m_sourceHeight,
               m_sourceLevels);
}

} // namespace ppa3d::render
