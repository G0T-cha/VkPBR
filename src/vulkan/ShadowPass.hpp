#pragma once
#include "VulkanBase.hpp"
#include <glm/glm.hpp>
#include <array>
#include <memory>

// 阴影系统常量
const uint32_t SHADOW_DIM = 1024; // 深度贴图分辨率
const uint32_t SHADOW_LIGHT_COUNT = 4; // 光源数量

// 单个光源的阴影资源 (Cubemap)
struct ShadowMap {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView imageView = VK_NULL_HANDLE; // 完整的 Cubemap 视图，用于采样

    // 6 个面的 Framebuffer , 用于渲染深度 
    VkFramebuffer framebuffers[6] = {};   //每个 Cubemap 的面的渲染目标，即帧缓冲
    VkImageView layerViews[6] = {};
};

class ShadowPass {
public:
    // 构造函数：需要传入 PBRApplication 的引用和深度格式
    ShadowPass(VulkanBase& deviceHelper, VkFormat depthFormat);
    ~ShadowPass();

    // 绘制阴影贴图的主循环 (将在 PBRApplication::drawFrame 中调用)
    void renderShadowMaps(VkCommandBuffer cmd,
        const glm::mat4& modelMatrix,
        VkBuffer cubeVertexBuffer,
        VkBuffer cubeIndexBuffer,
        uint32_t cubeIndexCount,
        const glm::vec4 lightPositions[SHADOW_LIGHT_COUNT]);

    // 获取采样器 (用于 PBR Shader)
    VkSampler getSampler() const { return shadowSampler; }

    // 获取所有 ImageView (用于 PBR Shader)
    const std::array<ShadowMap, SHADOW_LIGHT_COUNT>& getShadowMaps() const { return shadowMaps; }

private:
    VulkanBase& deviceHelper;
    VkDevice device;
    VkFormat depthFormat;

    // 阴影系统核心资源
    VkRenderPass shadowRenderPass;
    VkPipeline shadowPipeline;
    VkPipelineLayout shadowPipelineLayout;
    VkSampler shadowSampler;

    // 4 个光源的深度 Cubemap 集合
    std::array<ShadowMap, SHADOW_LIGHT_COUNT> shadowMaps;

    // 辅助函数
    void createShadowRenderPass();
    void createShadowSamplers();
    void createShadowPipeline();
    void createDepthCubemaps(VkFormat depthFormat);
    void cleanup();
};