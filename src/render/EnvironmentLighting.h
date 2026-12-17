#pragma once

// 環境光（HDRI）の IBL（#107、F-26、ADR-073）
//   HDRI（正距円筒）を GPU に送り、最初のフレームの recordOffscreen で 1 回だけ前計算する。
//   前計算はすべてフラグメントシェーダーで行う（コンピュートシェーダーは使わない。オンボード GPU 対策）。
//   - 鏡面反射の環境：ラフネス 0〜1 に合わせてぼかした環境を、ミップマップの段ごとに入れる（env_prefilter.frag）
//   - 拡散反射の環境：放射照度を π で割ったもの（env_irradiance.frag）
//   - BRDF の表：N·V × ラフネスごとの、鏡面反射の反射率の (A, B)（brdf_lut.frag）
//   キューブマップではなく正距円筒の 2D テクスチャで持つ（RHI にキューブマップを足さないため）。
//   メッシュは set 2 で 3 つを読む（mesh.frag）。rhi の抽象だけで描く（ADR-030）。

#include "core/Lighting.h"
#include "rhi/Handle.h"

#include <cstdint>
#include <filesystem>
#include <memory>

namespace ppa3d::rhi {
class CommandList;
class Device;
} // namespace ppa3d::rhi

namespace ppa3d::render {

/// 鏡面反射の環境の大きさとミップマップの段の数（段 i のラフネスは i ÷ (段の数 − 1)）
inline constexpr std::uint32_t kSpecularEnvironmentWidth = 512;
inline constexpr std::uint32_t kSpecularEnvironmentHeight = 256;
inline constexpr std::uint32_t kSpecularEnvironmentLevels = 6;
/// 拡散反射の環境の大きさ（放射照度は滑らかなので小さくてよい）
inline constexpr std::uint32_t kDiffuseEnvironmentWidth = 64;
inline constexpr std::uint32_t kDiffuseEnvironmentHeight = 32;
/// BRDF の表の大きさ（横：N·V、縦：ラフネス）
inline constexpr std::uint32_t kBrdfTableSize = 128;

/// Device より先に破棄すること
class EnvironmentLighting
{
    struct Key
    {
        explicit Key() = default;
    };

public:
    /// shader_dir の前計算のシェーダーを読み、image を GPU に送る。image が空・大きすぎる（GPU が作れる最大を超える）
    /// なら、一様な環境（core::kFallbackEnvironmentRadiance）を使う（ログに出す）。
    /// シェーダーを読めなければ rhi::InitError（ShaderLoadFailed）、テクスチャ・パイプラインなどを作れなければ
    /// rhi::InitError（ResourceCreateFailed）を投げる
    [[nodiscard]] static std::unique_ptr<EnvironmentLighting> create(
        rhi::Device& device,
        const std::filesystem::path& shader_dir,
        const core::EnvironmentImage& image);

    EnvironmentLighting(Key /*key*/, rhi::Device& device)
        : m_device(&device)
    {}
    ~EnvironmentLighting();

    EnvironmentLighting(const EnvironmentLighting&) = delete;
    EnvironmentLighting& operator=(const EnvironmentLighting&) = delete;
    EnvironmentLighting(EnvironmentLighting&&) = delete;
    EnvironmentLighting& operator=(EnvironmentLighting&&) = delete;

    /// 前計算を記録したか
    [[nodiscard]] bool isPrecomputed() const noexcept { return m_precomputed; }
    /// まだなら前計算を記録する（FrameRecorder::recordOffscreen の中で呼ぶ）。記録したら以後は何もしない
    void recordPrecompute(rhi::CommandList& commands);

    /// メッシュの set 2：binding 0 に鏡面反射の環境、1 に拡散反射の環境、2 に BRDF の表
    [[nodiscard]] rhi::BindGroupLayoutHandle layout() const noexcept { return m_layout; }
    [[nodiscard]] rhi::BindGroupHandle group() const noexcept { return m_group; }
    /// 鏡面反射の環境の最後の段の番号（ラフネス 1 の段）
    [[nodiscard]] static constexpr float specularMaxLod() noexcept
    {
        return static_cast<float>(kSpecularEnvironmentLevels - 1);
    }
    /// BRDF の表（R16G16 の浮動小数点。テストが読み戻して確かめる）
    [[nodiscard]] rhi::TextureHandle brdfTable() const noexcept { return m_brdfTable; }

private:
    void loadShaders(const std::filesystem::path& shader_dir);
    /// image を元の HDRI のテクスチャに送る。送れなければ false
    [[nodiscard]] bool uploadSource(const core::EnvironmentImage& image);
    void createTargets();
    void createBindings();
    void createPipelines();

    rhi::Device* m_device;
    rhi::ShaderHandle m_vertexShader;
    rhi::ShaderHandle m_prefilterShader;
    rhi::ShaderHandle m_irradianceShader;
    rhi::ShaderHandle m_brdfShader;
    /// 元の HDRI（RGBA16F、ミップマップの全段）と、その 0 段目の大きさ
    rhi::TextureHandle m_source;
    std::uint32_t m_sourceWidth = 0;
    std::uint32_t m_sourceHeight = 0;
    std::uint32_t m_sourceLevels = 1;
    /// 前計算の結果
    rhi::TextureHandle m_specular;
    rhi::TextureHandle m_diffuse;
    rhi::TextureHandle m_brdfTable;
    /// 環境を読むサンプラー（リニア・ミップマップ・繰り返し）と、表を読むサンプラー（リニア・端で止める）
    rhi::SamplerHandle m_environmentSampler;
    rhi::SamplerHandle m_tableSampler;
    /// 前計算の set 0（元の HDRI）
    rhi::BindGroupLayoutHandle m_sourceLayout;
    rhi::BindGroupHandle m_sourceGroup;
    /// メッシュの set 2
    rhi::BindGroupLayoutHandle m_layout;
    rhi::BindGroupHandle m_group;
    rhi::PipelineHandle m_prefilterPipeline;
    rhi::PipelineHandle m_irradiancePipeline;
    rhi::PipelineHandle m_brdfPipeline;
    bool m_precomputed = false;
};

} // namespace ppa3d::render
