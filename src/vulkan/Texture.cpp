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

Texture::~Texture() {
    vkDestroySampler(deviceHelper.device, sampler, nullptr);
    vkDestroyImageView(deviceHelper.device, imageView, nullptr);
    vkDestroyImage(deviceHelper.device, image, nullptr);
    vkFreeMemory(deviceHelper.device, imageMemory, nullptr);
}

void Texture::createTextureImage(const std::string& path) {
    bool isHDR = false;
    if (path.length() >= 4) {
        std::string ext = path.substr(path.length() - 4);
        if (ext == ".hdr" || ext == ".HDR") {
            isHDR = true;
        }
    }

    void* pixels = nullptr;
    VkDeviceSize imageSize = 0;

    // 2. 根据类型加载像素数据并设置格式
    if (isHDR) {
        // HDR: 加载为 float (32位浮点)
        imageFormat = VK_FORMAT_R32G32B32A32_SFLOAT;
        pixels = (void*)stbi_loadf(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);
        std::cout << "HDR Size: " << width << " x " << height << std::endl;
        if (pixels) {
            imageSize = width * height * 4 * sizeof(float);
        }
    }
    else {
        // 普通: 加载为 char (8位整数)
        imageFormat = VK_FORMAT_R8G8B8A8_SRGB;
        pixels = (void*)stbi_load(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);
        if (pixels) {
            imageSize = width * height * 4;
        }
    }

    if (!pixels) throw std::runtime_error("failed to load texture image: " + path);

    mipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(width, height)))) + 1;

    VkBuffer stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    deviceHelper.createBuffer(imageSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);

    void* data;
    vkMapMemory(deviceHelper.device, stagingBufferMemory, 0, imageSize, 0, &data);
    memcpy(data, pixels, static_cast<size_t>(imageSize));
    vkUnmapMemory(deviceHelper.device, stagingBufferMemory);
    stbi_image_free(pixels);

    // 3. 创建 Image (使用 imageFormat)
    deviceHelper.createImage(width, height, mipLevels, VK_SAMPLE_COUNT_1_BIT, imageFormat, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, image, imageMemory);

    // 4. 转换布局 (使用 imageFormat)
    deviceHelper.transitionImageLayout(image, imageFormat, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels);

    deviceHelper.copyBufferToImage(stagingBuffer, image, static_cast<uint32_t>(width), static_cast<uint32_t>(height));

    vkDestroyBuffer(deviceHelper.device, stagingBuffer, nullptr);
    vkFreeMemory(deviceHelper.device, stagingBufferMemory, nullptr);

    // 5. 生成 Mipmaps (使用 imageFormat)
    deviceHelper.generateMipmaps(image, imageFormat, width, height, mipLevels);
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