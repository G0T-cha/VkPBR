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

    bool useAlbedoMap = true;
    bool useNormalMap = false;
    bool useMetallicMap = false;
    bool useRoughnessMap = false;
    bool useAoMap = false;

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
    void createTextureImage();
    void createTextureImageView();
    void createTextureSampler();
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
};