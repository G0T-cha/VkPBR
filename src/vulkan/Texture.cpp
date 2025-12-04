#include "vulkan/Texture.hpp"
#include <stdexcept>
#include <cmath>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h> 
#include <iostream>

Texture::Texture(VulkanBase& helper, const std::string& path) : deviceHelper(helper) {
    createTextureImage(path);
    createTextureImageView();
    createTextureSampler();
}

Texture::Texture(VulkanBase& helper, const void* buffer, size_t bufferSize) : deviceHelper(helper) {
    createTextureImageFromMemory(buffer, bufferSize);
    createTextureImageView();
    createTextureSampler();
}

// 3. 【新增】从原始像素 (Raw Pixels)
Texture::Texture(VulkanBase& helper, void* pixels, int w, int h, VkFormat format) : deviceHelper(helper) {
    width = w;
    height = h;
    imageFormat = format;

    // 计算图像大小 (假设紧凑排列)
    VkDeviceSize size = width * height * 4; // 默认 RGBA 8bit
    if (format == VK_FORMAT_R32G32B32A32_SFLOAT) size *= 4; // float 类型

    // 直接调用通用函数上传
    createVulkanImage(pixels, size);

    createTextureImageView();
    createTextureSampler();
}

Texture::~Texture() {
    vkDestroySampler(deviceHelper.device, sampler, nullptr);
    vkDestroyImageView(deviceHelper.device, imageView, nullptr);
    vkDestroyImage(deviceHelper.device, image, nullptr);
    vkFreeMemory(deviceHelper.device, imageMemory, nullptr);
}

void Texture::createVulkanImage(void* pixels, VkDeviceSize imageSize) {
    mipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(width, height)))) + 1;

    // 1. 创建 Staging Buffer (CPU 可见)
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    deviceHelper.createBuffer(imageSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        stagingBuffer, stagingBufferMemory);

    // 2. 拷贝数据到 Staging Buffer
    void* data;
    vkMapMemory(deviceHelper.device, stagingBufferMemory, 0, imageSize, 0, &data);
    memcpy(data, pixels, static_cast<size_t>(imageSize));
    vkUnmapMemory(deviceHelper.device, stagingBufferMemory);

    // 3. 创建 GPU Image
    deviceHelper.createImage(width, height, mipLevels, VK_SAMPLE_COUNT_1_BIT, imageFormat,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        image, imageMemory);

    // 4. 转换布局: Undefined -> Transfer Dst
    deviceHelper.transitionImageLayout(image, imageFormat, VK_IMAGE_LAYOUT_UNDEFINED,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels);

    // 5. 拷贝 Buffer 到 Image
    deviceHelper.copyBufferToImage(stagingBuffer, image, static_cast<uint32_t>(width), static_cast<uint32_t>(height));

    // 6. 清理 Staging Buffer
    vkDestroyBuffer(deviceHelper.device, stagingBuffer, nullptr);
    vkFreeMemory(deviceHelper.device, stagingBufferMemory, nullptr);

    // 7. 生成 Mipmaps (会自动转换布局为 Shader Read Only)
    deviceHelper.generateMipmaps(image, imageFormat, width, height, mipLevels);
}

void Texture::createTextureImage(const std::string& path) {
    bool isHDR = false;
    if (path.length() >= 4) {
        std::string ext = path.substr(path.length() - 4);
        if (ext == ".hdr" || ext == ".HDR") isHDR = true;
    }

    void* pixels = nullptr;
    VkDeviceSize imageSize = 0;

    // 使用 stbi_load 加载文件
    if (isHDR) {
        imageFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
        pixels = (void*)stbi_loadf(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);
        if (pixels) imageSize = width * height * 4 * sizeof(float);
    }
    else {
        imageFormat = VK_FORMAT_R8G8B8A8_SRGB;
        pixels = (void*)stbi_load(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);
        if (pixels) imageSize = width * height * 4;
    }

    if (!pixels) throw std::runtime_error("failed to load texture image: " + path);

    createVulkanImage(pixels, imageSize);
    stbi_image_free(pixels);
}

void Texture::createTextureImageFromMemory(const void* buffer, size_t bufferSize) {
    bool isHDR = stbi_is_hdr_from_memory((const stbi_uc*)buffer, (int)bufferSize);

    void* pixels = nullptr;
    VkDeviceSize imageSize = 0;

    // 使用 stbi_load_from_memory 加载内存数据
    if (isHDR) {
        imageFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
        pixels = (void*)stbi_loadf_from_memory((const stbi_uc*)buffer, (int)bufferSize, &width, &height, &channels, STBI_rgb_alpha);
        if (pixels) imageSize = width * height * 4 * sizeof(float);
    }
    else {
        imageFormat = VK_FORMAT_R8G8B8A8_SRGB;
        pixels = (void*)stbi_load_from_memory((const stbi_uc*)buffer, (int)bufferSize, &width, &height, &channels, STBI_rgb_alpha);
        if (pixels) imageSize = width * height * 4;
    }

    if (!pixels) throw std::runtime_error("failed to load texture image from memory!");

    createVulkanImage(pixels, imageSize);
    stbi_image_free(pixels);
}

void Texture::createTextureImageView() {
    imageView = deviceHelper.createImageView(image, imageFormat, VK_IMAGE_ASPECT_COLOR_BIT, mipLevels);
}

void Texture::createTextureSampler() {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(deviceHelper.physicalDevice, &properties);
    VkSamplerCreateInfo samplerInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.anisotropyEnable = VK_TRUE;
    samplerInfo.maxAnisotropy = properties.limits.maxSamplerAnisotropy;
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = static_cast<float>(mipLevels);
    samplerInfo.mipLodBias = 0.0f;

    if (vkCreateSampler(deviceHelper.device, &samplerInfo, nullptr, &sampler) != VK_SUCCESS) throw std::runtime_error("failed to create texture sampler!");
}