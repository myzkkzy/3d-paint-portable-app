#include "rhi/vulkan/GraphicsPipeline.h"

#include "core/Log.h"
#include "rhi/vulkan/Device.h"

#include <array>
#include <cstdint>
#include <format>
#include <string_view>
#include <utility>

namespace ppa3d::rhi::vk {

namespace {

namespace log = core::log;

constexpr std::string_view kLogCategory = "vulkan";

} // namespace

std::optional<GraphicsPipeline> GraphicsPipeline::create(const Device& device,
                                                         const GraphicsPipelineDesc& desc)
{
    GraphicsPipeline pipeline;
    pipeline.m_device = device.handle();

    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = static_cast<std::uint32_t>(desc.setLayouts.size());
    layout_info.pSetLayouts = desc.setLayouts.data();
    layout_info.pushConstantRangeCount = static_cast<std::uint32_t>(desc.pushConstantRanges.size());
    layout_info.pPushConstantRanges = desc.pushConstantRanges.data();
    VkResult result = vkCreatePipelineLayout(device.handle(),
                                             &layout_info,
                                             nullptr,
                                             &pipeline.m_layout);
    if (result != VK_SUCCESS) {
        pipeline.m_layout = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreatePipelineLayout failed (VkResult {})",
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_PIPELINE_LAYOUT,
                         pipeline.m_layout,
                         std::format("{} layout", desc.name));

    const std::array<VkPipelineShaderStageCreateInfo, 2> stages{
        VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = desc.vertexShader,
            .pName = "main",
            .pSpecializationInfo = nullptr,
        },
        VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = desc.fragmentShader,
            .pName = "main",
            .pSpecializationInfo = nullptr,
        },
    };

    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(
        desc.vertexBindings.size());
    vertex_input.pVertexBindingDescriptions = desc.vertexBindings.data();
    vertex_input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(
        desc.vertexAttributes.size());
    vertex_input.pVertexAttributeDescriptions = desc.vertexAttributes.data();

    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    // 数だけ決め、値は記録時に vkCmdSetViewport / vkCmdSetScissor で渡す
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization{};
    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = desc.cullMode;
    // 表は反時計回り（glTF と同じ）。投影行列で y を反転しているので、Vulkan でも反時計回りが表になる（ADR-025）
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.lineWidth = 1.0F;

    // reverse-Z（ADR-024）：深度は 0 でクリアし、手前（大きい値）を残す
    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = desc.depthTest ? VK_TRUE : VK_FALSE;
    depth_stencil.depthWriteEnable = desc.depthTest ? VK_TRUE : VK_FALSE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_GREATER;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // 既定は上書き。AlphaBlend なら、色は src × a + dst × (1 − a)、不透明度は a + dst × (1 − a)。
    // Max なら成分ごとに大きいほう（係数は使わない）。
    // Multiply・Screen・Additive はレイヤーのブレンドモード（#92、ADR-056）。不透明度は AlphaBlend と同じ
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                                      | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (desc.blend == BlendState::AlphaBlend) {
        blend_attachment.blendEnable = VK_TRUE;
        blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
        blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (desc.blend == BlendState::Max) {
        blend_attachment.blendEnable = VK_TRUE;
        blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.colorBlendOp = VK_BLEND_OP_MAX;
        blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.alphaBlendOp = VK_BLEND_OP_MAX;
    } else if (desc.blend == BlendState::Multiply || desc.blend == BlendState::Screen
               || desc.blend == BlendState::Additive) {
        blend_attachment.blendEnable = VK_TRUE;
        if (desc.blend == BlendState::Multiply) {
            blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
            blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        } else if (desc.blend == BlendState::Screen) {
            blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
            blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        } else {
            blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        }
        blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
        blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    // 深度だけに描くパイプライン（#82）は色の描画先を持たない
    const bool has_color = desc.colorFormat != VK_FORMAT_UNDEFINED;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = has_color ? 1 : 0;
    blend.pAttachments = &blend_attachment;

    const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                       VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
    dynamic.pDynamicStates = dynamic_states.data();

    // dynamic rendering：RenderPass の代わりに描画先の形式を渡す
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = has_color ? 1 : 0;
    rendering.pColorAttachmentFormats = &desc.colorFormat;
    rendering.depthAttachmentFormat = desc.depthFormat;

    VkGraphicsPipelineCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    create_info.pNext = &rendering;
    create_info.stageCount = static_cast<std::uint32_t>(stages.size());
    create_info.pStages = stages.data();
    create_info.pVertexInputState = &vertex_input;
    create_info.pInputAssemblyState = &input_assembly;
    create_info.pViewportState = &viewport;
    create_info.pRasterizationState = &rasterization;
    create_info.pMultisampleState = &multisample;
    create_info.pDepthStencilState = &depth_stencil;
    create_info.pColorBlendState = &blend;
    create_info.pDynamicState = &dynamic;
    create_info.layout = pipeline.m_layout;

    result = vkCreateGraphicsPipelines(device.handle(),
                                       VK_NULL_HANDLE,
                                       1,
                                       &create_info,
                                       nullptr,
                                       &pipeline.m_pipeline);
    if (result != VK_SUCCESS) {
        pipeline.m_pipeline = VK_NULL_HANDLE;
        log::error(kLogCategory,
                   "vkCreateGraphicsPipelines failed for {} (VkResult {})",
                   desc.name,
                   static_cast<int>(result));
        return std::nullopt;
    }
    device.setObjectName(VK_OBJECT_TYPE_PIPELINE, pipeline.m_pipeline, desc.name);
    log::debug(kLogCategory,
               "Pipeline created: {} (VkFormat {}, depth VkFormat {}{})",
               desc.name,
               static_cast<int>(desc.colorFormat),
               static_cast<int>(desc.depthFormat),
               desc.depthTest ? ", depth test" : "");
    return pipeline;
}

GraphicsPipeline::~GraphicsPipeline()
{
    reset();
}

GraphicsPipeline::GraphicsPipeline(GraphicsPipeline&& other) noexcept
    : m_device(std::exchange(other.m_device, VK_NULL_HANDLE))
    , m_layout(std::exchange(other.m_layout, VK_NULL_HANDLE))
    , m_pipeline(std::exchange(other.m_pipeline, VK_NULL_HANDLE))
{}

GraphicsPipeline& GraphicsPipeline::operator=(GraphicsPipeline&& other) noexcept
{
    if (this != &other) {
        reset();
        m_device = std::exchange(other.m_device, VK_NULL_HANDLE);
        m_layout = std::exchange(other.m_layout, VK_NULL_HANDLE);
        m_pipeline = std::exchange(other.m_pipeline, VK_NULL_HANDLE);
    }
    return *this;
}

void GraphicsPipeline::reset() noexcept
{
    // pipeline を先に、layout を後に破棄する
    if (m_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(m_device, m_pipeline, nullptr);
        m_pipeline = VK_NULL_HANDLE;
    }
    if (m_layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(m_device, m_layout, nullptr);
        m_layout = VK_NULL_HANDLE;
    }
}

} // namespace ppa3d::rhi::vk
