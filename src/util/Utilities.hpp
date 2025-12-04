#pragma once

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/hash.hpp>

#include <vector>
#include <string>
#include <optional>
#include <array>
#include <fstream>

const uint32_t WIDTH = 1600;
const uint32_t HEIGHT = 1200;
const int MAX_FRAMES_IN_FLIGHT = 2;

// 顶点结构体定义
struct Vertex {
    glm::vec3 pos;
    glm::vec3 color;
    glm::vec2 texCoord;
    glm::vec3 normal;
    glm::vec3 tangent;

    static VkVertexInputBindingDescription getBindingDescription();
    static std::array<VkVertexInputAttributeDescription, 5> getAttributeDescriptions();
    bool operator==(const Vertex& other) const;
};

// 哈希函数，用于 unordered_map
namespace std {
    template<> struct hash<Vertex> {
        size_t operator()(Vertex const& vertex) const {
            return ((hash<glm::vec3>()(vertex.pos) ^ (hash<glm::vec3>()(vertex.color) << 1)) >> 1) ^ (hash<glm::vec2>()(vertex.texCoord) << 1);
        }
    };
}

struct PointLight {
    alignas(16) glm::vec4 position;
    alignas(16) glm::vec4 color;
};

// Uniform Buffer 对象
struct UniformBufferObject {
    //alignas(16) glm::mat4 model;
    alignas(16) glm::mat4 view;
    alignas(16) glm::mat4 proj;
    alignas(16) glm::vec3 camPos;   // 相机位置 (用于计算视线方向 V)
    float _pad;

    PointLight lights[4];

    alignas(4) float roughness;
    alignas(4) float metallic;
    alignas(4) float ao;

    alignas(4) int useAlbedoMap;
    alignas(4) int useNormalMap;
    alignas(4) int useMetallicMap;
    alignas(4) int useRoughnessMap;
    alignas(4) int useAoMap;

    alignas(4) int useIBLLighting;
};

struct ShadowUniforms {
    glm::mat4 shadowMatrices[6]; // 6 个面的 VP 矩阵
    glm::vec4 lightPos;          // .xyz = 光源位置, .w = 远平面距离 (far plane)
};

// 队列家族索引
struct QueueFamilyIndices {
    std::optional<uint32_t> graphicsFamily;
    std::optional<uint32_t> presentFamily;
    bool isComplete();
};

// 交换链支持详情
struct SwapChainSupportDetails {
    VkSurfaceCapabilitiesKHR capabilities;
    std::vector<VkSurfaceFormatKHR> formats;
    std::vector<VkPresentModeKHR> presentModes;
};

// 文件读取工具函数
std::vector<char> readFile(const std::string& filename);