#include "ShadowPass.hpp"
#include <stdexcept>
#include <iostream>
#include <array>
#include <glm/gtc/matrix_transform.hpp>

// 宏：检查 Vulkan 结果，避免重复写 if
#define VK_CHECK(x) \
    do { \
        VkResult err = x; \
        if (err) { \
            throw std::runtime_error("Vulkan Error: " + std::to_string(err)); \
        } \
    } while (0)

// 假设 PBRApplication/VulkanBase 提供了 Vertex 结构体和其描述
extern VkVertexInputBindingDescription Vertex::getBindingDescription();
extern std::array<VkVertexInputAttributeDescription, 5> Vertex::getAttributeDescriptions();


// ----------------------------------------------------------------------
// Constructor / Destructor
// ----------------------------------------------------------------------

ShadowPass::ShadowPass(VulkanBase& deviceHelper, VkFormat depthFormat)
    : deviceHelper(deviceHelper), device(deviceHelper.device), depthFormat(depthFormat), shadowRenderPass(VK_NULL_HANDLE) {

    createShadowRenderPass();
    createShadowSamplers();
    createDepthCubemaps(depthFormat);
    createShadowPipeline();
}

ShadowPass::~ShadowPass() {
    cleanup();
}

void ShadowPass::cleanup() {
    // 必须等待设备空闲，确保 GPU 没有使用任何即将被销毁的资源
    vkDeviceWaitIdle(device);

    // 1. 销毁 Sampler
    if (shadowSampler) vkDestroySampler(device, shadowSampler, nullptr);

    // 2. 销毁 Pipeline 和 Layout
    if (shadowPipeline) vkDestroyPipeline(device, shadowPipeline, nullptr);
    if (shadowPipelineLayout) vkDestroyPipelineLayout(device, shadowPipelineLayout, nullptr);

    // 3. 销毁 RenderPass
    if (shadowRenderPass) vkDestroyRenderPass(device, shadowRenderPass, nullptr);

    // 4. 销毁 Depth Cubemaps 资源 (4 个光源)
    for (auto& map : shadowMaps) {
        // 1. 销毁 Framebuffers (必须首先销毁)
        for (auto& fb : map.framebuffers) {
            if (fb) vkDestroyFramebuffer(device, fb, nullptr);
        }

        // 2. 【关键修改】销毁 Layer Views (现在是安全的，因为 Framebuffer 已经销毁了)
        for (auto& layerView : map.layerViews) {
            if (layerView) vkDestroyImageView(device, layerView, nullptr);
        }

        // 3. 销毁主 Image View (用于采样的 Cubemap View)
        if (map.imageView) vkDestroyImageView(device, map.imageView, nullptr);

        // 4. 销毁 Image & Memory
        if (map.image) vkDestroyImage(device, map.image, nullptr);
        if (map.memory) vkFreeMemory(device, map.memory, nullptr);
    }
}


void ShadowPass::createShadowRenderPass() {
    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = depthFormat;
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    // 关键：转为可采样布局 (用于主 PBR Pass)
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    VkAttachmentReference depthAttachmentRef{};
    depthAttachmentRef.attachment = 0;
    depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    // 子通道描述 (没有颜色附件)
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 0;
    subpass.pDepthStencilAttachment = &depthAttachmentRef;

    // 子通道依赖：确保渲染完成后布局转换完成
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    dependency.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    VkSubpassDependency dependency2{};
    dependency2.srcSubpass = 0;
    dependency2.dstSubpass = VK_SUBPASS_EXTERNAL;
    dependency2.srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependency2.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependency2.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependency2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    std::array<VkSubpassDependency, 2> dependencies = { dependency, dependency2 };

    // 创建 RenderPass
    VkRenderPassCreateInfo renderPassInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    renderPassInfo.attachmentCount = 1;
    renderPassInfo.pAttachments = &depthAttachment;
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
    renderPassInfo.pDependencies = dependencies.data();


    if (vkCreateRenderPass(device, &renderPassInfo, nullptr, &shadowRenderPass) != VK_SUCCESS) {
        throw std::runtime_error("failed to create shadow render pass!");
    }
}


void ShadowPass::createShadowPipeline() {
    // 1. Shaders (假设文件名为 shadow.vert.spv 和 shadow.frag.spv)
    auto vertCode = deviceHelper.readFile("shaders/shadow.vert.spv");
    auto fragCode = deviceHelper.readFile("shaders/shadow.frag.spv");

    VkShaderModule vertModule = deviceHelper.createShaderModule(vertCode);
    VkShaderModule fragModule = deviceHelper.createShaderModule(fragCode);

    VkPipelineShaderStageCreateInfo vertShaderStageInfo{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    vertShaderStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertShaderStageInfo.module = vertModule;
    vertShaderStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo fragShaderStageInfo{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    fragShaderStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragShaderStageInfo.module = fragModule;
    fragShaderStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo shaderStages[] = { vertShaderStageInfo, fragShaderStageInfo };

    // 2. Vertex Input (复用主 Pipeline 的 Vertex 结构)
    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInputInfo{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_INFO };
    vertexInputInfo.vertexBindingDescriptionCount = 1;
    vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributeDescriptions.size());
    vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
    vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

    // 3. Input Assembly
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_INFO };
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    // 4. Viewport/Scissor (动态设置)
    std::vector<VkDynamicState> dynamicStates = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS }; // 深度偏移也设置为动态
    VkPipelineDynamicStateCreateInfo dynamicState{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkPipelineViewportStateCreateInfo viewportState{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    // 5. Rasterizer (剔除正面 + 深度偏移)
    VkPipelineRasterizationStateCreateInfo rasterizer{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_FRONT_BIT; // 【关键】正面剔除：减少自阴影 (Shadow Acne)
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_TRUE;
    // 不在这里设置具体偏移值，因为是动态设置

    // 6. Multisampling (不需要)
    VkPipelineMultisampleStateCreateInfo multisampling{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // 7. Depth Stencil
    VkPipelineDepthStencilStateCreateInfo depthStencil{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_INFO };
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;

    // 8. Color Blending (禁用颜色写入)
    VkPipelineColorBlendStateCreateInfo colorBlending{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    colorBlending.attachmentCount = 0;

    // 9. Pipeline Layout (Push Constants for Model and Light VP Matrix)
    // Size: 4x4 mat (Model) + 4x4 mat (Light VP) = 128 bytes
    VkPushConstantRange pushConstantRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4) * 2 };
    VkPipelineLayoutCreateInfo pipelineLayoutInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pipelineLayoutInfo.setLayoutCount = 0;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    VK_CHECK(vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &shadowPipelineLayout));

    // 10. 创建 Pipeline
    VkGraphicsPipelineCreateInfo pipelineInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = shaderStages;
    pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = shadowPipelineLayout;
    pipelineInfo.renderPass = shadowRenderPass;
    pipelineInfo.subpass = 0;

    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &shadowPipeline));

    // 清理 Shader 模块
    vkDestroyShaderModule(device, fragModule, nullptr);
    vkDestroyShaderModule(device, vertModule, nullptr);
}

// ----------------------------------------------------------------------
// Step 2: createDepthCubemaps (资源创建)
// ----------------------------------------------------------------------

void ShadowPass::createDepthCubemaps(VkFormat depthFormat) {
    for (uint32_t i = 0; i < SHADOW_LIGHT_COUNT; i++) {
        ShadowMap& shadowMap = shadowMaps[i];

        // 1. 创建 Image (用于存储深度)
        VkImageCreateInfo imageCI{};
        imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageCI.imageType = VK_IMAGE_TYPE_2D;
        imageCI.format = depthFormat;
        imageCI.extent = { SHADOW_DIM, SHADOW_DIM, 1 };
        imageCI.mipLevels = 1;
        imageCI.arrayLayers = 6;
        imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
        imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageCI.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageCI.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

        VK_CHECK(vkCreateImage(device, &imageCI, nullptr, &shadowMap.image));

        // 2. 分配内存
        VkMemoryRequirements memReqs;
        vkGetImageMemoryRequirements(device, shadowMap.image, &memReqs);
        VkMemoryAllocateInfo memAllocInfo{};
        memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        memAllocInfo.allocationSize = memReqs.size;
        // 假设 deviceHelper 提供了 findMemoryType 函数
        memAllocInfo.memoryTypeIndex = deviceHelper.findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VK_CHECK(vkAllocateMemory(device, &memAllocInfo, nullptr, &shadowMap.memory));
        VK_CHECK(vkBindImageMemory(device, shadowMap.image, shadowMap.memory, 0));

        // 3. 创建 Image View (用于采样)
        VkImageViewCreateInfo viewCI{};
        viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewCI.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
        viewCI.format = depthFormat;
        viewCI.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6 };
        viewCI.image = shadowMap.image;
        VK_CHECK(vkCreateImageView(device, &viewCI, nullptr, &shadowMap.imageView));

        // 4. 创建 Framebuffers (6 个面)
        for (uint32_t j = 0; j < 6; j++) {
            // 需要创建临时的 Layer View
            VkImageViewCreateInfo fbViewCI{};
            fbViewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            fbViewCI.viewType = VK_IMAGE_VIEW_TYPE_2D;
            fbViewCI.format = depthFormat;
            fbViewCI.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, j, 1 };
            fbViewCI.image = shadowMap.image;

            VkImageView fbView;
            VK_CHECK(vkCreateImageView(device, &fbViewCI, nullptr, &fbView));

            shadowMap.layerViews[j] = fbView;

            // Framebuffer
            VkFramebufferCreateInfo fbCI{};
            fbCI.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbCI.renderPass = shadowRenderPass;
            fbCI.attachmentCount = 1;
            fbCI.pAttachments = &fbView; // 只绑定深度附件
            fbCI.width = SHADOW_DIM;
            fbCI.height = SHADOW_DIM;
            fbCI.layers = 1;

            VK_CHECK(vkCreateFramebuffer(device, &fbCI, nullptr, &shadowMap.framebuffers[j]));。
        }
    }
}

// ----------------------------------------------------------------------
// Step 2.1: createShadowSamplers
// ----------------------------------------------------------------------

void ShadowPass::createShadowSamplers() {
    VkSamplerCreateInfo samplerCI{};
    samplerCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCI.magFilter = VK_FILTER_LINEAR;
    samplerCI.minFilter = VK_FILTER_LINEAR;
    samplerCI.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST; // 不需要 Mipmap
    samplerCI.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.minLod = 0.0f;
    samplerCI.maxLod = 1.0f;

    // 关键：开启深度比较模式 (用于阴影测试)
    samplerCI.compareEnable = VK_TRUE;
    samplerCI.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VK_CHECK(vkCreateSampler(device, &samplerCI, nullptr, &shadowSampler));
}


// Placeholder for render function (Step 3)
void ShadowPass::renderShadowMaps(VkCommandBuffer cmd,
    const glm::mat4& modelMatrix,
    VkBuffer cubeVertexBuffer,
    VkBuffer cubeIndexBuffer,
    uint32_t cubeIndexCount,
    const glm::vec4 lightPositions[SHADOW_LIGHT_COUNT]) {
    // Implementation to follow in Step 3
}