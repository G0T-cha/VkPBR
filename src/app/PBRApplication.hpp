#pragma once
#include "vulkan/VulkanBase.hpp"
#include "vulkan/SwapChain.hpp"
#include "vulkan/Texture.hpp"
#include "app/Camera.hpp"
#include <vector>
#include <string>
#include <filesystem>
#include <memory>
#include "tiny_gltf.h"


#include "imgui/imgui.h"
#include "imgui/imgui_impl_glfw.h"
#include "imgui/imgui_impl_vulkan.h"

struct Node;

enum AlphaMode {
    ALPHAMODE_OPAQUE, // 不透明 (车身)
    ALPHAMODE_MASK,   // 镂空 (树叶)
    ALPHAMODE_BLEND   // 半透明 (玻璃)
};

struct PBRMaterial {
    std::string name;

    // 参数因子 (Factors)
    glm::vec4 baseColorFactor = glm::vec4(1.0f);
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    float occlusionStrength = 1.0f;

    // 纹理指针 (不拥有资源，仅引用)
    Texture* baseColorTexture = nullptr;
    Texture* metallicRoughnessTexture = nullptr; // B=Metallic, G=Roughness
    Texture* normalTexture = nullptr;
    Texture* occlusionTexture = nullptr;
    Texture* emissiveTexture = nullptr;

    bool useMetallicMap = true;
    bool useRoughnessMap = true;
    bool useNormalMap = true;
    bool useOcclusionMap = true;

    // 对应的描述符集 (每帧一个，用于绑定到 Shader)
    // 注意：需要根据你的 MAX_FRAMES_IN_FLIGHT 调整，这里简化为一个成员，实际可能需要 std::vector
    std::vector<VkDescriptorSet> descriptorSets;

    AlphaMode alphaMode = ALPHAMODE_OPAQUE;
};

// 2. 图元 (Primitive): 渲染的最小单元
// 它记录了 drawIndexed 需要的参数
struct Primitive {
    uint32_t firstIndex;
    uint32_t indexCount;
    int32_t materialIndex; // 指向全局 materials 数组的索引
};

// 3. 网格 (Mesh): 包含一个或多个图元
struct Mesh {
    std::vector<Primitive> primitives;
    std::string name;
};

// 4. 节点 (Node): 场景层级结构
struct Node {
    Node* parent = nullptr;
    std::vector<Node*> children;

    glm::mat4 matrix = glm::mat4(1.0f); // 局部变换矩阵 (Local Transform)
    Mesh* mesh = nullptr;               // 该节点引用的网格 (可为空)

    std::string name;
    int32_t index; // 在 glTF nodes 数组中的索引

    // 辅助函数：获取该节点的全局变换矩阵 (递归累乘父节点矩阵)
    glm::mat4 getGlobalMatrix() {
        glm::mat4 m = matrix;
        Node* p = parent;
        while (p) {
            m = p->matrix * m;
            p = p->parent;
        }
        return m;
    }
};

class PBRApplication : public VulkanBase {
public:
    void run();
    Camera camera{ glm::vec3(0.0f, 7.0f, 8.0f), glm::vec3(0.0f, 1.0f, 0.0f), -90.0f, -40.0f };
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
    bool pointLightOn[4] = { false, false, false, true };

    bool useAlbedoMap = true;
    bool useNormalMap = false;
    bool useMetallicMap = false;
    bool useRoughnessMap = false;
    bool useAoMap = false;
    bool autoRotate = false; 
    bool showSkybox = true;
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
    int selectedMatIndex = -1;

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


    static const int MAX_LIGHTS = 4; // 支持的光源数量

    // --- 1. Color Attachments (改为数组) ---
    // 存储线性距离 (R32 Float)
    std::array<VkImage, MAX_LIGHTS> pointShadowImages;
    std::array<VkDeviceMemory, MAX_LIGHTS> pointShadowImagesMemory;
    std::array<VkImageView, MAX_LIGHTS> pointShadowImageViews;

    // 采样器 (Sampler) 可以共用一个，不需要数组
    VkSampler pointShadowSampler;

    // --- 2. Depth Attachments (改为数组) ---
    // 深度缓冲 (D32)
    std::array<VkImage, MAX_LIGHTS> pointShadowDepthImages;
    std::array<VkDeviceMemory, MAX_LIGHTS> pointShadowDepthImagesMemory;
    std::array<VkImageView, MAX_LIGHTS> pointShadowDepthImageViews;

    const uint32_t POINT_SHADOW_DIM = 1024; // 分辨率

    void createPointShadowResources();

    VkRenderPass pointShadowRenderPass;
    std::array<VkFramebuffer, MAX_LIGHTS> pointShadowFramebuffers; // 一个 Framebuffer 包含 6 层

    VkDescriptorSetLayout pointShadowDescriptorSetLayout; // 对应 Geometry Shader 的 UBO
    VkPipelineLayout pointShadowPipelineLayout;
    VkPipeline pointShadowPipeline;

    // 初始化函数
    void createPointShadowRenderPass();
    void createPointShadowFramebuffer();
    void createPointShadowPipeline();

    // --- 阴影数据资源 ---
    std::vector<std::array<VkBuffer, MAX_LIGHTS>> pointShadowUniformBuffers;
    std::vector<std::array<VkDeviceMemory, MAX_LIGHTS>> pointShadowUniformBuffersMemory;
    std::vector<std::array<void*, MAX_LIGHTS>> pointShadowUniformBuffersMapped;

    VkDescriptorPool pointShadowDescriptorPool; // 建议单独创建一个池，避免干扰主流程
    std::vector<std::array<VkDescriptorSet, MAX_LIGHTS>> pointShadowDescriptorSets;

    // 初始化函数
    void createPointShadowUniformBuffers();
    void createPointShadowDescriptorPool();
    void createPointShadowDescriptorSets();

    // 更新函数 (每帧调用)
    void updatePointShadowUniformBuffer(uint32_t currentImage);

    std::vector<std::unique_ptr<Texture>> loadedTextures;

    // 2. 所有材质
    std::vector<PBRMaterial> materials;

    // 3. 场景节点 (根节点列表)
    std::vector<Node*> nodes;

    // 4. 线性节点列表 (方便释放内存)
    std::vector<Node*> linearNodes;

    void loadNode(const tinygltf::Node& inputNode, const tinygltf::Model& inputModel, Node* parentNode, std::vector<uint32_t>& indexBuffer, std::vector<Vertex>& vertexBuffer);
    void loadGLTFFile(std::string filename);
    void loadGLTFMaterials(const tinygltf::Model& model);
    void createMaterialDescriptorSets(PBRMaterial& mat);
    void drawNode(VkCommandBuffer commandBuffer, Node* node, glm::mat4 accumulatedTransform, VkPipelineLayout currentPipelineLayout, bool bindMaterials, uint32_t firstSet = 0, int renderMode = 0);

    void reloadMaterialTexture(PBRMaterial& mat, Texture*& texPtr, std::string path, int binding);

};