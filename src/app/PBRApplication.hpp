#pragma once
#include "vulkan/VulkanBase.hpp"
#include "vulkan/SwapChain.hpp"
#include "vulkan/Texture.hpp"
#include "app/Camera.hpp"
#include <vector>
#include <string>
#include <filesystem>
#include <memory>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_glfw.h"
#include "imgui/imgui_impl_vulkan.h"

class PBRApplication : public VulkanBase {
public:
    void run();
    Camera camera{ glm::vec3(0.0f, 2.0f, 3.0f), glm::vec3(0.0f, 1.0f, 0.0f), -90.0f, -30.0f };
    float deltaTime = 0.0f;
    float lastFrameTime = 0.0f;

    float roughness = 0.5f;
    float metallic = 0.1f;
    float ao = 1.0f;

    float lightIntensity = 300.0f;
    glm::vec3 pointLightColors[4] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
        {1.0f, 1.0f, 1.0f}
    };
    glm::vec4 pointLightPositions[4]{};
    bool pointLightOn[4] = { true, false, false, false };

    bool useAlbedoMap = true;
    bool useNormalMap = false;
    bool useMetallicMap = false;
    bool useRoughnessMap = false;
    bool useAoMap = false;
    bool autoRotate = false; 
    bool showSkybox = false;
    bool useIBLLighting = true;

    char texturePathBuffer[256] = "textures/viking_room.png";
private:
    void initVulkan();
    void mainLoop();
    void cleanup();

    // Core render loop functions
    void drawFrame();
    void recreateSwapChain();
    void cleanupSwapChain();

    // 输入处理函数
	void processInput(GLFWwindow* window);

    // Resize callback
    static void framebufferResizeCallback(GLFWwindow* window, int width, int height);
    bool framebufferResized = false;

    // Initialization helpers
    void createRenderPass();
    void createDescriptorSetLayout();
    void createGraphicsPipeline();
    void createColorResources();
    void createDepthResources();
    void loadModel();
    void createVertexBuffer();
    void createIndexBuffer();
    void createUniformBuffers();
    void createDescriptorPool();
    void createDescriptorSets();
    void createCommandBuffers();
    void createSyncObjects();
    void updateUniformBuffer(uint32_t currentImage);
    void recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex);
    

    // Resource helpers
    VkShaderModule createShaderModule(const std::vector<char>& code);
    VkFormat findDepthFormat();
    VkFormat findSupportedFormat(const std::vector<VkFormat>& candidates, VkImageTiling tiling, VkFormatFeatureFlags features);

    // Members
    std::unique_ptr<SwapChain> swapChainObj;

    VkRenderPass renderPass;
    VkDescriptorSetLayout descriptorSetLayout;
    VkPipelineLayout pipelineLayout;
    VkPipeline graphicsPipeline;

    // Resources
    VkImage colorImage;
    VkDeviceMemory colorImageMemory;
    VkImageView colorImageView;

    VkImage depthImage;
    VkDeviceMemory depthImageMemory;
    VkImageView depthImageView;

    uint32_t mipLevels;
    VkImage textureImage;
    VkDeviceMemory textureImageMemory;
    VkImageView textureImageView;
    VkSampler textureSampler;

    std::unique_ptr<Texture> albedoTexture;
    std::unique_ptr<Texture> normalTexture;
    std::unique_ptr<Texture> metallicTexture;
    std::unique_ptr<Texture> roughnessTexture;
    std::unique_ptr<Texture> aoTexture;

    std::unique_ptr<Texture> dummyTexture;

    std::unique_ptr<Texture> hdrTexture;

    void loadTexture(const std::string& path, std::unique_ptr<Texture>& targetPtr, int binding);

    // Data
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    VkBuffer vertexBuffer;
    VkDeviceMemory vertexBufferMemory;
    VkBuffer indexBuffer;
    VkDeviceMemory indexBufferMemory;

    std::vector<VkBuffer> uniformBuffers;
    std::vector<VkDeviceMemory> uniformBuffersMemory;
    std::vector<void*> uniformBuffersMapped;

    VkDescriptorPool descriptorPool;
    std::vector<VkDescriptorSet> descriptorSets;
    std::vector<VkCommandBuffer> commandBuffers;

    // Sync
    std::vector<VkSemaphore> imageAvailableSemaphores;
    std::vector<VkSemaphore> renderFinishedSemaphores;
    std::vector<VkFence> inFlightFences;
    uint32_t currentFrame = 0;

    VkDescriptorPool imguiPool;
    void initImGui();
    void drawImGui();

    std::vector<std::string> textureFileList;
    int selectedTextureIndex = -1;
    void scanTexturesDirectory();

    // 立方体资源
    std::vector<Vertex> cubeVertices;
    std::vector<uint32_t> cubeIndices;

    VkBuffer cubeVertexBuffer;
    VkDeviceMemory cubeVertexBufferMemory;
    VkBuffer cubeIndexBuffer;
    VkDeviceMemory cubeIndexBufferMemory;

    void createCube();

    VkImage envCubemapImage = VK_NULL_HANDLE;
    VkDeviceMemory envCubemapImageMemory = VK_NULL_HANDLE;
    VkImageView envCubemapImageView = VK_NULL_HANDLE;
    VkSampler envCubemapSampler = VK_NULL_HANDLE;

    VkImage irradianceCubeImage = VK_NULL_HANDLE;
    VkDeviceMemory irradianceCubeImageMemory = VK_NULL_HANDLE;
    VkImageView irradianceCubeImageView = VK_NULL_HANDLE;
    VkSampler irradianceCubeSampler = VK_NULL_HANDLE;

    void generateIrradianceCube();

    VkImage prefilterCubeImage = VK_NULL_HANDLE;
    VkDeviceMemory prefilterCubeImageMemory = VK_NULL_HANDLE;
    VkImageView prefilterCubeImageView = VK_NULL_HANDLE;
    VkSampler prefilterCubeSampler = VK_NULL_HANDLE;

    void generatePrefilteredCube();

    VkImage brdfLUTImage = VK_NULL_HANDLE;
    VkDeviceMemory brdfLUTImageMemory = VK_NULL_HANDLE;
    VkImageView brdfLUTImageView = VK_NULL_HANDLE;
    VkSampler brdfLUTSampler = VK_NULL_HANDLE;

    void generateBRDFLUT();

    void convertHDRToCubemap();

    VkPipeline skyboxPipeline;
    VkPipelineLayout skyboxPipelineLayout;
    VkDescriptorSetLayout skyboxDescriptorSetLayout;
    // 只需要一个，因为它不依赖每帧变化的 UBO
    VkDescriptorSet skyboxDescriptorSet;

    void createSkyboxPipeline();
    void createSkyboxDescriptorSet();

    void setupIBL(const std::string& hdrPath);
    void cleanupIBLResources();

    VkImage pointShadowImage;        // 存储线性距离 (Color Attachment)
    VkDeviceMemory pointShadowImageMemory;
    VkImageView pointShadowImageView; // 用于 Shader 采样 (SRV)
    VkSampler pointShadowSampler;

    VkImage pointShadowDepthImage;   // 深度缓冲 (Depth Attachment)
    VkDeviceMemory pointShadowDepthImageMemory;
    VkImageView pointShadowDepthImageView; // 作为 Framebuffer 的深度附件

    const uint32_t POINT_SHADOW_DIM = 1024; // 分辨率

    void createPointShadowResources();

    VkRenderPass pointShadowRenderPass;
    VkFramebuffer pointShadowFramebuffer; // 一个 Framebuffer 包含 6 层

    VkDescriptorSetLayout pointShadowDescriptorSetLayout; // 对应 Geometry Shader 的 UBO
    VkPipelineLayout pointShadowPipelineLayout;
    VkPipeline pointShadowPipeline;

    // 初始化函数
    void createPointShadowRenderPass();
    void createPointShadowFramebuffer();
    void createPointShadowPipeline();

    // --- 阴影数据资源 ---
    std::vector<VkBuffer> pointShadowUniformBuffers;
    std::vector<VkDeviceMemory> pointShadowUniformBuffersMemory;
    std::vector<void*> pointShadowUniformBuffersMapped;

    VkDescriptorPool pointShadowDescriptorPool; // 建议单独创建一个池，避免干扰主流程
    std::vector<VkDescriptorSet> pointShadowDescriptorSets;

    // 初始化函数
    void createPointShadowUniformBuffers();
    void createPointShadowDescriptorPool();
    void createPointShadowDescriptorSets();

    // 更新函数 (每帧调用)
    void updatePointShadowUniformBuffer(uint32_t currentImage);
};