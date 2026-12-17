#include "rhi/vulkan/CommandList.h"

#include "core/Log.h"
#include "rhi/vulkan/Buffer.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"
#include "rhi/vulkan/Texture.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

void logSkipped(std::string_view command, std::string_view reason)
{
    log::error(kLogCategory, "{} skipped: {}", command, reason);
}

/// layout の移り変わり
struct LayoutChange
{
    VkImageLayout from = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageLayout to = VK_IMAGE_LAYOUT_UNDEFINED;
};

/// 段 level の layout を移すバリア（前後の処理の段階とアクセスは呼び出し側が入れる）
VkImageMemoryBarrier2 levelBarrier(const Texture& texture, std::uint32_t level, LayoutChange change)
{
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.oldLayout = change.from;
    barrier.newLayout = change.to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = texture.handle();
    barrier.subresourceRange.aspectMask = texture.aspect();
    barrier.subresourceRange.baseMipLevel = level;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.layerCount = 1;
    return barrier;
}

void pipelineBarrier(VkCommandBuffer command_buffer, const VkImageMemoryBarrier2& barrier)
{
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

/// rect がテクスチャの 0 段目に収まり、空でないか
bool isInside(const Rect2D& rect, const Texture& texture)
{
    return rect.x >= 0 && rect.y >= 0 && rect.extent.width > 0 && rect.extent.height > 0
           && static_cast<std::uint64_t>(rect.x) + rect.extent.width <= texture.width()
           && static_cast<std::uint64_t>(rect.y) + rect.extent.height <= texture.height();
}

VkOffset3D toOffset(const Rect2D& rect)
{
    return VkOffset3D{.x = rect.x, .y = rect.y, .z = 0};
}

VkExtent3D toExtent(const Rect2D& rect)
{
    return VkExtent3D{.width = rect.extent.width, .height = rect.extent.height, .depth = 1};
}

/// バッファとテクスチャの間の転送の前後に置く、メモリのバリア（前後のすべての処理と順序を付ける）。
/// バッファは前のフレームで書いたものを読むことがあるので、フレームをまたいだ書き込みも見えるようにする
void transferMemoryBarrier(VkCommandBuffer command_buffer, bool before)
{
    VkMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = before ? VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT
                                  : VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = before ? VK_ACCESS_2_MEMORY_WRITE_BIT : VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = before ? VK_PIPELINE_STAGE_2_COPY_BIT
                                  : VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = before ? VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT
                                   : VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(command_buffer, &dependency);
}

/// バッファとテクスチャの間の転送の範囲（Vulkan の形）。範囲外なら空
std::optional<std::vector<VkBufferImageCopy2>> bufferImageRegions(
    std::span<const BufferTextureRegion> regions, const Texture& texture, const Buffer& buffer)
{
    const std::uint32_t texel = texelSize(texture.format());
    std::vector<VkBufferImageCopy2> result;
    result.reserve(regions.size());
    for (const BufferTextureRegion& region : regions) {
        const std::uint64_t bytes = std::uint64_t{region.rect.extent.width}
                                    * region.rect.extent.height * texel;
        if (!isInside(region.rect, texture) || region.bufferOffset % texel != 0
            || region.bufferOffset + bytes > buffer.size()) {
            return std::nullopt;
        }
        VkBufferImageCopy2 copy{};
        copy.sType = VK_STRUCTURE_TYPE_BUFFER_IMAGE_COPY_2;
        copy.bufferOffset = region.bufferOffset;
        copy.bufferRowLength = 0; // 行を隙間なく並べる
        copy.bufferImageHeight = 0;
        copy.imageSubresource = VkImageSubresourceLayers{.aspectMask = texture.aspect(),
                                                         .mipLevel = 0,
                                                         .baseArrayLayer = 0,
                                                         .layerCount = 1};
        copy.imageOffset = toOffset(region.rect);
        copy.imageExtent = toExtent(region.rect);
        result.push_back(copy);
    }
    return result;
}

/// 段の大きさ（1 より小さくしない）
std::int32_t levelSize(std::uint32_t size, std::uint32_t level)
{
    const std::uint32_t scaled = size >> level;
    return static_cast<std::int32_t>(scaled > 0 ? scaled : 1U);
}

/// 段 level − 1 を縮小して段 level に写す（どちらも転送の layout にしてから呼ぶ）
void blitLevel(VkCommandBuffer command_buffer, const Texture& texture, std::uint32_t level)
{
    VkImageBlit2 region{};
    region.sType = VK_STRUCTURE_TYPE_IMAGE_BLIT_2;
    region.srcSubresource = VkImageSubresourceLayers{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                                     .mipLevel = level - 1,
                                                     .baseArrayLayer = 0,
                                                     .layerCount = 1};
    region.srcOffsets[1] = VkOffset3D{.x = levelSize(texture.width(), level - 1),
                                      .y = levelSize(texture.height(), level - 1),
                                      .z = 1};
    region.dstSubresource = VkImageSubresourceLayers{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                                                     .mipLevel = level,
                                                     .baseArrayLayer = 0,
                                                     .layerCount = 1};
    region.dstOffsets[1] = VkOffset3D{.x = levelSize(texture.width(), level),
                                      .y = levelSize(texture.height(), level),
                                      .z = 1};
    VkBlitImageInfo2 blit{};
    blit.sType = VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2;
    blit.srcImage = texture.handle();
    blit.srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    blit.dstImage = texture.handle();
    blit.dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    blit.regionCount = 1;
    blit.pRegions = &region;
    blit.filter = VK_FILTER_LINEAR;
    vkCmdBlitImage2(command_buffer, &blit);
}

} // namespace

void CommandList::setViewport(const Viewport& viewport)
{
    const VkViewport vk_viewport{
        .x = viewport.x,
        .y = viewport.y,
        .width = viewport.width,
        .height = viewport.height,
        .minDepth = viewport.minDepth,
        .maxDepth = viewport.maxDepth,
    };
    vkCmdSetViewport(m_commandBuffer, 0, 1, &vk_viewport);
}

void CommandList::setScissor(const Rect2D& scissor)
{
    const VkRect2D vk_scissor{
        .offset = VkOffset2D{.x = scissor.x, .y = scissor.y},
        .extent = VkExtent2D{.width = scissor.extent.width, .height = scissor.extent.height},
    };
    vkCmdSetScissor(m_commandBuffer, 0, 1, &vk_scissor);
}

void CommandList::bindPipeline(PipelineHandle pipeline)
{
    const GraphicsPipeline* target = m_device->pipeline(pipeline);
    if (target == nullptr) {
        m_pipelineLayout = VK_NULL_HANDLE;
        logSkipped("bindPipeline", "the pipeline handle is invalid or destroyed");
        return;
    }
    vkCmdBindPipeline(m_commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, target->handle());
    m_pipelineLayout = target->layout();
}

void CommandList::bindBindGroup(std::uint32_t set, BindGroupHandle group)
{
    const BindGroup* target = m_device->bindGroup(group);
    if (target == nullptr) {
        logSkipped("bindBindGroup", "the bind group handle is invalid or destroyed");
        return;
    }
    if (m_pipelineLayout == VK_NULL_HANDLE) {
        logSkipped("bindBindGroup", "no pipeline is bound");
        return;
    }
    const VkDescriptorSet descriptor_set = target->handle();
    vkCmdBindDescriptorSets(m_commandBuffer,
                            VK_PIPELINE_BIND_POINT_GRAPHICS,
                            m_pipelineLayout,
                            set,
                            1,
                            &descriptor_set,
                            0,
                            nullptr);
}

void CommandList::bindVertexBuffers(std::uint32_t first_binding,
                                    std::span<const BufferHandle> buffers)
{
    std::vector<VkBuffer> handles;
    handles.reserve(buffers.size());
    for (const BufferHandle buffer : buffers) {
        const Buffer* target = m_device->buffer(buffer);
        if (target == nullptr) {
            logSkipped("bindVertexBuffers", "a buffer handle is invalid or destroyed");
            return;
        }
        handles.push_back(target->handle());
    }
    const std::vector<VkDeviceSize> offsets(handles.size(), 0);
    vkCmdBindVertexBuffers(m_commandBuffer,
                           first_binding,
                           static_cast<std::uint32_t>(handles.size()),
                           handles.data(),
                           offsets.data());
}

void CommandList::bindIndexBuffer(BufferHandle buffer, IndexType type)
{
    const Buffer* target = m_device->buffer(buffer);
    if (target == nullptr) {
        logSkipped("bindIndexBuffer", "the buffer handle is invalid or destroyed");
        return;
    }
    vkCmdBindIndexBuffer(m_commandBuffer, target->handle(), 0, toVkIndexType(type));
}

void CommandList::pushConstants(ShaderStage stages,
                                std::uint32_t offset,
                                std::span<const std::byte> data)
{
    if (m_pipelineLayout == VK_NULL_HANDLE) {
        logSkipped("pushConstants", "no pipeline is bound");
        return;
    }
    vkCmdPushConstants(m_commandBuffer,
                       m_pipelineLayout,
                       toVkShaderStages(stages),
                       offset,
                       static_cast<std::uint32_t>(data.size()),
                       data.data());
}

void CommandList::draw(std::uint32_t vertex_count, std::uint32_t first_vertex)
{
    vkCmdDraw(m_commandBuffer, vertex_count, 1, first_vertex, 0);
}

void CommandList::drawIndexed(std::uint32_t index_count,
                              std::uint32_t first_index,
                              std::int32_t vertex_offset)
{
    vkCmdDrawIndexed(m_commandBuffer, index_count, 1, first_index, vertex_offset, 0);
}

bool CommandList::beginRendering(const TextureRenderDesc& desc)
{
    if (m_colorTarget != nullptr || m_depthTarget != nullptr) {
        logSkipped("beginRendering", "already rendering to a texture");
        return false;
    }
    const Texture* color = desc.target.valid() ? m_device->texture(desc.target) : nullptr;
    const Texture* depth = desc.depthTarget.valid() ? m_device->texture(desc.depthTarget) : nullptr;
    if ((desc.target.valid() && (color == nullptr || !color->isColorTarget()))
        || (desc.depthTarget.valid() && (depth == nullptr || !depth->isDepthTarget()))
        || (color == nullptr && depth == nullptr)) {
        logSkipped("beginRendering", "the texture is invalid or cannot be a render target");
        return false;
    }
    if (color != nullptr && desc.mipLevel >= color->mipLevels()) {
        logSkipped("beginRendering", "the mip level is out of range");
        return false;
    }
    if (depth != nullptr && desc.mipLevel != 0) {
        logSkipped("beginRendering", "a depth target can only be rendered at mip level 0");
        return false;
    }
    const Texture& any = color != nullptr ? *color : *depth;
    const VkExtent2D extent{.width = static_cast<std::uint32_t>(
                                levelSize(any.width(), desc.mipLevel)),
                            .height = static_cast<std::uint32_t>(
                                levelSize(any.height(), desc.mipLevel))};
    if (color != nullptr && depth != nullptr
        && (depth->width() != extent.width || depth->height() != extent.height)) {
        logSkipped("beginRendering", "the color and depth targets differ in size");
        return false;
    }

    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea.extent = extent;
    rendering.layerCount = 1;
    VkRenderingAttachmentInfo color_attachment{};
    if (color != nullptr) {
        color_attachment = beginColorAttachment(*color, desc.mipLevel, desc.clearColor);
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color_attachment;
    }
    VkRenderingAttachmentInfo depth_attachment{};
    if (depth != nullptr) {
        depth_attachment = beginDepthAttachment(*depth, desc.clearDepth);
        rendering.pDepthAttachment = &depth_attachment;
    }
    vkCmdBeginRendering(m_commandBuffer, &rendering);
    m_colorTarget = color;
    m_depthTarget = depth;
    m_colorLevel = desc.mipLevel;

    setViewport(Viewport{.width = static_cast<float>(extent.width),
                         .height = static_cast<float>(extent.height)});
    setScissor(Rect2D{.extent = Extent2D{.width = extent.width, .height = extent.height}});
    return true;
}

VkRenderingAttachmentInfo CommandList::beginColorAttachment(const Texture& target,
                                                            std::uint32_t level,
                                                            const std::optional<Color>& clear)
{
    // 塗りつぶすなら前の中身は要らないので UNDEFINED から移す。前の読み書き（サンプリング・縮小コピー）を待つ
    VkImageMemoryBarrier2 to_attachment
        = levelBarrier(target,
                       level,
                       LayoutChange{.from = clear ? VK_IMAGE_LAYOUT_UNDEFINED
                                                  : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
    to_attachment.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    to_attachment.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    to_attachment.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_attachment.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT
                                  | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, to_attachment);

    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = target.attachmentView(level);
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (clear) {
        // リニアの値を渡す（sRGB の形式なら GPU が変換して書く。ADR-012）
        attachment.clearValue.color.float32[0] = clear->r;
        attachment.clearValue.color.float32[1] = clear->g;
        attachment.clearValue.color.float32[2] = clear->b;
        attachment.clearValue.color.float32[3] = clear->a;
    }
    return attachment;
}

VkRenderingAttachmentInfo CommandList::beginDepthAttachment(const Texture& target,
                                                            const std::optional<float>& clear)
{
    VkImageMemoryBarrier2 to_attachment
        = levelBarrier(target,
                       0,
                       LayoutChange{.from = clear ? VK_IMAGE_LAYOUT_UNDEFINED
                                                  : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL});
    to_attachment.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    to_attachment.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    to_attachment.dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                                 | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    to_attachment.dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                                  | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, to_attachment);

    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = target.attachmentView();
    attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    attachment.loadOp = clear ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (clear) {
        attachment.clearValue.depthStencil.depth = *clear;
    }
    return attachment;
}

void CommandList::endRendering()
{
    if (m_colorTarget == nullptr && m_depthTarget == nullptr) {
        logSkipped("endRendering", "not rendering to a texture");
        return;
    }
    vkCmdEndRendering(m_commandBuffer);
    if (m_colorTarget != nullptr) {
        VkImageMemoryBarrier2 to_shader
            = levelBarrier(*m_colorTarget,
                           m_colorLevel,
                           LayoutChange{.from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        to_shader.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        to_shader.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
        to_shader.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        to_shader.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        pipelineBarrier(m_commandBuffer, to_shader);
    }
    if (m_depthTarget != nullptr) {
        VkImageMemoryBarrier2 to_shader
            = levelBarrier(*m_depthTarget,
                           0,
                           LayoutChange{.from = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        to_shader.srcStageMask = VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        to_shader.srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        to_shader.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        to_shader.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        pipelineBarrier(m_commandBuffer, to_shader);
    }
    m_colorTarget = nullptr;
    m_depthTarget = nullptr;
    m_colorLevel = 0;
}

void CommandList::copyTexture(const TextureCopy& copy)
{
    const Texture* source = m_device->texture(copy.source);
    const Texture* destination = m_device->texture(copy.destination);
    if (source == nullptr || destination == nullptr || source == destination) {
        logSkipped("copyTexture", "the texture handles are invalid, destroyed or the same");
        return;
    }
    if (source->width() != destination->width() || source->height() != destination->height()
        || source->format() != destination->format()) {
        logSkipped("copyTexture", "the textures differ in size or format");
        return;
    }
    if (m_colorTarget != nullptr || m_depthTarget != nullptr) {
        logSkipped("copyTexture", "rendering to a texture");
        return;
    }
    if (!std::ranges::all_of(copy.regions,
                             [&](const Rect2D& rect) { return isInside(rect, *source); })) {
        logSkipped("copyTexture", "a region is outside the texture");
        return;
    }
    const bool whole = copy.regions.empty();
    VkImageMemoryBarrier2 to_source
        = levelBarrier(*source,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL});
    to_source.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    to_source.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    to_source.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    to_source.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    pipelineBarrier(m_commandBuffer, to_source);
    // 0 段目の全体を書き換えるなら、前の中身は要らない。一部だけなら残す
    VkImageMemoryBarrier2 to_destination
        = levelBarrier(*destination,
                       0,
                       LayoutChange{.from = whole ? VK_IMAGE_LAYOUT_UNDEFINED
                                                  : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL});
    to_destination.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    to_destination.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
    to_destination.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    to_destination.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, to_destination);

    const VkImageSubresourceLayers layers{.aspectMask = source->aspect(),
                                          .mipLevel = 0,
                                          .baseArrayLayer = 0,
                                          .layerCount = 1};
    const Rect2D all{.x = 0,
                     .y = 0,
                     .extent = Extent2D{.width = source->width(), .height = source->height()}};
    const std::span<const Rect2D> rects = whole ? std::span(&all, 1) : copy.regions;
    std::vector<VkImageCopy2> regions;
    regions.reserve(rects.size());
    for (const Rect2D& rect : rects) {
        VkImageCopy2 region{};
        region.sType = VK_STRUCTURE_TYPE_IMAGE_COPY_2;
        region.srcSubresource = layers;
        region.srcOffset = toOffset(rect);
        region.dstSubresource = layers;
        region.dstOffset = toOffset(rect);
        region.extent = toExtent(rect);
        regions.push_back(region);
    }
    VkCopyImageInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_COPY_IMAGE_INFO_2;
    info.srcImage = source->handle();
    info.srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    info.dstImage = destination->handle();
    info.dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    info.regionCount = static_cast<std::uint32_t>(regions.size());
    info.pRegions = regions.data();
    vkCmdCopyImage2(m_commandBuffer, &info);

    VkImageMemoryBarrier2 source_back
        = levelBarrier(*source,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    source_back.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    source_back.srcAccessMask = VK_ACCESS_2_NONE;
    source_back.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    source_back.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, source_back);
    VkImageMemoryBarrier2 destination_back
        = levelBarrier(*destination,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    destination_back.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    destination_back.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    destination_back.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    destination_back.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
    pipelineBarrier(m_commandBuffer, destination_back);
}

void CommandList::copyTextureToBuffer(TextureHandle texture,
                                      BufferHandle buffer,
                                      std::span<const BufferTextureRegion> regions)
{
    const Texture* source = m_device->texture(texture);
    const Buffer* destination = m_device->buffer(buffer);
    if (source == nullptr || destination == nullptr) {
        logSkipped("copyTextureToBuffer", "the texture or buffer handle is invalid or destroyed");
        return;
    }
    if (m_colorTarget != nullptr || m_depthTarget != nullptr) {
        logSkipped("copyTextureToBuffer", "rendering to a texture");
        return;
    }
    const std::optional<std::vector<VkBufferImageCopy2>> copies = bufferImageRegions(regions,
                                                                                     *source,
                                                                                     *destination);
    if (!copies || copies->empty()) {
        logSkipped("copyTextureToBuffer", "no regions, or a region is out of range");
        return;
    }
    transferMemoryBarrier(m_commandBuffer, true);
    VkImageMemoryBarrier2 to_source
        = levelBarrier(*source,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL});
    to_source.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    to_source.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    to_source.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    to_source.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    pipelineBarrier(m_commandBuffer, to_source);

    VkCopyImageToBufferInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_COPY_IMAGE_TO_BUFFER_INFO_2;
    info.srcImage = source->handle();
    info.srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    info.dstBuffer = destination->handle();
    info.regionCount = static_cast<std::uint32_t>(copies->size());
    info.pRegions = copies->data();
    vkCmdCopyImageToBuffer2(m_commandBuffer, &info);

    VkImageMemoryBarrier2 back
        = levelBarrier(*source,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    back.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    back.srcAccessMask = VK_ACCESS_2_NONE;
    back.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    back.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, back);
    transferMemoryBarrier(m_commandBuffer, false);
}

void CommandList::copyBufferToTexture(BufferHandle buffer,
                                      TextureHandle texture,
                                      std::span<const BufferTextureRegion> regions)
{
    const Buffer* source = m_device->buffer(buffer);
    const Texture* destination = m_device->texture(texture);
    if (source == nullptr || destination == nullptr) {
        logSkipped("copyBufferToTexture", "the texture or buffer handle is invalid or destroyed");
        return;
    }
    if (m_colorTarget != nullptr || m_depthTarget != nullptr) {
        logSkipped("copyBufferToTexture", "rendering to a texture");
        return;
    }
    const std::optional<std::vector<VkBufferImageCopy2>> copies = bufferImageRegions(regions,
                                                                                     *destination,
                                                                                     *source);
    if (!copies || copies->empty()) {
        logSkipped("copyBufferToTexture", "no regions, or a region is out of range");
        return;
    }
    transferMemoryBarrier(m_commandBuffer, true);
    // 一部だけを書き換えるので、前の中身は残す
    VkImageMemoryBarrier2 to_destination
        = levelBarrier(*destination,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL});
    to_destination.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    to_destination.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    to_destination.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    to_destination.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, to_destination);

    VkCopyBufferToImageInfo2 info{};
    info.sType = VK_STRUCTURE_TYPE_COPY_BUFFER_TO_IMAGE_INFO_2;
    info.srcBuffer = source->handle();
    info.dstImage = destination->handle();
    info.dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    info.regionCount = static_cast<std::uint32_t>(copies->size());
    info.pRegions = copies->data();
    vkCmdCopyBufferToImage2(m_commandBuffer, &info);

    VkImageMemoryBarrier2 back
        = levelBarrier(*destination,
                       0,
                       LayoutChange{.from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                    .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    back.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    back.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    back.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    back.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    pipelineBarrier(m_commandBuffer, back);
    transferMemoryBarrier(m_commandBuffer, false);
}

void CommandList::generateMipmaps(TextureHandle texture)
{
    const Texture* target = m_device->texture(texture);
    if (target == nullptr) {
        logSkipped("generateMipmaps", "the texture handle is invalid or destroyed");
        return;
    }
    if (m_colorTarget != nullptr || m_depthTarget != nullptr) {
        logSkipped("generateMipmaps", "rendering to a texture");
        return;
    }
    // 段 level − 1 を転送元に、段 level を転送先にして縮小コピーし、使い終わった段 level − 1 を読める layout に戻す
    for (std::uint32_t level = 1; level < target->mipLevels(); ++level) {
        VkImageMemoryBarrier2 to_source
            = levelBarrier(*target,
                           level - 1,
                           LayoutChange{.from = level == 1 ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                                           : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL});
        to_source.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        to_source.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        to_source.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
        to_source.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
        pipelineBarrier(m_commandBuffer, to_source);

        // 段 level は全体を書き換えるので、前の中身は要らない
        VkImageMemoryBarrier2 to_destination
            = levelBarrier(*target,
                           level,
                           LayoutChange{.from = VK_IMAGE_LAYOUT_UNDEFINED,
                                        .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL});
        to_destination.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        to_destination.srcAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        to_destination.dstStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
        to_destination.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        pipelineBarrier(m_commandBuffer, to_destination);

        blitLevel(m_commandBuffer, *target, level);

        VkImageMemoryBarrier2 done
            = levelBarrier(*target,
                           level - 1,
                           LayoutChange{.from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        done.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
        done.srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
        done.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        done.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        pipelineBarrier(m_commandBuffer, done);
    }
    // 最後の段は転送先のまま残っている
    if (target->mipLevels() > 1) {
        VkImageMemoryBarrier2 last
            = levelBarrier(*target,
                           target->mipLevels() - 1,
                           LayoutChange{.from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        last.srcStageMask = VK_PIPELINE_STAGE_2_BLIT_BIT;
        last.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        last.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        last.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT;
        pipelineBarrier(m_commandBuffer, last);
    }
}

} // namespace ppa3d::rhi::vk
