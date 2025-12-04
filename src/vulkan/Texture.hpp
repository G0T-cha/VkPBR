#pragma once
#include "VulkanBase.hpp"
#include <string>

class Texture {
public:
    Texture(VulkanBase& deviceHelper, const std::string& path);
    Texture(VulkanBase& deviceHelper, const void* buffer, size_t bufferSize);
    Texture(VulkanBase& deviceHelper, void* pixels, int w, int h, VkFormat format);
    ~Texture();

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    VkImageView getImageView() const { return imageView; }
    VkSampler getSampler() const { return sampler; }

private:
    VulkanBase& deviceHelper;
    VkImage image;
    VkDeviceMemory imageMemory;
    VkImageView imageView;
    VkSampler sampler;
    uint32_t mipLevels;
    int width, height, channels;

    VkFormat imageFormat;

    void createTextureImage(const std::string& path);
    // 【新增】从内存加载逻辑
    void createTextureImageFromMemory(const void* buffer, size_t bufferSize);
    // 【新增】核心通用函数：负责创建 Buffer、Image 并上传数据
    void createVulkanImage(void* pixels, VkDeviceSize imageSize);


    void createTextureImageView();
    void createTextureSampler();
};