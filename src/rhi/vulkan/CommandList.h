#pragma once

// rhi::CommandList の Vulkan 実装（#36、ADR-030）
//   記録中の VkCommandBuffer を包み、ハンドルを Device で Vulkan のオブジェクトに引いて vkCmd* を呼ぶ。
//   1 フレームの記録の間だけ使う（Surface・オフスクリーンが作って FrameRecorder に渡す）。
//   テクスチャへの描画（#81、ADR-043）：描画の外では、テクスチャのミップマップの全段は SHADER_READ_ONLY_OPTIMAL。
//   beginRendering で 0 段目を COLOR_ATTACHMENT_OPTIMAL に移し、endRendering で戻す。

#include "rhi/CommandList.h"

#include <volk.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace ppa3d::rhi::vk {

class Device;
class Texture;

class CommandList final : public rhi::CommandList
{
public:
    /// command_buffer は記録中のもの。device と command_buffer はこの CommandList より長く生かすこと
    CommandList(const Device& device, VkCommandBuffer command_buffer) noexcept
        : m_device(&device)
        , m_commandBuffer(command_buffer)
    {}

    [[nodiscard]] VkCommandBuffer handle() const noexcept { return m_commandBuffer; }

    void setViewport(const Viewport& viewport) override;
    void setScissor(const Rect2D& scissor) override;
    void bindPipeline(PipelineHandle pipeline) override;
    void bindBindGroup(std::uint32_t set, BindGroupHandle group) override;
    void bindVertexBuffers(std::uint32_t first_binding,
                           std::span<const BufferHandle> buffers) override;
    void bindIndexBuffer(BufferHandle buffer, IndexType type) override;
    void pushConstants(ShaderStage stages,
                       std::uint32_t offset,
                       std::span<const std::byte> data) override;
    void draw(std::uint32_t vertex_count, std::uint32_t first_vertex) override;
    void drawIndexed(std::uint32_t index_count,
                     std::uint32_t first_index,
                     std::int32_t vertex_offset) override;
    [[nodiscard]] bool beginRendering(const TextureRenderDesc& desc) override;
    void endRendering() override;
    void generateMipmaps(TextureHandle texture) override;
    void copyTexture(const TextureCopy& copy) override;
    void copyTextureToBuffer(TextureHandle texture,
                             BufferHandle buffer,
                             std::span<const BufferTextureRegion> regions) override;
    void copyBufferToTexture(BufferHandle buffer,
                             TextureHandle texture,
                             std::span<const BufferTextureRegion> regions) override;

private:
    /// target の段 level を色の描画先の layout に移し、attachment の設定を返す
    VkRenderingAttachmentInfo beginColorAttachment(const Texture& target,
                                                   std::uint32_t level,
                                                   const std::optional<Color>& clear);
    /// target の 0 段目を深度の描画先の layout に移し、attachment の設定を返す
    VkRenderingAttachmentInfo beginDepthAttachment(const Texture& target,
                                                   const std::optional<float>& clear);

    const Device* m_device;
    VkCommandBuffer m_commandBuffer;
    /// 最後に結び付けたパイプラインの layout（bindBindGroup・pushConstants で使う）
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    /// beginRendering で描画中のテクスチャ（描画していなければ nullptr）
    const Texture* m_colorTarget = nullptr;
    const Texture* m_depthTarget = nullptr;
    /// 描画中の色の描画先の段（#107）
    std::uint32_t m_colorLevel = 0;
};

} // namespace ppa3d::rhi::vk
