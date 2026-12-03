#include "rhi/vulkan/CommandList.h"

#include "core/Log.h"
#include "rhi/vulkan/Convert.h"
#include "rhi/vulkan/Device.h"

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

} // namespace ppa3d::rhi::vk
