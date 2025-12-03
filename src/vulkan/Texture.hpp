#pragma once
#include "VulkanBase.hpp"
#include <string>

class Texture {
public:
    Texture(VulkanBase& deviceHelper, const std::string& path);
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
    void createTextureImageView();
    void createTextureSampler();
};