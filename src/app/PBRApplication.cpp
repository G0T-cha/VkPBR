#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE_WRITE// 同上

#include "app/PBRApplication.hpp"
#include <tiny_obj_loader.h>

#include <glm/gtc/type_ptr.hpp>

#include <iostream>
#include <chrono>



struct MaterialPushConsts {
    glm::mat4 modelMatrix;      // 64
    glm::vec4 baseColorFactor;  // 16
    float metallicFactor;       // 4
    float roughnessFactor;      // 4
    float occlusionStrength;
    int useMetallicMap;         // 4
    int useRoughnessMap;        // 4
    int useNormalMap;           // 4
    int useOcclusionMap;        // 4
};



const std::string MODEL_PATH = "models/viking_room.obj";
const std::string TEXTURE_PATH = "textures/viking_room.png";

#define VK_CHECK(x) \
    do { \
        VkResult err = x; \
        if (err) { \
            throw std::runtime_error("Vulkan Error: " + std::to_string(err)); \
        } \
    } while (0)

// 窗口初始化-Vulkan初始化-渲染循环-资源销毁
void PBRApplication::run() {
    initWindow();
    // 注册回调函数
    glfwSetFramebufferSizeCallback(window, framebufferResizeCallback);
      
    initVulkan();
    mainLoop();
    cleanup();
}

void PBRApplication::initVulkan() {
    // 创建实例和设备等基础组件
    initVulkanBase(); // Init Instance, Device, etc.

    // 交换链：Vulkan与窗口系统的桥梁
    swapChainObj = std::make_unique<SwapChain>(physicalDevice, device, surface, window);
    swapChainObj->create();
    swapChainObj->createImageViews();

    // 定义接口，固化管线
    createDescriptorSetLayout();

    createPointShadowResources();
    createPointShadowRenderPass();
    createPointShadowFramebuffer(); // 依赖 RenderPass 和 Resources
    createPointShadowPipeline();    // 依赖 RenderPass

    createPointShadowUniformBuffers();
    createPointShadowDescriptorPool();
    createPointShadowDescriptorSets();

    // 渲染管线
    createRenderPass();

    createGraphicsPipeline();
    // 因为开启了 MSAA，不能直接画到交换链的图上。
    // 创建一张临时的、支持多重采样的图片。显卡先画到这里，再合并到屏幕上。
    createColorResources();
    // 创建一张深度图
    createDepthResources();
    // 将 RenderPass（逻辑流程）和 ImageViews（实际数据）绑定在一起
    // Attachment0->Color MSAA Image, Attachment1->Depth Image, Attachment2->Resolved Swap Chain Image
    swapChainObj->createFramebuffers(renderPass, colorImageView, depthImageView, msaaSamples);

    // 纹理与模型
    // textureObj = std::make_unique<Texture>(*this, TEXTURE_PATH);
    // loadModel();
    loadGLTFFile("models/future_car/scene.gltf");

    scanTexturesDirectory();
    dummyTexture = std::make_unique<Texture>(*this, TEXTURE_PATH);
    albedoTexture = std::make_unique<Texture>(*this, TEXTURE_PATH);

    createVertexBuffer();
    createIndexBuffer();   //索引缓冲区：复用顶点
    createCube();

    /*hdrTexture = std::make_unique<Texture>(*this, "textures/environment.hdr");
    convertHDRToCubemap();
    generateIrradianceCube();
    generatePrefilteredCube();
    generateBRDFLUT();
    createSkyboxPipeline();*/
    
    // 统一缓冲区（Uniform Buffers）、描述符池与描述符集
    createUniformBuffers();
    createDescriptorPool();

    createSkyboxPipeline();
    setupIBL("textures/environment.hdr");

    //createDescriptorSets();
    //createSkyboxDescriptorSet();
    createCommandBuffers();
    // 同步对象
    createSyncObjects();

    initImGui();
}

void PBRApplication::createCube() {
    // 标准单位立方体顶点 (位置 + 伪造的其他属性)
    // 8 个顶点不够，为了纹理贴图通常需要 24 个顶点，
    // 但对于 Cubemap 投影，我们只需要几何体形状，8 个顶点配合索引其实就够了。
    // 这里为了简单稳健，我们直接硬编码一个 36 个顶点的立方体 (三角形列表)，不使用索引(或者简单索引)。
    // 为了配合你现有的 createIndexBuffer，我们还是用“顶点+索引”的方式。

    // 简单的 8 顶点立方体
    cubeVertices = {
        // Pos
        {{-1.0f, -1.0f,  1.0f}, {}, {}, {}, {}}, // 0
        {{ 1.0f, -1.0f,  1.0f}, {}, {}, {}, {}}, // 1
        {{ 1.0f,  1.0f,  1.0f}, {}, {}, {}, {}}, // 2
        {{-1.0f,  1.0f,  1.0f}, {}, {}, {}, {}}, // 3
        {{-1.0f, -1.0f, -1.0f}, {}, {}, {}, {}}, // 4
        {{ 1.0f, -1.0f, -1.0f}, {}, {}, {}, {}}, // 5
        {{ 1.0f,  1.0f, -1.0f}, {}, {}, {}, {}}, // 6
        {{-1.0f,  1.0f, -1.0f}, {}, {}, {}, {}}  // 7
    };

    // 绘制 12 个三角形的索引
    cubeIndices = {
        // Front
        0, 1, 2, 2, 3, 0,
        // Back
        5, 4, 7, 7, 6, 5,
        // Left
        4, 0, 3, 3, 7, 4,
        // Right
        1, 5, 6, 6, 2, 1,
        // Top
        3, 2, 6, 6, 7, 3,
        // Bottom
        4, 5, 1, 1, 0, 4
    };

    // 复用现有的 helper 函数创建 Buffer
    VkDeviceSize vertexSize = sizeof(Vertex) * cubeVertices.size();
    VkDeviceSize indexSize = sizeof(uint32_t) * cubeIndices.size();

    // 1. Vertex Buffer
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    createBuffer(vertexSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        stagingBuffer, stagingBufferMemory);

    void* data;
    vkMapMemory(device, stagingBufferMemory, 0, vertexSize, 0, &data);
    memcpy(data, cubeVertices.data(), (size_t)vertexSize);
    vkUnmapMemory(device, stagingBufferMemory);

    createBuffer(vertexSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, cubeVertexBuffer, cubeVertexBufferMemory);
    copyBuffer(stagingBuffer, cubeVertexBuffer, vertexSize);
    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);

    // 2. Index Buffer
    createBuffer(indexSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        stagingBuffer, stagingBufferMemory);

    vkMapMemory(device, stagingBufferMemory, 0, indexSize, 0, &data);
    memcpy(data, cubeIndices.data(), (size_t)indexSize);
    vkUnmapMemory(device, stagingBufferMemory);

    createBuffer(indexSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, cubeIndexBuffer, cubeIndexBufferMemory);
    copyBuffer(stagingBuffer, cubeIndexBuffer, indexSize);
    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);
}

void PBRApplication::drawImGui() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    ImGui::Begin("PBR Material Editor");

    ImGui::Text("Texture Loader");
    // 添加一个刷新按钮，方便你在程序运行时把新图片扔进文件夹后能刷出来
    if (ImGui::Button("Refresh List")) {
        scanTexturesDirectory();
    }
    ImGui::SameLine();

    // 下拉框逻辑
    const char* previewValue = (selectedTextureIndex >= 0 && selectedTextureIndex < textureFileList.size())
        ? textureFileList[selectedTextureIndex].c_str()
        : "Select a texture...";

    if (ImGui::BeginCombo("File", previewValue)) {
        for (int i = 0; i < textureFileList.size(); i++) {
            const bool isSelected = (selectedTextureIndex == i);
            if (ImGui::Selectable(textureFileList[i].c_str(), isSelected)) {
                selectedTextureIndex = i;

                // 【关键】选中后，自动填入 texturePathBuffer
                // 这样下面的 Load 按钮逻辑都不用改，直接读取 buffer 即可
                memset(texturePathBuffer, 0, sizeof(texturePathBuffer));
                strncpy(texturePathBuffer, textureFileList[i].c_str(), sizeof(texturePathBuffer) - 1);
            }

            // 设置初始焦点
            if (isSelected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    // 显示当前选中的路径 (只读，方便确认)
    ImGui::TextDisabled("Selected: %s", texturePathBuffer);

    // 1. Albedo 开关
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Materials List", ImGuiTreeNodeFlags_DefaultOpen)) {

        // 1. 材质列表 (用于选择 selectedMatIndex)
        // ----------------------------------------------------
        ImGui::Text("Loaded Materials: %d", (int)materials.size());
        // 列表框高度
        if (ImGui::BeginListBox("##MatList", ImVec2(-FLT_MIN, 5 * ImGui::GetTextLineHeightWithSpacing()))) {
            for (int i = 0; i < materials.size(); i++) {
                const bool is_selected = (selectedMatIndex == i);
                // 如果材质没名字，这就给个默认名
                std::string display_name = materials[i].name.empty() ? ("Material " + std::to_string(i)) : materials[i].name;

                if (ImGui::Selectable(display_name.c_str(), is_selected)) {
                    selectedMatIndex = i; // 【这里更新选中项】
                }
                if (is_selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndListBox();
        }

        // 2. 材质详情编辑区 (你提供的代码放在这里)
        // ----------------------------------------------------
        if (selectedMatIndex >= 0 && selectedMatIndex < materials.size()) {
            PBRMaterial& mat = materials[selectedMatIndex];

            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "Editing: %s", mat.name.c_str());
            ImGui::TextDisabled("Load Source: %s", texturePathBuffer);

            // --- Base Color 控制 ---
            ImGui::ColorEdit4("Base Color", &mat.baseColorFactor.x);
            if (ImGui::Button("Load Albedo Map")) {
                reloadMaterialTexture(mat, mat.baseColorTexture, texturePathBuffer, 1);
                // 这里不需要开关，默认有图就用图
            }

            // ----------------------------------------------------
            // 这里是你提供的金属度/粗糙度控制代码
            // ----------------------------------------------------
            ImGui::Separator();

            // 1. 替换材质按钮
            if (ImGui::Button("Load Metal/Rough Map")) {
                // 加载新图 -> Binding 3 -> 自动开启开关
                reloadMaterialTexture(mat, mat.metallicRoughnessTexture, texturePathBuffer, 3);
                mat.useMetallicMap = true;
                mat.useRoughnessMap = true;
            }

            // 2. 开关控制 (允许用户强制关闭贴图效果)
            if (mat.metallicRoughnessTexture) {
                ImGui::Checkbox("Use Metal Map (B)", &mat.useMetallicMap);
            }
            else {
                ImGui::BeginDisabled();
                ImGui::Checkbox("No Map##Metal", &mat.useMetallicMap);
                ImGui::EndDisabled();
            }

            // 3. 数值滑块
            ImGui::SliderFloat("Metallic Factor", &mat.metallicFactor, 0.0f, 1.0f);

            // ----------------------------------------------------
            // 粗糙度控制区
            // ----------------------------------------------------
            ImGui::Separator();
            // (粗糙度共享上面的 Load 按钮，只需控制开关)
            if (mat.metallicRoughnessTexture) {
                ImGui::Checkbox("Use Rough Map (G)", &mat.useRoughnessMap);
            }
            else {
                ImGui::BeginDisabled();
                ImGui::Checkbox("No Map##Rough", &mat.useRoughnessMap);
                ImGui::EndDisabled();
            }
            ImGui::SliderFloat("Roughness Factor", &mat.roughnessFactor, 0.0f, 1.0f);

            // --- Normal 控制 ---
            ImGui::Separator();
            if (ImGui::Button("Load Normal Map")) {
                reloadMaterialTexture(mat, mat.normalTexture, texturePathBuffer, 2);
                mat.useNormalMap = true;
            }
            if (mat.normalTexture) {
                ImGui::Checkbox("Use Normal Map", &mat.useNormalMap);
            }

            if (ImGui::Button("Load Occlusion Map")) {
                reloadMaterialTexture(mat, mat.occlusionTexture, texturePathBuffer, 5); // Binding 5
                mat.useOcclusionMap = true;
            }
            if (mat.occlusionTexture) {
                ImGui::Checkbox("Use Occlusion", &mat.useOcclusionMap);
            }
            else {
                ImGui::BeginDisabled();
                ImGui::Checkbox("No Map##AO", &mat.useOcclusionMap);
                ImGui::EndDisabled();
            }
            ImGui::SliderFloat("AO Strength", &mat.occlusionStrength, 0.0f, 2.0f);
        }
    }

    // IBL 环境光控制
    ImGui::Separator();
    ImGui::Text("IBL Environment");

    // 场景背景开关 (Show Skybox)
    ImGui::Checkbox("Show Skybox (Background)", &showSkybox);

    // 物体照明开关 (Use IBL Lighting)
    ImGui::SameLine();
    ImGui::Checkbox("Use IBL Lighting (Effect)", &useIBLLighting);

    // Lighting (光照强度)
    ImGui::Separator();
    ImGui::Text("Lighting System");

    // 全局强度
    ImGui::SliderFloat("Global Intensity", &lightIntensity, 0.0f, 1000.0f);
    // 自动旋转开关
    ImGui::Checkbox("Auto Rotate Lights", &autoRotate);
    if (ImGui::TreeNode("Light Manager")) {
        for (int i = 0; i < 4; i++) {
            ImGui::PushID(i);

            // 显示标题
            ImGui::Text("Light %d", i);
            ImGui::SameLine();

            // 【新增】开关复选框 (直接放在标题旁边更紧凑)
            // 名字前加 ##i 是为了让 label 隐藏但 ID 唯一，或者直接叫 "On/Off"
            ImGui::Checkbox("On/Off", &pointLightOn[i]);

            // 颜色选择器
            ImGui::ColorEdit3("Color", &pointLightColors[i].x);

            // 位置控制 (保持不变)
            if (!autoRotate) {
                ImGui::DragFloat3("Position", &pointLightPositions[i].x, 0.1f);
            }
            else {
                float pos[3] = { pointLightPositions[i].x, pointLightPositions[i].y, pointLightPositions[i].z };
                ImGui::Text("Pos: (%.2f, %.2f, %.2f)", pos[0], pos[1], pos[2]);
            }

            ImGui::Separator();
            ImGui::PopID();
        }
        ImGui::TreePop();
    }

    ImGui::Separator();
    ImGui::Text("Application average %.3f ms/frame (%.1f FPS)",
        1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);

    ImGui::End();

    ImGui::Render();
}

void PBRApplication::mainLoop() {
    while (!glfwWindowShouldClose(window)) {
        float currentFrameTime = static_cast<float>(glfwGetTime());
        deltaTime = currentFrameTime - lastFrameTime;
        lastFrameTime = currentFrameTime;
        if (deltaTime > 0.1f) deltaTime = 0.1f;

        glfwPollEvents();

        processInput(window);

        drawFrame();
    }
    vkDeviceWaitIdle(device);
}

void PBRApplication::processInput(GLFWwindow* window) {
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        glfwSetWindowShouldClose(window, true);

    // 1. 位置移动 (WASD + Space/Shift)
    if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS)
        camera.processKeyboard(FORWARD, deltaTime);
    if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS)
        camera.processKeyboard(BACKWARD, deltaTime);
    if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS)
        camera.processKeyboard(LEFT, deltaTime);
    if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS)
        camera.processKeyboard(RIGHT, deltaTime);
    if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS)
        camera.processKeyboard(UP, deltaTime);
    if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS)
        camera.processKeyboard(DOWN, deltaTime);

    // 2. 视角旋转 (方向键)
    // 旋转速度：每秒转动 90 度
    float rotateSpeed = 90.0f * deltaTime;

    float yawOffset = 0.0f;
    float pitchOffset = 0.0f;

    if (glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS)
        yawOffset -= rotateSpeed;
    if (glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS)
        yawOffset += rotateSpeed;
    if (glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS)
        pitchOffset += rotateSpeed;
    if (glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS)
        pitchOffset -= rotateSpeed;

    // 只有当有按键按下时才调用更新
    if (yawOffset != 0.0f || pitchOffset != 0.0f) {
        camera.ProcessRotation(yawOffset, pitchOffset);
    }
}


void PBRApplication::updateUniformBuffer(uint32_t currentImage) {
    UniformBufferObject ubo{};

    // Model 矩阵：保持单位矩阵，让物体静止，我们移动相机
    glm::mat4 modelMatrix = glm::mat4(1.0f);
    modelMatrix = glm::rotate(modelMatrix, glm::radians(225.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    modelMatrix = glm::rotate(modelMatrix, glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));

    //ubo.model = modelMatrix;

    // View 矩阵：从 Camera 类获取！
    // 这行代码让你的 WASD 和 鼠标操作生效
    ubo.view = camera.GetViewMatrix();

    // Projection 矩阵
    ubo.proj = glm::perspective(glm::radians(camera.Zoom), swapChainObj->swapChainExtent.width / (float)swapChainObj->swapChainExtent.height, 0.1f, 100.0f);
    ubo.proj[1][1] *= -1; // Vulkan Y-flip

    // 相机位置：从 Camera 类获取！
    ubo.camPos = camera.Position;

    if (autoRotate) {
        float time = static_cast<float>(glfwGetTime());
        for (int i = 0; i < 4; i++) {
            float angle = time * 1.0f + i * (glm::two_pi<float>() / 4.0f);
            float radius = 10.0f;

            float x = cos(angle) * radius;
            float z = sin(angle) * radius;
            //float y = 2.0f + sin(time * 2.0f + i) * 0.5f;
            float y = 5.0f;

            pointLightPositions[i] = glm::vec4(x, y, z, 1.0f);
        }
    }
    else {
        float radius = 10.0f;
        float y = 5.0f; // 保持高度一致

        for (int i = 0; i < 4; i++) {
            float angle = i * (glm::two_pi<float>() / 4.0f);

            float x = cos(angle) * radius;
            float z = sin(angle) * radius;

            pointLightPositions[i] = glm::vec4(x, y, z, 1.0f);
        }
    }

    // 2. 将类成员变量的数据填入 UBO
    for (int i = 0; i < 4; i++) {
        ubo.lights[i].position = pointLightPositions[i];

        // 【修改】根据开关决定亮度
        // 如果开关打开，使用 (颜色 * 全局强度)
        // 如果开关关闭，直接设为 0 (黑色)
        if (pointLightOn[i]) {
            ubo.lights[i].color = glm::vec4(pointLightColors[i] * lightIntensity, 1.0f);
        }
        else {
            ubo.lights[i].color = glm::vec4(0.0f); // 关灯
        }
    }

    ubo.roughness = roughness;
    ubo.metallic = metallic;
    ubo.ao = ao;

    ubo.useAlbedoMap = useAlbedoMap ? 1 : 0;
    ubo.useNormalMap = useNormalMap ? 1 : 0;
    ubo.useMetallicMap = useMetallicMap ? 1 : 0;
    ubo.useRoughnessMap = useRoughnessMap ? 1 : 0;
    ubo.useAoMap = useAoMap ? 1 : 0;

    ubo.useIBLLighting = useIBLLighting ? 1 : 0;

    memcpy(uniformBuffersMapped[currentImage], &ubo, sizeof(ubo));
}

void PBRApplication::cleanup() {
    cleanupSwapChain();

    cleanupIBLResources();

    // 销毁 Skybox 相关的管线和布局
    if (skyboxPipeline) vkDestroyPipeline(device, skyboxPipeline, nullptr);
    if (skyboxPipelineLayout) vkDestroyPipelineLayout(device, skyboxPipelineLayout, nullptr);
    if (skyboxDescriptorSetLayout) vkDestroyDescriptorSetLayout(device, skyboxDescriptorSetLayout, nullptr);

    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    vkDestroyDescriptorPool(device, imguiPool, nullptr);

    /*vkDestroyImageView(device, brdfLUTImageView, nullptr);
    vkDestroySampler(device, brdfLUTSampler, nullptr);
    vkDestroyImage(device, brdfLUTImage, nullptr);
    vkFreeMemory(device, brdfLUTImageMemory, nullptr);

    vkDestroyImageView(device, irradianceCubeImageView, nullptr);
    vkDestroySampler(device, irradianceCubeSampler, nullptr);
    vkDestroyImage(device, irradianceCubeImage, nullptr);
    vkFreeMemory(device, irradianceCubeImageMemory, nullptr);

    vkDestroyImageView(device, prefilterCubeImageView, nullptr);
    vkDestroySampler(device, prefilterCubeSampler, nullptr);
    vkDestroyImage(device, prefilterCubeImage, nullptr);
    vkFreeMemory(device, prefilterCubeImageMemory, nullptr);*/

    vkDestroyPipeline(device, graphicsPipeline, nullptr);
    vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
    vkDestroyRenderPass(device, renderPass, nullptr);

    vkDestroySampler(device, pointShadowSampler, nullptr);

    for (int i = 0; i < MAX_LIGHTS; i++) {
        // Color Attachment
        if (pointShadowImageViews[i]) vkDestroyImageView(device, pointShadowImageViews[i], nullptr);
        if (pointShadowImages[i]) vkDestroyImage(device, pointShadowImages[i], nullptr);
        if (pointShadowImagesMemory[i]) vkFreeMemory(device, pointShadowImagesMemory[i], nullptr);

        // Depth Attachment
        if (pointShadowDepthImageViews[i]) vkDestroyImageView(device, pointShadowDepthImageViews[i], nullptr);
        if (pointShadowDepthImages[i]) vkDestroyImage(device, pointShadowDepthImages[i], nullptr);
        if (pointShadowDepthImagesMemory[i]) vkFreeMemory(device, pointShadowDepthImagesMemory[i], nullptr);

        // Framebuffer
        if (pointShadowFramebuffers[i]) vkDestroyFramebuffer(device, pointShadowFramebuffers[i], nullptr);
    }

    /*vkDestroyPipeline(device, skyboxPipeline, nullptr);
    vkDestroyPipelineLayout(device, skyboxPipelineLayout, nullptr);
    vkDestroyDescriptorSetLayout(device, skyboxDescriptorSetLayout, nullptr);*/

    /*vkDestroyImageView(device, envCubemapImageView, nullptr);
    vkDestroySampler(device, envCubemapSampler, nullptr);
    vkDestroyImage(device, envCubemapImage, nullptr);
    vkFreeMemory(device, envCubemapImageMemory, nullptr);*/

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        vkDestroyBuffer(device, uniformBuffers[i], nullptr);
        vkFreeMemory(device, uniformBuffersMemory[i], nullptr);
    }
    vkDestroyDescriptorPool(device, descriptorPool, nullptr);

    vkDestroyDescriptorPool(device, pointShadowDescriptorPool, nullptr);
    
    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; f++) {
        for (int i = 0; i < MAX_LIGHTS; i++) {
            vkDestroyBuffer(device, pointShadowUniformBuffers[f][i], nullptr);
            vkFreeMemory(device, pointShadowUniformBuffersMemory[f][i], nullptr);
        }
    }

    dummyTexture.reset();
    albedoTexture.reset();
    normalTexture.reset();
    metallicTexture.reset();
    roughnessTexture.reset();
    aoTexture.reset();
    hdrTexture.reset();

    loadedTextures.clear();

    vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
    vkDestroyBuffer(device, indexBuffer, nullptr);
    vkFreeMemory(device, indexBufferMemory, nullptr);
    vkDestroyBuffer(device, vertexBuffer, nullptr);
    vkFreeMemory(device, vertexBufferMemory, nullptr);

    vkDestroyBuffer(device, cubeIndexBuffer, nullptr);
    vkFreeMemory(device, cubeIndexBufferMemory, nullptr);
    vkDestroyBuffer(device, cubeVertexBuffer, nullptr);
    vkFreeMemory(device, cubeVertexBufferMemory, nullptr);

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        vkDestroySemaphore(device, renderFinishedSemaphores[i], nullptr);
        vkDestroySemaphore(device, imageAvailableSemaphores[i], nullptr);
        vkDestroyFence(device, inFlightFences[i], nullptr);
    }

    vkDestroyPipeline(device, pointShadowPipeline, nullptr);
    vkDestroyPipelineLayout(device, pointShadowPipelineLayout, nullptr);
    vkDestroyDescriptorSetLayout(device, pointShadowDescriptorSetLayout, nullptr);
    vkDestroyRenderPass(device, pointShadowRenderPass, nullptr);

    cleanupBase(); // Cleanup Instance, Device, Window
}

void PBRApplication::framebufferResizeCallback(GLFWwindow* window, int width, int height) {
    auto app = reinterpret_cast<PBRApplication*>(glfwGetWindowUserPointer(window));
    app->framebufferResized = true;
}

void PBRApplication::recreateSwapChain() {
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    while (width == 0 || height == 0) {
        glfwGetFramebufferSize(window, &width, &height);
        glfwWaitEvents();
    }
    vkDeviceWaitIdle(device);
    cleanupSwapChain();

    swapChainObj->create();
    swapChainObj->createImageViews();
    createColorResources();
    createDepthResources();
    swapChainObj->createFramebuffers(renderPass, colorImageView, depthImageView, msaaSamples);
}

void PBRApplication::cleanupSwapChain() {
    vkDestroyImageView(device, depthImageView, nullptr);
    vkDestroyImage(device, depthImage, nullptr);
    vkFreeMemory(device, depthImageMemory, nullptr);
    vkDestroyImageView(device, colorImageView, nullptr);
    vkDestroyImage(device, colorImage, nullptr);
    vkFreeMemory(device, colorImageMemory, nullptr);
    swapChainObj->cleanup();
}

// 创建渲染通道，定义附件和子通道
void PBRApplication::createRenderPass() {
    // 颜色附件
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = swapChainObj->swapChainImageFormat;
    colorAttachment.samples = msaaSamples;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    // 深度附件
    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = findDepthFormat();
    depthAttachment.samples = msaaSamples;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    // 解析附件：用于MSAA
    VkAttachmentDescription colorAttachmentResolve{};
    colorAttachmentResolve.format = swapChainObj->swapChainImageFormat;
    colorAttachmentResolve.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachmentResolve.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachmentResolve.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachmentResolve.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachmentResolve.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachmentResolve.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachmentResolve.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorAttachmentRef{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depthAttachmentRef{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkAttachmentReference colorAttachmentResolveRef{ 2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };

    // 子通道描述
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorAttachmentRef;
    subpass.pDepthStencilAttachment = &depthAttachmentRef;
    subpass.pResolveAttachments = &colorAttachmentResolveRef;

    // 子通道依赖，确保正确的执行顺序
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    // 创建渲染通道
    std::array<VkAttachmentDescription, 3> attachments = { colorAttachment, depthAttachment, colorAttachmentResolve };
    VkRenderPassCreateInfo renderPassInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    renderPassInfo.pAttachments = attachments.data();
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount = 1;
    renderPassInfo.pDependencies = &dependency;

    if (vkCreateRenderPass(device, &renderPassInfo, nullptr, &renderPass) != VK_SUCCESS) throw std::runtime_error("failed to create render pass!");
}

// 固化管线：加载着色器，设置固定功能状态，
// 包括顶点输入、输入汇编、视口、光栅化、多重采样、深度模板和颜色混合
void PBRApplication::createGraphicsPipeline() {
    // 【关键修改】加载 PBR 着色器
    // 确保您已经编译了 shaders/pbr.vert -> shaders/pbr.vert.spv
    // 和 shaders/pbr.frag -> shaders/pbr.frag.spv
    auto vertShaderCode = readFile("shaders/vert.spv");
    auto fragShaderCode = readFile("shaders/frag.spv");

    VkShaderModule vertShaderModule = createShaderModule(vertShaderCode);
    VkShaderModule fragShaderModule = createShaderModule(fragShaderCode);

    VkPipelineShaderStageCreateInfo vertShaderStageInfo{};
    vertShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertShaderStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertShaderStageInfo.module = vertShaderModule;
    vertShaderStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo fragShaderStageInfo{};
    fragShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragShaderStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragShaderStageInfo.module = fragShaderModule;
    fragShaderStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo shaderStages[] = { vertShaderStageInfo, fragShaderStageInfo };

    // Vertex 结构体包含了 Pos, Color, UV, Normal, Tangent
    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInputInfo.vertexBindingDescriptionCount = 1;
    vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributeDescriptions.size());
    vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
    vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

    // --- 下面的固定功能状态 (Fixed-Function State) 基本保持不变 ---

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;

    // 【注意】如果发现模型是黑的或者看不见，可以尝试先设为 VK_CULL_MODE_NONE
    // 以排除法线反向的问题。等确认正常后再改回 VK_CULL_MODE_BACK_BIT
    //rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer.cullMode = VK_CULL_MODE_NONE; // Debug 用
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = msaaSamples; // 使用多重采样

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_TRUE;

    // 设置混合因子 (这是标准的半透明混合公式: SrcAlpha + OneMinusSrcAlpha)
    colorBlendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    colorBlendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    colorBlendAttachment.colorBlendOp = VK_BLEND_OP_ADD;

    // Alpha 通道的混合通常保持默认
    colorBlendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    colorBlendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    colorBlendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;



    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.logicOp = VK_LOGIC_OP_COPY;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    // 动态状态 (Viewport 和 Scissor 是动态的，可以在绘制时改变)
    std::vector<VkDynamicState> dynamicStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT; // 在顶点着色器中使用
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(glm::mat4) + sizeof(glm::vec4) + sizeof(float) * 3 + sizeof(int) * 4; // 大小为一个 4x4 矩阵

    // 管线布局 (绑定 Descriptor Set Layout)
    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &descriptorSetLayout;

    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    if (vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS) {
        throw std::runtime_error("failed to create pipeline layout!");
    }

    // 组装所有信息创建管线
    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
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
    pipelineInfo.layout = pipelineLayout;
    pipelineInfo.renderPass = renderPass;
    pipelineInfo.subpass = 0;
    pipelineInfo.basePipelineHandle = VK_NULL_HANDLE;

    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &graphicsPipeline) != VK_SUCCESS) {
        throw std::runtime_error("failed to create graphics pipeline!");
    }

    // 清理 Shader 模块 (管线创建后就不需要它们了)
    vkDestroyShaderModule(device, fragShaderModule, nullptr);
    vkDestroyShaderModule(device, vertShaderModule, nullptr);
}

// 创建描述符集布局，定义统一缓冲区和采样器绑定
// Shader 代码与 C++ 代码的契约。它告诉管线传的变量
// Binding 0：统一缓冲区对象 (UBO)，用于为顶点着色器传递变换矩阵等数据
// Binding 1: 采样器，用于为片段着色器传递纹理数据
void PBRApplication::createDescriptorSetLayout() {
    // 0:ubo(MVP,CamPos,Light)
	VkDescriptorSetLayoutBinding uboLayoutBinding{};
    uboLayoutBinding.binding = 0;
	uboLayoutBinding.descriptorCount = 1;
	uboLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
	uboLayoutBinding.pImmutableSamplers = nullptr;
	uboLayoutBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    // 1: Albedo Map
	VkDescriptorSetLayoutBinding albedoLayoutBinding{};
	albedoLayoutBinding.binding = 1;
	albedoLayoutBinding.descriptorCount = 1;
	albedoLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	albedoLayoutBinding.pImmutableSamplers = nullptr;
    albedoLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	// 2: Normal Map
    VkDescriptorSetLayoutBinding normalLayoutBinding{};
    normalLayoutBinding.binding = 2;
    normalLayoutBinding.descriptorCount = 1;
    normalLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    normalLayoutBinding.pImmutableSamplers = nullptr;
    normalLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    // 3: Metallic Map
    VkDescriptorSetLayoutBinding metallicRoughnessLayoutBinding{};
    metallicRoughnessLayoutBinding.binding = 3;
    metallicRoughnessLayoutBinding.descriptorCount = 1;
    metallicRoughnessLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    metallicRoughnessLayoutBinding.pImmutableSamplers = nullptr;
    metallicRoughnessLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    // 4: Roughness Map
    /*VkDescriptorSetLayoutBinding roughnessLayoutBinding{};
    roughnessLayoutBinding.binding = 4;
    roughnessLayoutBinding.descriptorCount = 1;
    roughnessLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    roughnessLayoutBinding.pImmutableSamplers = nullptr;
    roughnessLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;*/

    // 5: AO Map
    VkDescriptorSetLayoutBinding aoLayoutBinding{};
    aoLayoutBinding.binding = 5;
    aoLayoutBinding.descriptorCount = 1;
    aoLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    aoLayoutBinding.pImmutableSamplers = nullptr;
    aoLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    // 6: Irradiance Map
    VkDescriptorSetLayoutBinding irradianceLayoutBinding{};
    irradianceLayoutBinding.binding = 6;
    irradianceLayoutBinding.descriptorCount = 1;
    irradianceLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    irradianceLayoutBinding.pImmutableSamplers = nullptr;
    irradianceLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    // 7: Prefilter Map
    VkDescriptorSetLayoutBinding prefilterLayoutBinding{};
    prefilterLayoutBinding.binding = 7;
    prefilterLayoutBinding.descriptorCount = 1;
    prefilterLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    prefilterLayoutBinding.pImmutableSamplers = nullptr;
    prefilterLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    // 8: BRDF LUT
    VkDescriptorSetLayoutBinding brdfLayoutBinding{};
    brdfLayoutBinding.binding = 8;
    brdfLayoutBinding.descriptorCount = 1;
    brdfLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    brdfLayoutBinding.pImmutableSamplers = nullptr;
    brdfLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding shadowLayoutBinding{};
    shadowLayoutBinding.binding = 9;
    shadowLayoutBinding.descriptorCount = MAX_LIGHTS;
    shadowLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    shadowLayoutBinding.pImmutableSamplers = nullptr;
    shadowLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    std::array<VkDescriptorSetLayoutBinding, 9> bindings = {
       uboLayoutBinding,
       albedoLayoutBinding,
       normalLayoutBinding,
       metallicRoughnessLayoutBinding,
       aoLayoutBinding,
       irradianceLayoutBinding,
       prefilterLayoutBinding,
       brdfLayoutBinding,
       shadowLayoutBinding
    };

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
	layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();

    if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &descriptorSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("failed to create descriptor set layout!");
    }

    std::cout << "DEBUG: Created Main Layout Handle: " << descriptorSetLayout << std::endl;
}

// 创建描述符池，用于分配描述符集
void PBRApplication::createDescriptorPool() {
    std::array<VkDescriptorPoolSize, 2> poolSizes{};

    uint32_t materialCount = static_cast<uint32_t>(materials.size());
    uint32_t totalSets = (materialCount + 1) * MAX_FRAMES_IN_FLIGHT + 10;

    poolSizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = totalSets;

    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = totalSets * 9;
    
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT + 10);

    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;

    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS) throw std::runtime_error("failed to create descriptor pool!");
}

// 分配并配置描述符集，将统一缓冲区和纹理采样器绑定到描述符集中
void PBRApplication::createDescriptorSets() {
    // -----------------------------------------------------------
    // 1. 创建全局默认 Set (用于没有材质的物体)
    // -----------------------------------------------------------
    std::vector<VkDescriptorSetLayout> layouts(MAX_FRAMES_IN_FLIGHT, descriptorSetLayout);
    VkDescriptorSetAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    allocInfo.descriptorPool = descriptorPool;
    allocInfo.descriptorSetCount = static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT);
    allocInfo.pSetLayouts = layouts.data();

    descriptorSets.resize(MAX_FRAMES_IN_FLIGHT);
    if (vkAllocateDescriptorSets(device, &allocInfo, descriptorSets.data()) != VK_SUCCESS)
        throw std::runtime_error("failed to allocate descriptor sets!");

    // 定义 Helper: 获取纹理信息
    auto getImageInfo = [&](Texture* texturePtr) {
        VkDescriptorImageInfo info{};
        info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        // 如果指针有效用指针，否则用 dummyTexture
        Texture* t = (texturePtr != nullptr) ? texturePtr : dummyTexture.get();
        info.imageView = t->getImageView();
        info.sampler = t->getSampler();
        return info;
        };

    // 准备全局 IBL 资源信息
    VkDescriptorImageInfo irradianceInfo = { irradianceCubeSampler, irradianceCubeImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo prefilterInfo = { prefilterCubeSampler, prefilterCubeImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo brdfInfo = { brdfLUTSampler, brdfLUTImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

    // =================================================================
    // 【修改点 1】准备阴影资源数组 (Array of Samplers)
    // =================================================================
    // 我们需要一个数组来存放 4 个 ImageInfo，供 descriptorWrites[8] 使用
    std::array<VkDescriptorImageInfo, MAX_LIGHTS> shadowInfos{};
    for (int i = 0; i < MAX_LIGHTS; ++i) {
        shadowInfos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        shadowInfos[i].imageView = pointShadowImageViews[i]; // 使用 View 数组
        shadowInfos[i].sampler = pointShadowSampler;         // 共用采样器
    }

    // 填充全局 Set
    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        VkDescriptorBufferInfo bufferInfo{};
        bufferInfo.buffer = uniformBuffers[i];
        bufferInfo.offset = 0;
        bufferInfo.range = sizeof(UniformBufferObject);

        // 使用成员变量里的贴图 (全局手动加载的)
        VkDescriptorImageInfo albedoInfo = getImageInfo(albedoTexture.get());
        VkDescriptorImageInfo normalInfo = getImageInfo(normalTexture.get());
        VkDescriptorImageInfo mrInfo = getImageInfo(metallicTexture.get()); // UI 加载的
        VkDescriptorImageInfo aoInfo = getImageInfo(aoTexture.get());

        std::array<VkWriteDescriptorSet, 9> descriptorWrites{};

        // 0: UBO
        descriptorWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[0].dstSet = descriptorSets[i];
        descriptorWrites[0].dstBinding = 0;
        descriptorWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        descriptorWrites[0].descriptorCount = 1;
        descriptorWrites[0].pBufferInfo = &bufferInfo;

        // 1: Albedo
        descriptorWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[1].dstSet = descriptorSets[i];
        descriptorWrites[1].dstBinding = 1;
        descriptorWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[1].descriptorCount = 1;
        descriptorWrites[1].pImageInfo = &albedoInfo;

        // 2: Normal
        descriptorWrites[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[2].dstSet = descriptorSets[i];
        descriptorWrites[2].dstBinding = 2;
        descriptorWrites[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[2].descriptorCount = 1;
        descriptorWrites[2].pImageInfo = &normalInfo;

        // 3: Metallic-Roughness
        descriptorWrites[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[3].dstSet = descriptorSets[i];
        descriptorWrites[3].dstBinding = 3;
        descriptorWrites[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[3].descriptorCount = 1;
        descriptorWrites[3].pImageInfo = &mrInfo;

        // 5: AO
        descriptorWrites[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[4].dstSet = descriptorSets[i];
        descriptorWrites[4].dstBinding = 5; // 注意 Binding ID
        descriptorWrites[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[4].descriptorCount = 1;
        descriptorWrites[4].pImageInfo = &aoInfo;

        // 6: Irradiance
        descriptorWrites[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[5].dstSet = descriptorSets[i];
        descriptorWrites[5].dstBinding = 6;
        descriptorWrites[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[5].descriptorCount = 1;
        descriptorWrites[5].pImageInfo = &irradianceInfo;

        // 7: Prefilter
        descriptorWrites[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[6].dstSet = descriptorSets[i];
        descriptorWrites[6].dstBinding = 7;
        descriptorWrites[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[6].descriptorCount = 1;
        descriptorWrites[6].pImageInfo = &prefilterInfo;

        // 8: BRDF
        descriptorWrites[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[7].dstSet = descriptorSets[i];
        descriptorWrites[7].dstBinding = 8;
        descriptorWrites[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[7].descriptorCount = 1;
        descriptorWrites[7].pImageInfo = &brdfInfo;

        // =================================================================
        // 【修改点 2】Binding 9: 阴影贴图数组 (全局 Set)
        // =================================================================
        descriptorWrites[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[8].dstSet = descriptorSets[i];
        descriptorWrites[8].dstBinding = 9;
        descriptorWrites[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        // Count 必须是 4
        descriptorWrites[8].descriptorCount = static_cast<uint32_t>(MAX_LIGHTS);
        // 指向我们的数组数据
        descriptorWrites[8].pImageInfo = shadowInfos.data();

        vkUpdateDescriptorSets(device, static_cast<uint32_t>(descriptorWrites.size()), descriptorWrites.data(), 0, nullptr);
    }

    // -----------------------------------------------------------
    // 2. 为所有加载的 GLTF 材质创建 Sets
    // -----------------------------------------------------------
    for (auto& mat : materials) {
        // 分配 Sets
        mat.descriptorSets.resize(MAX_FRAMES_IN_FLIGHT);
        if (vkAllocateDescriptorSets(device, &allocInfo, mat.descriptorSets.data()) != VK_SUCCESS) {
            std::cerr << "Warning: Failed to allocate sets for material " << mat.name << std::endl;
            continue;
        }

        // 填充 Sets
        for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
            VkDescriptorBufferInfo bufferInfo{};
            bufferInfo.buffer = uniformBuffers[i];
            bufferInfo.offset = 0;
            bufferInfo.range = sizeof(UniformBufferObject);

            // 获取该材质特有的纹理
            VkDescriptorImageInfo matAlbedo = getImageInfo(mat.baseColorTexture);
            VkDescriptorImageInfo matNormal = getImageInfo(mat.normalTexture);
            VkDescriptorImageInfo matMR = getImageInfo(mat.metallicRoughnessTexture);
            VkDescriptorImageInfo matAO = getImageInfo(mat.occlusionTexture);

            std::array<VkWriteDescriptorSet, 9> matWrites{};

            // 0: UBO
            matWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[0].dstSet = mat.descriptorSets[i];
            matWrites[0].dstBinding = 0;
            matWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            matWrites[0].descriptorCount = 1;
            matWrites[0].pBufferInfo = &bufferInfo;

            // 1: Albedo
            matWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[1].dstSet = mat.descriptorSets[i];
            matWrites[1].dstBinding = 1;
            matWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[1].descriptorCount = 1;
            matWrites[1].pImageInfo = &matAlbedo;

            // 2: Normal
            matWrites[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[2].dstSet = mat.descriptorSets[i];
            matWrites[2].dstBinding = 2;
            matWrites[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[2].descriptorCount = 1;
            matWrites[2].pImageInfo = &matNormal;

            // 3: MR
            matWrites[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[3].dstSet = mat.descriptorSets[i];
            matWrites[3].dstBinding = 3;
            matWrites[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[3].descriptorCount = 1;
            matWrites[3].pImageInfo = &matMR;

            // 5: AO
            matWrites[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[4].dstSet = mat.descriptorSets[i];
            matWrites[4].dstBinding = 5;
            matWrites[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[4].descriptorCount = 1;
            matWrites[4].pImageInfo = &matAO;

            // 6: Irradiance
            matWrites[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[5].dstSet = mat.descriptorSets[i];
            matWrites[5].dstBinding = 6;
            matWrites[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[5].descriptorCount = 1;
            matWrites[5].pImageInfo = &irradianceInfo;

            // 7: Prefilter
            matWrites[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[6].dstSet = mat.descriptorSets[i];
            matWrites[6].dstBinding = 7;
            matWrites[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[6].descriptorCount = 1;
            matWrites[6].pImageInfo = &prefilterInfo;

            // 8: BRDF
            matWrites[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[7].dstSet = mat.descriptorSets[i];
            matWrites[7].dstBinding = 8;
            matWrites[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[7].descriptorCount = 1;
            matWrites[7].pImageInfo = &brdfInfo;

            // =================================================================
            // 【修改点 3】Binding 9: 阴影贴图数组 (材质 Set)
            // =================================================================
            matWrites[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            matWrites[8].dstSet = mat.descriptorSets[i];
            matWrites[8].dstBinding = 9;
            matWrites[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            matWrites[8].descriptorCount = static_cast<uint32_t>(MAX_LIGHTS);
            matWrites[8].pImageInfo = shadowInfos.data(); // 同样指向这个数组

            vkUpdateDescriptorSets(device, static_cast<uint32_t>(matWrites.size()), matWrites.data(), 0, nullptr);
        }
    }
}

void PBRApplication::loadTexture(const std::string& path, std::unique_ptr<Texture>& targetPtr, int binding) {
    // 1. 安全检查
    vkDeviceWaitIdle(device);

    std::cout << "Loading texture: " << path << " ..." << std::endl;

    // 2. 尝试加载新纹理
    try {
        // 创建临时指针，加载成功后再替换成员变量，防止加载失败导致程序挂掉
        auto newTexture = std::make_unique<Texture>(*this, path);

        // 3. 替换旧纹理 (旧的 unique_ptr 会自动析构并释放显存)
        targetPtr = std::move(newTexture);

        // 4. 更新 Descriptor Sets
        // 我们需要更新所有 flight frame 的 descriptor set
        for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
            VkDescriptorImageInfo imageInfo{};
            imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            imageInfo.imageView = targetPtr->getImageView();
            imageInfo.sampler = targetPtr->getSampler();

            VkWriteDescriptorSet descriptorWrite{};
            descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            descriptorWrite.dstSet = descriptorSets[i];
            descriptorWrite.dstBinding = binding; // 指定更新哪一个 Binding
            descriptorWrite.dstArrayElement = 0;
            descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            descriptorWrite.descriptorCount = 1;
            descriptorWrite.pImageInfo = &imageInfo;

            vkUpdateDescriptorSets(device, 1, &descriptorWrite, 0, nullptr);
        }

        std::cout << "Success! Texture bound to binding " << binding << std::endl;

    }
    catch (const std::exception& e) {
        std::cerr << "Failed to load texture: " << e.what() << std::endl;
        // 加载失败，保持原来的纹理不变
    }
}

// 加载模型，使用 tinyobjloader 解析 OBJ 文件
// 先到CPU内存，再传到GPU内存
void PBRApplication::loadModel() {
    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string err, warn;
    if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err, MODEL_PATH.c_str())) throw std::runtime_error(warn + err);
    
	std::vector<Vertex> uniqueVerticesList;
    std::unordered_map<Vertex, uint32_t> uniqueVerticesMap;

    for (const auto& shape : shapes) {
        for (const auto& index : shape.mesh.indices) {
            Vertex vertex{};

            // 位置
            vertex.pos = { 
                attrib.vertices[3 * index.vertex_index + 0], 
                attrib.vertices[3 * index.vertex_index + 1], 
                attrib.vertices[3 * index.vertex_index + 2] 
            };

			// 纹理坐标，注意 Y 轴翻转
            vertex.texCoord = { 
                attrib.texcoords[2 * index.texcoord_index + 0], 
                1.0f - attrib.texcoords[2 * index.texcoord_index + 1] 
            };

			// 法线
			if (index.normal_index >= 0) {
                vertex.normal = { 
                    attrib.normals[3 * index.normal_index + 0], 
                    attrib.normals[3 * index.normal_index + 1], 
                    attrib.normals[3 * index.normal_index + 2] 
                };
            } else {
                vertex.normal = { 0.0f, 0.0f, 1.0f }; // Default normal if not present
            }                            

            vertex.color = { 1.0f, 1.0f, 1.0f };
            vertex.tangent = { 0.0f, 0.0f, 0.0f };

			// 顶点去重
            if (uniqueVerticesMap.count(vertex) == 0) {
                uniqueVerticesMap[vertex] = static_cast<uint32_t>(uniqueVerticesList.size());
                uniqueVerticesList.push_back(vertex);
            }
            indices.push_back(uniqueVerticesMap[vertex]);
        }
    }

    // 计算切线，累加到顶点
    for (size_t i=0;i<indices.size();i+=3) {

        Vertex& v0 = uniqueVerticesList[indices[i]];
        Vertex& v1 = uniqueVerticesList[indices[i+1]];
        Vertex& v2 = uniqueVerticesList[indices[i+2]];

        glm::vec3 edge1 = v1.pos - v0.pos;
        glm::vec3 edge2 = v2.pos - v0.pos;

        glm::vec2 deltaUV1 = v1.texCoord - v0.texCoord;
        glm::vec2 deltaUV2 = v2.texCoord - v0.texCoord;

        float f = 1.0f / (deltaUV1.x * deltaUV2.y - deltaUV2.x * deltaUV1.y);
        
        glm::vec3 tangent;
        tangent.x = f * (deltaUV2.y * edge1.x - deltaUV1.y * edge2.x);
        tangent.y = f * (deltaUV2.y * edge1.y - deltaUV1.y * edge2.y);
        tangent.z = f * (deltaUV2.y * edge1.z - deltaUV1.y * edge2.z);

        tangent = glm::normalize(tangent);
        v0.tangent += tangent;
        v1.tangent += tangent;
        v2.tangent += tangent;
	}

    // 3. 切线归一化
    for (auto& vertex : uniqueVerticesList) {
        if (glm::length(vertex.tangent) > 0.0001f) {
            vertex.tangent = glm::normalize(vertex.tangent - vertex.normal * glm::dot(vertex.normal, vertex.tangent));
        }
        else {
            vertex.tangent = { 1.0f, 0.0f, 0.0f };
        }
    }

    // 赋值给成员变量
    vertices = uniqueVerticesList;
}

// Stage Buffer: 顶点数据先传到 CPU 可见的临时缓冲区，然后复制到 GPU 本地缓冲区32.；
void PBRApplication::createVertexBuffer() {
    VkDeviceSize bufferSize = sizeof(vertices[0]) * vertices.size();
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);
    void* data;
    vkMapMemory(device, stagingBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, vertices.data(), (size_t)bufferSize);
    vkUnmapMemory(device, stagingBufferMemory);
    createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, vertexBuffer, vertexBufferMemory);
    copyBuffer(stagingBuffer, vertexBuffer, bufferSize);
    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);
}

void PBRApplication::createIndexBuffer() {
    VkDeviceSize bufferSize = sizeof(indices[0]) * indices.size();
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);
    void* data;
    vkMapMemory(device, stagingBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, indices.data(), (size_t)bufferSize);
    vkUnmapMemory(device, stagingBufferMemory);
    createBuffer(bufferSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, indexBuffer, indexBufferMemory);
    copyBuffer(stagingBuffer, indexBuffer, bufferSize);
    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);
}

// 统一缓冲区
// 没有使用 Staging Buffer： MVP 矩阵变化频繁，直接映射到 CPU 可见内存
void PBRApplication::createUniformBuffers() {
    VkDeviceSize bufferSize = sizeof(UniformBufferObject);
    uniformBuffers.resize(MAX_FRAMES_IN_FLIGHT);
    uniformBuffersMemory.resize(MAX_FRAMES_IN_FLIGHT);
    uniformBuffersMapped.resize(MAX_FRAMES_IN_FLIGHT);
    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        createBuffer(bufferSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, uniformBuffers[i], uniformBuffersMemory[i]);
        vkMapMemory(device, uniformBuffersMemory[i], 0, bufferSize, 0, &uniformBuffersMapped[i]);
    }
}

/*void PBRApplication::updateUniformBuffer(uint32_t currentImage) {
    static auto startTime = std::chrono::high_resolution_clock::now();
    auto currentTime = std::chrono::high_resolution_clock::now();
    float time = std::chrono::duration<float, std::chrono::seconds::period>(currentTime - startTime).count();
    UniformBufferObject ubo{};
    ubo.model = glm::rotate(glm::mat4(1.0f), time * glm::radians(90.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    ubo.view = glm::lookAt(glm::vec3(2.0f, 2.0f, 2.0f), glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    ubo.proj = glm::perspective(glm::radians(45.0f), swapChainObj->swapChainExtent.width / (float)swapChainObj->swapChainExtent.height, 0.1f, 10.0f);
    ubo.proj[1][1] *= -1;

    ubo.camPos = glm::vec3(2.0f, 2.0f, 2.0f);

    ubo.lightPos = glm::vec3(10.0f, 10.0f, 10.0f);
    ubo.lightColor = glm::vec3(300.0f, 300.0f, 300.0f); // 高强度光源

    memcpy(uniformBuffersMapped[currentImage], &ubo, sizeof(ubo));
}*/

void PBRApplication::drawFrame() {
    drawImGui();
    // 等待上一轮结束
    vkWaitForFences(device, 1, &inFlightFences[currentFrame], VK_TRUE, UINT64_MAX);
    // 获取画布 
    uint32_t imageIndex;
    VkResult result = vkAcquireNextImageKHR(device, swapChainObj->swapChain, UINT64_MAX, imageAvailableSemaphores[currentFrame], VK_NULL_HANDLE, &imageIndex);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapChain();
        return;
    }
    else if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        throw std::runtime_error("failed to acquire swap chain image!");
    }
    updateUniformBuffer(currentFrame);
    updatePointShadowUniformBuffer(currentFrame);
    // 重置栅栏
    vkResetFences(device, 1, &inFlightFences[currentFrame]);
    // 录制命令
    vkResetCommandBuffer(commandBuffers[currentFrame], 0);
    recordCommandBuffer(commandBuffers[currentFrame], imageIndex);
    VkSubmitInfo submitInfo{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    VkSemaphore waitSemaphores[] = { imageAvailableSemaphores[currentFrame] };
    VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffers[currentFrame];
    VkSemaphore signalSemaphores[] = { renderFinishedSemaphores[currentFrame] };
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;
    // 提交任务
    if (vkQueueSubmit(graphicsQueue, 1, &submitInfo, inFlightFences[currentFrame]) != VK_SUCCESS) throw std::runtime_error("failed to submit draw command buffer!");
    VkPresentInfoKHR presentInfo{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;
    VkSwapchainKHR swapChains[] = { swapChainObj->swapChain };
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapChains;
    presentInfo.pImageIndices = &imageIndex;
    // 请求显示
    result = vkQueuePresentKHR(presentQueue, &presentInfo);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || framebufferResized) {
        framebufferResized = false;
        recreateSwapChain();
    }
    else if (result != VK_SUCCESS) {
        throw std::runtime_error("failed to present swap chain image!");
    }
    // 推进帧数
    currentFrame = (currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
}

// 记录命令缓冲区，定义绘图命令
// 屏幕涂黑，绑定管线，设置视口和裁剪矩形，绑定顶点和索引缓冲区，绑定描述符集，绘制索引
void PBRApplication::recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex) {
    VkCommandBufferBeginInfo beginInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS) {
        throw std::runtime_error("failed to begin recording command buffer!");
    }

    // ========================================================================
    // 1. Shadow Map Pass (渲染阴影深度)
    // ========================================================================
    for (int i = 0; i < MAX_LIGHTS; i++) {
        VkRenderPassBeginInfo shadowPassInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        shadowPassInfo.renderPass = pointShadowRenderPass;

        // 【关键】绑定当前光源的 Framebuffer
        shadowPassInfo.framebuffer = pointShadowFramebuffers[i];

        shadowPassInfo.renderArea.offset = { 0, 0 };
        shadowPassInfo.renderArea.extent = { POINT_SHADOW_DIM, POINT_SHADOW_DIM };

        std::array<VkClearValue, 2> clearValues{};
        clearValues[0].color = { 1.0f, 1.0f, 1.0f, 1.0f };
        clearValues[1].depthStencil = { 1.0f, 0 };

        shadowPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
        shadowPassInfo.pClearValues = clearValues.data();

        vkCmdBeginRenderPass(commandBuffer, &shadowPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pointShadowPipeline);

        // 设置 Viewport (每次都设一下比较安全)
        VkViewport viewport{};
        viewport.width = (float)POINT_SHADOW_DIM;
        viewport.height = (float)POINT_SHADOW_DIM;
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.extent = { POINT_SHADOW_DIM, POINT_SHADOW_DIM };
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

        // 【关键】绑定当前光源的 Descriptor Set (包含对应的 UBO 矩阵)
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pointShadowPipelineLayout, 0, 1,
            &pointShadowDescriptorSets[currentFrame][i], // 使用 [frame][light_index]
            0, nullptr);

        // 绑定顶点缓冲
        VkBuffer vertexBuffers[] = { vertexBuffer };
        VkDeviceSize offsets[] = { 0 };
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);
        vkCmdBindIndexBuffer(commandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);

        glm::mat4 rootTransform = glm::mat4(1.0f);

        // 绘制场景
        for (Node* node : nodes) {
            drawNode(commandBuffer, node, rootTransform, pointShadowPipelineLayout, true, 1);
        }

        vkCmdEndRenderPass(commandBuffer);
    }

    // ========================================================================
    // 2. Main Render Pass (主场景渲染)
    // ========================================================================
    {
        VkRenderPassBeginInfo renderPassInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        renderPassInfo.renderPass = renderPass;
        renderPassInfo.framebuffer = swapChainObj->swapChainFramebuffers[imageIndex];
        renderPassInfo.renderArea.offset = { 0, 0 };
        renderPassInfo.renderArea.extent = swapChainObj->swapChainExtent;

        std::array<VkClearValue, 2> clearValues{};
        clearValues[0].color = { {0.0f, 0.0f, 0.0f, 1.0f} };
        clearValues[1].depthStencil = { 1.0f, 0 };
        renderPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
        renderPassInfo.pClearValues = clearValues.data();

        vkCmdBeginRenderPass(commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline);

        // 设置主窗口 Viewport 和 Scissor
        VkViewport viewport{};
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = (float)swapChainObj->swapChainExtent.width;
        viewport.height = (float)swapChainObj->swapChainExtent.height;
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.offset = { 0, 0 };
        scissor.extent = swapChainObj->swapChainExtent;
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

        // 绑定顶点和索引缓冲
        VkBuffer vertexBuffers[] = { vertexBuffer };
        VkDeviceSize offsets[] = { 0 };
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, vertexBuffers, offsets);
        vkCmdBindIndexBuffer(commandBuffer, indexBuffer, 0, VK_INDEX_TYPE_UINT32);

        // 绑定全局 UBO (Set 0: Camera, Lights...)
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout, 0, 1, &descriptorSets[currentFrame], 0, nullptr);

        // 【关键修复 3】遍历节点树进行递归绘制主场景
        glm::mat4 rootTransform = glm::mat4(1.0f);
        // 如果上面阴影部分旋转了，这里也要保持一致
        // rootTransform = glm::rotate(rootTransform, glm::radians(225.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        // rootTransform = glm::rotate(rootTransform, glm::radians(-90.0f), glm::vec3(1.0f, 0.0f, 0.0f));

        for (Node* node : nodes) {
            // 参数: layout=pipelineLayout, bindMaterials=true (绑定纹理)
            drawNode(commandBuffer, node, rootTransform, pipelineLayout, true, 0, 1);
        }

        for (Node* node : nodes) {
            // 最后一个参数 2 表示：只画半透明
            drawNode(commandBuffer, node, rootTransform, pipelineLayout, true, 0, 2);
        }

        // 绘制天空盒
        if (showSkybox) {
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, skyboxPipeline);
            vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, skyboxPipelineLayout, 0, 1, &skyboxDescriptorSet, 0, nullptr);
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, &cubeVertexBuffer, offsets);
            vkCmdBindIndexBuffer(commandBuffer, cubeIndexBuffer, 0, VK_INDEX_TYPE_UINT32);

            struct {
                glm::mat4 view;
                glm::mat4 proj;
            } pushBlock;
            pushBlock.view = camera.GetViewMatrix();
            pushBlock.proj = glm::perspective(glm::radians(camera.Zoom), swapChainObj->swapChainExtent.width / (float)swapChainObj->swapChainExtent.height, 0.1f, 100.0f);
            pushBlock.proj[1][1] *= -1;

            vkCmdPushConstants(commandBuffer, skyboxPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pushBlock), &pushBlock);
            vkCmdDrawIndexed(commandBuffer, 36, 1, 0, 0, 0);
        }

        // 绘制 UI (必须在 EndRenderPass 之前)
        drawImGui();
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);

        vkCmdEndRenderPass(commandBuffer);
    }

    if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS) {
        throw std::runtime_error("failed to record command buffer!");
    }
}

void PBRApplication::createSyncObjects() {
    imageAvailableSemaphores.resize(MAX_FRAMES_IN_FLIGHT);
    renderFinishedSemaphores.resize(MAX_FRAMES_IN_FLIGHT);
    inFlightFences.resize(MAX_FRAMES_IN_FLIGHT);
    VkSemaphoreCreateInfo semaphoreInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fenceInfo{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        if (vkCreateSemaphore(device, &semaphoreInfo, nullptr, &imageAvailableSemaphores[i]) != VK_SUCCESS ||
            vkCreateSemaphore(device, &semaphoreInfo, nullptr, &renderFinishedSemaphores[i]) != VK_SUCCESS ||
            vkCreateFence(device, &fenceInfo, nullptr, &inFlightFences[i]) != VK_SUCCESS) {
            throw std::runtime_error("failed to create synchronization objects for a frame!");
        }
    }
}

// 分配命令缓冲区，用于记录绘图命令
void PBRApplication::createCommandBuffers() {
    commandBuffers.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    allocInfo.commandPool = commandPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = (uint32_t)commandBuffers.size();
    if (vkAllocateCommandBuffers(device, &allocInfo, commandBuffers.data()) != VK_SUCCESS) throw std::runtime_error("failed to allocate command buffers!");
}

void PBRApplication::createColorResources() {
    VkFormat colorFormat = swapChainObj->swapChainImageFormat;
    createImage(swapChainObj->swapChainExtent.width, swapChainObj->swapChainExtent.height, 1, msaaSamples, colorFormat, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, colorImage, colorImageMemory);
    colorImageView = createImageView(colorImage, colorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
}

void PBRApplication::createDepthResources() {
    VkFormat depthFormat = findDepthFormat();
    createImage(swapChainObj->swapChainExtent.width, swapChainObj->swapChainExtent.height, 1, msaaSamples, depthFormat, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, depthImage, depthImageMemory);
    depthImageView = createImageView(depthImage, depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
}

// 创建纹理图像，加载图像数据，创建 VkImage 对象，生成 MIP 贴图
// 细节->布局转换：从未定义到传输目标，再到着色器读取
/*void PBRApplication::createTextureImage() {
    int texWidth, texHeight, texChannels;
    stbi_uc* pixels = stbi_load(TEXTURE_PATH.c_str(), &texWidth, &texHeight, &texChannels, STBI_rgb_alpha);
    VkDeviceSize imageSize = texWidth * texHeight * 4;
    mipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(texWidth, texHeight)))) + 1;
    if (!pixels) throw std::runtime_error("failed to load texture image!");
    VkBuffer stagingBuffer;
    VkDeviceMemory stagingBufferMemory;
    createBuffer(imageSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stagingBuffer, stagingBufferMemory);
    void* data;
    vkMapMemory(device, stagingBufferMemory, 0, imageSize, 0, &data);
    memcpy(data, pixels, static_cast<size_t>(imageSize));
    vkUnmapMemory(device, stagingBufferMemory);
    stbi_image_free(pixels);
    createImage(texWidth, texHeight, mipLevels, VK_SAMPLE_COUNT_1_BIT, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, textureImage, textureImageMemory);
    transitionImageLayout(textureImage, VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mipLevels);
    copyBufferToImage(stagingBuffer, textureImage, static_cast<uint32_t>(texWidth), static_cast<uint32_t>(texHeight));
    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);
    generateMipmaps(textureImage, VK_FORMAT_R8G8B8A8_SRGB, texWidth, texHeight, mipLevels);
}

// 创建纹理采样器，定义纹理过滤和寻址模式：线性插值，重复模式，最大各向异性过滤
void PBRApplication::createTextureSampler() {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice, &properties);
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
    samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
    samplerInfo.mipLodBias = 0.0f;
    if (vkCreateSampler(device, &samplerInfo, nullptr, &textureSampler) != VK_SUCCESS) throw std::runtime_error("failed to create texture sampler!");
}
*/

VkFormat PBRApplication::findSupportedFormat(const std::vector<VkFormat>& candidates, VkImageTiling tiling, VkFormatFeatureFlags features) {
    for (VkFormat format : candidates) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(physicalDevice, format, &props);
        if (tiling == VK_IMAGE_TILING_LINEAR && (props.linearTilingFeatures & features) == features) return format;
        else if (tiling == VK_IMAGE_TILING_OPTIMAL && (props.optimalTilingFeatures & features) == features) return format;
    }
    throw std::runtime_error("failed to find supported format!");
}

VkFormat PBRApplication::findDepthFormat() {
    return findSupportedFormat({ VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT }, VK_IMAGE_TILING_OPTIMAL, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT);
}

VkShaderModule PBRApplication::createShaderModule(const std::vector<char>& code) {
    VkShaderModuleCreateInfo createInfo{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule shaderModule;
    if (vkCreateShaderModule(device, &createInfo, nullptr, &shaderModule) != VK_SUCCESS) throw std::runtime_error("failed to create shader module!");
    return shaderModule;
}

void PBRApplication::initImGui() {
    // 1. 创建 ImGui 专用描述符池 (保持不变)
    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 }
    };

    VkDescriptorPoolCreateInfo pool_info = {};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 1000;
    pool_info.poolSizeCount = std::size(pool_sizes);
    pool_info.pPoolSizes = pool_sizes;

    if (vkCreateDescriptorPool(device, &pool_info, nullptr, &imguiPool) != VK_SUCCESS) {
        throw std::runtime_error("failed to create imgui descriptor pool!");
    }

    // 2. 初始化 ImGui 上下文 (保持不变)
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    ImGui::StyleColorsDark();

    // 3. 初始化 GLFW 后端 (保持不变)
    ImGui_ImplGlfw_InitForVulkan(window, true);

    // 4. 初始化 Vulkan 后端 (【关键修改】)
    ImGui_ImplVulkan_InitInfo init_info = {};
    init_info.Instance = instance;
    init_info.PhysicalDevice = physicalDevice;
    init_info.Device = device;
    init_info.QueueFamily = 0;
    init_info.Queue = graphicsQueue;
    init_info.PipelineCache = VK_NULL_HANDLE;
    init_info.DescriptorPool = imguiPool;
    init_info.MinImageCount = MAX_FRAMES_IN_FLIGHT;
    init_info.ImageCount = MAX_FRAMES_IN_FLIGHT;

    // 【修改点 1】: 将渲染配置放入 PipelineInfoMain 中
    init_info.PipelineInfoMain.RenderPass = renderPass;
    init_info.PipelineInfoMain.Subpass = 0;
    init_info.PipelineInfoMain.MSAASamples = msaaSamples; // 这里设置你的 MSAA 采样数

    // 【修改点 2】: 你的版本应该只需要传递 init_info 即可
    // 如果这个函数报错说参数太多，请去掉第二个参数。
    // 如果报错说参数太少，请恢复 RenderPass 为第二个参数 (但这种情况概率很低，因为RenderPass已经在struct里了)
    ImGui_ImplVulkan_Init(&init_info);
}

void PBRApplication::scanTexturesDirectory() {
    textureFileList.clear();
    std::string path = "textures"; // 你的纹理文件夹名字

    // 检查文件夹是否存在
    if (std::filesystem::exists(path) && std::filesystem::is_directory(path)) {
        for (const auto& entry : std::filesystem::directory_iterator(path)) {
            // 只添加图片文件
            std::string ext = entry.path().extension().string();
            // 转小写比较（简单处理）
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".hdr") {
                // 保存相对路径，例如 "textures/viking_room.png"
                // entry.path().string() 在 Windows 上可能是反斜杠，Vulkan/STB 通常都能识别
                // 为了保险，你也可以手动替换为正斜杠，不过通常没必要
                textureFileList.push_back(entry.path().string());
            }
        }
    }
}

void PBRApplication::convertHDRToCubemap() {
    std::cout << "Converting HDR to Cubemap..." << std::endl;

    VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT; // 使用半精度浮点
    int32_t dim = 2048; // Cubemap 分辨率
    uint32_t numMips = static_cast<uint32_t>(floor(log2(dim))) + 1;
    // ==========================================
    // 1. 创建 Cubemap Image 对象
    // ==========================================
    VkImageCreateInfo imageCI{};
    imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCI.imageType = VK_IMAGE_TYPE_2D;
    imageCI.format = format;
    imageCI.extent = { (uint32_t)dim, (uint32_t)dim, 1 };
    imageCI.mipLevels = numMips;
    imageCI.arrayLayers = 6;
    imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCI.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    imageCI.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

    VK_CHECK(vkCreateImage(device, &imageCI, nullptr, &envCubemapImage));

    // 分配内存
    VkMemoryRequirements memReqs;
    vkGetImageMemoryRequirements(device, envCubemapImage, &memReqs);
    VkMemoryAllocateInfo memAllocInfo{};
    memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    memAllocInfo.allocationSize = memReqs.size;
    memAllocInfo.memoryTypeIndex = findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(device, &memAllocInfo, nullptr, &envCubemapImageMemory));
    VK_CHECK(vkBindImageMemory(device, envCubemapImage, envCubemapImageMemory, 0));

    // 创建整体 View (用于后续采样)
    VkImageViewCreateInfo viewCI{};
    viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCI.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    viewCI.format = format;
    viewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, numMips, 0, 6 };
    viewCI.image = envCubemapImage;
    VK_CHECK(vkCreateImageView(device, &viewCI, nullptr, &envCubemapImageView));

    // 创建 Sampler
    VkSamplerCreateInfo samplerCI{};
    samplerCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCI.magFilter = VK_FILTER_LINEAR;
    samplerCI.minFilter = VK_FILTER_LINEAR;
    samplerCI.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerCI.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.minLod = 0.0f;
    samplerCI.maxLod = (float)numMips;
    samplerCI.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    VK_CHECK(vkCreateSampler(device, &samplerCI, nullptr, &envCubemapSampler));

    // ==========================================
    // 2. 准备渲染管线资源
    // ==========================================

    // A. RenderPass (离屏渲染)
    VkAttachmentDescription attDesc{};
    attDesc.format = format;
    attDesc.samples = VK_SAMPLE_COUNT_1_BIT;
    attDesc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attDesc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attDesc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attDesc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attDesc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attDesc.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };

    VkSubpassDescription subpassDescription{};
    subpassDescription.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpassDescription.colorAttachmentCount = 1;
    subpassDescription.pColorAttachments = &colorRef;

    VkRenderPassCreateInfo renderPassCI{};
    renderPassCI.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassCI.attachmentCount = 1;
    renderPassCI.pAttachments = &attDesc;
    renderPassCI.subpassCount = 1;
    renderPassCI.pSubpasses = &subpassDescription;

    VkRenderPass renderPass;
    VK_CHECK(vkCreateRenderPass(device, &renderPassCI, nullptr, &renderPass));

    // B. Descriptor Set Layout
    VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo layoutCI = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding };
    VkDescriptorSetLayout descriptorSetLayout;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutCI, nullptr, &descriptorSetLayout));

    // C. Descriptor Pool & Set
    VkDescriptorPoolSize poolSize = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo poolCI = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize };
    VkDescriptorPool descriptorPool;
    VK_CHECK(vkCreateDescriptorPool(device, &poolCI, nullptr, &descriptorPool));

    VkDescriptorSetAllocateInfo allocInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descriptorPool, 1, &descriptorSetLayout };
    VkDescriptorSet descriptorSet;
    VK_CHECK(vkAllocateDescriptorSets(device, &allocInfo, &descriptorSet));

    VkDescriptorImageInfo imageInfo = { hdrTexture->getSampler(), hdrTexture->getImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet writeDescriptorSet = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descriptorSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo, nullptr, nullptr };
    vkUpdateDescriptorSets(device, 1, &writeDescriptorSet, 0, nullptr);

    // D. Pipeline Layout (Push Constants)
    VkPushConstantRange pushConstantRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4) * 2 };
    VkPipelineLayoutCreateInfo pipelineLayoutCI = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &descriptorSetLayout, 1, &pushConstantRange };
    VkPipelineLayout pipelineLayout;
    VK_CHECK(vkCreatePipelineLayout(device, &pipelineLayoutCI, nullptr, &pipelineLayout));

    // E. Pipeline
    auto vertCode = readFile("shaders/cubemapvert.spv");
    auto fragCode = readFile("shaders/cubemapfrag.spv");
    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    VkPipelineInputAssemblyStateCreateInfo inputAssemblyState = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkPipelineRasterizationStateCreateInfo rasterizationState = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };
    VkPipelineColorBlendAttachmentState blendAttachmentState = {
    VK_FALSE,
    VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
    VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
    0xF
    };
    VkPipelineColorBlendStateCreateInfo colorBlendState = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &blendAttachmentState };
    VkPipelineDepthStencilStateCreateInfo depthStencilState = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_COMPARE_OP_LESS_OR_EQUAL, VK_FALSE, VK_FALSE };
    VkViewport viewport = { 0.0f, 0.0f, (float)dim, (float)dim, 0.0f, 1.0f };
    VkRect2D scissor = { {0, 0}, {(uint32_t)dim, (uint32_t)dim} };
    VkPipelineViewportStateCreateInfo viewportState = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &viewport, 1, &scissor };
    VkPipelineMultisampleStateCreateInfo multisampleState = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT };

    // 使用 Vertex::getBindingDescription()
    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo vertexInputState = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &bindingDescription, (uint32_t)attributeDescriptions.size(), attributeDescriptions.data() };

    VkPipelineShaderStageCreateInfo shaderStages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main" }
    };

    VkGraphicsPipelineCreateInfo pipelineCI = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, shaderStages, &vertexInputState, &inputAssemblyState, nullptr, &viewportState, &rasterizationState, &multisampleState, &depthStencilState, &colorBlendState, nullptr, pipelineLayout, renderPass, 0 };
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineCI, nullptr, &pipeline));

    // ==========================================
    // 3. 渲染 6 个面
    // ==========================================

    // 视图矩阵 (顺序: +X, -X, +Y, -Y, +Z, -Z)
    glm::mat4 captureProjection = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
    captureProjection[1][1] *= -1;
    glm::mat4 captureViews[] = {
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f,  0.0f,  0.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(-1.0f,  0.0f,  0.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, -1.0f,  0.0f), glm::vec3(0.0f,  0.0f, -1.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  1.0f,  0.0f), glm::vec3(0.0f,  0.0f,  1.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  0.0f,  1.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  0.0f, -1.0f), glm::vec3(0.0f, -1.0f,  0.0f))
    };

    // 预先创建所有 Framebuffer
    std::vector<VkFramebuffer> framebuffers;
    std::vector<VkImageView> layerImageViews;

    for (uint32_t i = 0; i < 6; i++) {
        VkImageViewCreateInfo layerViewCI{};
        layerViewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        layerViewCI.viewType = VK_IMAGE_VIEW_TYPE_2D;
        layerViewCI.format = format;
        layerViewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, i, 1 }; // BaseMip=0, Layer=i
        layerViewCI.image = envCubemapImage;

        VkImageView layerView;
        VK_CHECK(vkCreateImageView(device, &layerViewCI, nullptr, &layerView));
        layerImageViews.push_back(layerView);

        VkFramebufferCreateInfo fbCI = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, renderPass, 1, &layerView, (uint32_t)dim, (uint32_t)dim, 1 };
        VkFramebuffer fb;
        VK_CHECK(vkCreateFramebuffer(device, &fbCI, nullptr, &fb));
        framebuffers.push_back(fb);
    }

    // 开始录制命令
    VkCommandBuffer cmd = beginSingleTimeCommands();

    // 转变布局：UNDEFINED -> COLOR_ATTACHMENT_OPTIMAL (准备渲染)
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = envCubemapImage;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, numMips, 0, 6 };

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    for (uint32_t i = 0; i < 6; i++) {
        VkRenderPassBeginInfo renderPassInfo = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, renderPass, framebuffers[i], {{0, 0}, {(uint32_t)dim, (uint32_t)dim}}, 1, nullptr };
        VkClearValue clearVal = { 0.0f, 0.0f, 0.2f, 1.0f };
        renderPassInfo.pClearValues = &clearVal;

        vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &descriptorSet, 0, nullptr);

        struct {
            glm::mat4 view;
            glm::mat4 proj;
        } pushBlock;
        pushBlock.view = captureViews[i];
        pushBlock.proj = captureProjection;

        vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pushBlock), &pushBlock);

        VkDeviceSize offsets[] = { 0 };
        vkCmdBindVertexBuffers(cmd, 0, 1, &cubeVertexBuffer, offsets);
        vkCmdBindIndexBuffer(cmd, cubeIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, static_cast<uint32_t>(cubeIndices.size()), 1, 0, 0, 0);

        vkCmdEndRenderPass(cmd);
    }

    // ==========================================
    // 4. 生成 Mipmaps (手动 Barrier)
    // ==========================================
    // 渲染完成后，Image Layout 是 COLOR_ATTACHMENT_OPTIMAL (Mip 0)
    // 我们需要把它转成 TRANSFER_SRC_OPTIMAL 来生成下一级 Mip

    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    for (uint32_t i = 1; i < numMips; i++) {
        VkImageBlit blit{};
        // Source
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.layerCount = 6;
        blit.srcSubresource.mipLevel = i - 1;
        blit.srcOffsets[1] = { int32_t(dim >> (i - 1)), int32_t(dim >> (i - 1)), 1 };

        // Dest
        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.layerCount = 6;
        blit.dstSubresource.mipLevel = i;
        blit.dstOffsets[1] = { int32_t(dim >> i), int32_t(dim >> i), 1 };

        // 转换当前层级 i 为 DST_OPTIMAL
        VkImageMemoryBarrier barrierMips{};
        barrierMips.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrierMips.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrierMips.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrierMips.srcAccessMask = 0;
        barrierMips.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrierMips.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrierMips.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrierMips.image = envCubemapImage;
        barrierMips.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, i, 1, 0, 6 };

        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrierMips);

        // Blit
        vkCmdBlitImage(cmd, envCubemapImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, envCubemapImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);

        // 转换当前层级 i 为 SRC_OPTIMAL (为下一次循环做准备)
        barrierMips.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrierMips.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrierMips.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrierMips.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrierMips);
    }

    // 最后，将所有 Mip 层级转换为 SHADER_READ_ONLY_OPTIMAL
    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = numMips;
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    endSingleTimeCommands(cmd); // 提交并等待

    // ==========================================
    // 5. 资源清理
    // ==========================================
    for (auto fb : framebuffers) vkDestroyFramebuffer(device, fb, nullptr);
    for (auto view : layerImageViews) vkDestroyImageView(device, view, nullptr);

    vkDestroyRenderPass(device, renderPass, nullptr);
    vkDestroyDescriptorPool(device, descriptorPool, nullptr);
    vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
    vkDestroyShaderModule(device, vertModule, nullptr);
    vkDestroyShaderModule(device, fragModule, nullptr);

    std::cout << "Cubemap conversion finished!" << std::endl;
}

void PBRApplication::generateIrradianceCube() {
    std::cout << "Generating Irradiance Cubemap..." << std::endl;

    VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    int32_t dim = 32; // 漫反射只需要很小的分辨率
    uint32_t numMips = 1; // 不需要 Mipmaps

    // 1. 创建 Image
    VkImageCreateInfo imageCI{};
    imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCI.imageType = VK_IMAGE_TYPE_2D;
    imageCI.format = format;
    imageCI.extent = { (uint32_t)dim, (uint32_t)dim, 1 };
    imageCI.mipLevels = numMips;
    imageCI.arrayLayers = 6;
    imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCI.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    imageCI.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

    VK_CHECK(vkCreateImage(device, &imageCI, nullptr, &irradianceCubeImage));

    VkMemoryRequirements memReqs;
    vkGetImageMemoryRequirements(device, irradianceCubeImage, &memReqs);
    VkMemoryAllocateInfo memAllocInfo{};
    memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    memAllocInfo.allocationSize = memReqs.size;
    memAllocInfo.memoryTypeIndex = findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(device, &memAllocInfo, nullptr, &irradianceCubeImageMemory));
    VK_CHECK(vkBindImageMemory(device, irradianceCubeImage, irradianceCubeImageMemory, 0));

    // View
    VkImageViewCreateInfo viewCI{};
    viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCI.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    viewCI.format = format;
    viewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, numMips, 0, 6 };
    viewCI.image = irradianceCubeImage;
    VK_CHECK(vkCreateImageView(device, &viewCI, nullptr, &irradianceCubeImageView));

    // Sampler
    VkSamplerCreateInfo samplerCI{};
    samplerCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCI.magFilter = VK_FILTER_LINEAR;
    samplerCI.minFilter = VK_FILTER_LINEAR;
    samplerCI.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerCI.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.minLod = 0.0f;
    samplerCI.maxLod = (float)numMips;
    samplerCI.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    VK_CHECK(vkCreateSampler(device, &samplerCI, nullptr, &irradianceCubeSampler));

    // 2. 准备管线
    // RenderPass
    VkAttachmentDescription attDesc{};
    attDesc.format = format;
    attDesc.samples = VK_SAMPLE_COUNT_1_BIT;
    attDesc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attDesc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attDesc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attDesc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attDesc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attDesc.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpassDescription{};
    subpassDescription.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpassDescription.colorAttachmentCount = 1;
    subpassDescription.pColorAttachments = &colorRef;

    VkRenderPassCreateInfo renderPassCI{};
    renderPassCI.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassCI.attachmentCount = 1;
    renderPassCI.pAttachments = &attDesc;
    renderPassCI.subpassCount = 1;
    renderPassCI.pSubpasses = &subpassDescription;

    VkRenderPass renderPass;
    VK_CHECK(vkCreateRenderPass(device, &renderPassCI, nullptr, &renderPass));

    // DescriptorSet (绑定 envCubemap 作为输入)
    VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo layoutCI = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding };
    VkDescriptorSetLayout descriptorSetLayout;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutCI, nullptr, &descriptorSetLayout));

    VkDescriptorPoolSize poolSize = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo poolCI = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize };
    VkDescriptorPool descriptorPool;
    VK_CHECK(vkCreateDescriptorPool(device, &poolCI, nullptr, &descriptorPool));

    VkDescriptorSetAllocateInfo allocInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descriptorPool, 1, &descriptorSetLayout };
    VkDescriptorSet descriptorSet;
    VK_CHECK(vkAllocateDescriptorSets(device, &allocInfo, &descriptorSet));

    // 【关键】输入源是我们之前生成的 envCubemap
    VkDescriptorImageInfo imageInfo = { envCubemapSampler, envCubemapImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet writeDescriptorSet = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descriptorSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo, nullptr, nullptr };
    vkUpdateDescriptorSets(device, 1, &writeDescriptorSet, 0, nullptr);

    // Pipeline
    VkPushConstantRange pushConstantRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4) * 2 };
    VkPipelineLayoutCreateInfo pipelineLayoutCI = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &descriptorSetLayout, 1, &pushConstantRange };
    VkPipelineLayout pipelineLayout;
    VK_CHECK(vkCreatePipelineLayout(device, &pipelineLayoutCI, nullptr, &pipelineLayout));

    auto vertCode = readFile("shaders/cubemapvert.spv"); 
    auto fragCode = readFile("shaders/irradiancefrag.spv"); 
    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    // Pipeline States (简化版，直接复用之前的设置)
    VkPipelineInputAssemblyStateCreateInfo inputAssemblyState = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkPipelineRasterizationStateCreateInfo rasterizationState = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };
    VkPipelineColorBlendAttachmentState blendAttachmentState{};
    blendAttachmentState.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo colorBlendState = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &blendAttachmentState };
    VkPipelineDepthStencilStateCreateInfo depthStencilState = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_COMPARE_OP_LESS_OR_EQUAL, VK_FALSE, VK_FALSE };
    VkViewport viewport = { 0.0f, 0.0f, (float)dim, (float)dim, 0.0f, 1.0f };
    VkRect2D scissor = { {0, 0}, {(uint32_t)dim, (uint32_t)dim} };
    VkPipelineViewportStateCreateInfo viewportState = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &viewport, 1, &scissor };
    VkPipelineMultisampleStateCreateInfo multisampleState = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT };

    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo vertexInputState = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &bindingDescription, (uint32_t)attributeDescriptions.size(), attributeDescriptions.data() };

    VkPipelineShaderStageCreateInfo shaderStages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main" }
    };

    VkGraphicsPipelineCreateInfo pipelineCI = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, shaderStages, &vertexInputState, &inputAssemblyState, nullptr, &viewportState, &rasterizationState, &multisampleState, &depthStencilState, &colorBlendState, nullptr, pipelineLayout, renderPass, 0 };
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineCI, nullptr, &pipeline));

    // 3. 渲染 6 面
    glm::mat4 captureProjection = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
    captureProjection[1][1] *= -1;
    glm::mat4 captureViews[] = {
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f,  0.0f,  0.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(-1.0f,  0.0f,  0.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, -1.0f,  0.0f), glm::vec3(0.0f,  0.0f, -1.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  1.0f,  0.0f), glm::vec3(0.0f,  0.0f,  1.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  0.0f,  1.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  0.0f, -1.0f), glm::vec3(0.0f, -1.0f,  0.0f))
    };

    std::vector<VkFramebuffer> framebuffers;
    std::vector<VkImageView> layerViews;

    for (uint32_t i = 0; i < 6; i++) {
        VkImageViewCreateInfo layerViewCI{};
        layerViewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        layerViewCI.viewType = VK_IMAGE_VIEW_TYPE_2D;
        layerViewCI.format = format;
        layerViewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, i, 1 };
        layerViewCI.image = irradianceCubeImage;
        VkImageView layerView;
        VK_CHECK(vkCreateImageView(device, &layerViewCI, nullptr, &layerView));
        layerViews.push_back(layerView);

        VkFramebufferCreateInfo fbCI = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, renderPass, 1, &layerView, (uint32_t)dim, (uint32_t)dim, 1 };
        VkFramebuffer fb;
        VK_CHECK(vkCreateFramebuffer(device, &fbCI, nullptr, &fb));
        framebuffers.push_back(fb);
    }

    VkCommandBuffer cmd = beginSingleTimeCommands();

    // Barrier: Undefined -> Color Att
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = irradianceCubeImage;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 6 };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    for (uint32_t i = 0; i < 6; i++) {
        VkRenderPassBeginInfo renderPassInfo = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, renderPass, framebuffers[i], {{0, 0}, {(uint32_t)dim, (uint32_t)dim}}, 1, nullptr };
        VkClearValue clearVal = { 0.0f, 0.0f, 0.2f, 1.0f };
        renderPassInfo.pClearValues = &clearVal;

        vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        // 关键：视口
        VkViewport viewport{};
        viewport.x = 0.0f; viewport.y = 0.0f; viewport.width = (float)dim; viewport.height = (float)dim; viewport.minDepth = 0.0f; viewport.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        VkRect2D scissor{}; scissor.offset = { 0, 0 }; scissor.extent = { (uint32_t)dim, (uint32_t)dim };
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &descriptorSet, 0, nullptr);

        struct { glm::mat4 view; glm::mat4 proj; } pushBlock;
        pushBlock.view = captureViews[i];
        pushBlock.proj = captureProjection;
        vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pushBlock), &pushBlock);

        VkDeviceSize offsets[] = { 0 };
        vkCmdBindVertexBuffers(cmd, 0, 1, &cubeVertexBuffer, offsets);
        vkCmdBindIndexBuffer(cmd, cubeIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, static_cast<uint32_t>(cubeIndices.size()), 1, 0, 0, 0);

        vkCmdEndRenderPass(cmd);
    }

    endSingleTimeCommands(cmd);

    // 清理
    for (auto fb : framebuffers) vkDestroyFramebuffer(device, fb, nullptr);
    for (auto view : layerViews) vkDestroyImageView(device, view, nullptr);
    vkDestroyRenderPass(device, renderPass, nullptr);
    vkDestroyDescriptorPool(device, descriptorPool, nullptr);
    vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
    vkDestroyShaderModule(device, vertModule, nullptr);
    vkDestroyShaderModule(device, fragModule, nullptr);

    std::cout << "Irradiance map generated!" << std::endl;
}

void PBRApplication::generatePrefilteredCube() {
    std::cout << "Generating Prefiltered Cubemap..." << std::endl;

    VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    int32_t dim = 512; // 分辨率 (对于反射来说足够了)
    uint32_t numMips = static_cast<uint32_t>(floor(log2(dim))) + 1;

    // 1. 创建 Image
    VkImageCreateInfo imageCI{};
    imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCI.imageType = VK_IMAGE_TYPE_2D;
    imageCI.format = format;
    imageCI.extent = { (uint32_t)dim, (uint32_t)dim, 1 };
    imageCI.mipLevels = numMips;
    imageCI.arrayLayers = 6;
    imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCI.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    imageCI.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;

    VK_CHECK(vkCreateImage(device, &imageCI, nullptr, &prefilterCubeImage));

    VkMemoryRequirements memReqs;
    vkGetImageMemoryRequirements(device, prefilterCubeImage, &memReqs);
    VkMemoryAllocateInfo memAllocInfo{};
    memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    memAllocInfo.allocationSize = memReqs.size;
    memAllocInfo.memoryTypeIndex = findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(device, &memAllocInfo, nullptr, &prefilterCubeImageMemory));
    VK_CHECK(vkBindImageMemory(device, prefilterCubeImage, prefilterCubeImageMemory, 0));

    // View (整体)
    VkImageViewCreateInfo viewCI{};
    viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCI.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    viewCI.format = format;
    viewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, numMips, 0, 6 };
    viewCI.image = prefilterCubeImage;
    VK_CHECK(vkCreateImageView(device, &viewCI, nullptr, &prefilterCubeImageView));

    // Sampler (开启 Mipmap)
    VkSamplerCreateInfo samplerCI{};
    samplerCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCI.magFilter = VK_FILTER_LINEAR;
    samplerCI.minFilter = VK_FILTER_LINEAR;
    samplerCI.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerCI.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.minLod = 0.0f;
    samplerCI.maxLod = (float)numMips;
    samplerCI.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    VK_CHECK(vkCreateSampler(device, &samplerCI, nullptr, &prefilterCubeSampler));

    // 2. 准备管线
    // RenderPass
    VkAttachmentDescription attDesc{};
    attDesc.format = format;
    attDesc.samples = VK_SAMPLE_COUNT_1_BIT;
    attDesc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attDesc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attDesc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attDesc.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpassDescription{};
    subpassDescription.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpassDescription.colorAttachmentCount = 1;
    subpassDescription.pColorAttachments = &colorRef;

    VkRenderPassCreateInfo renderPassCI{};
    renderPassCI.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassCI.attachmentCount = 1;
    renderPassCI.pAttachments = &attDesc;
    renderPassCI.subpassCount = 1;
    renderPassCI.pSubpasses = &subpassDescription;

    VkRenderPass renderPass;
    VK_CHECK(vkCreateRenderPass(device, &renderPassCI, nullptr, &renderPass));

    // DescriptorSet
    VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo layoutCI = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding };
    VkDescriptorSetLayout descriptorSetLayout;
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutCI, nullptr, &descriptorSetLayout));

    VkDescriptorPoolSize poolSize = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo poolCI = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &poolSize };
    VkDescriptorPool descriptorPool;
    VK_CHECK(vkCreateDescriptorPool(device, &poolCI, nullptr, &descriptorPool));

    VkDescriptorSetAllocateInfo allocInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descriptorPool, 1, &descriptorSetLayout };
    VkDescriptorSet descriptorSet;
    VK_CHECK(vkAllocateDescriptorSets(device, &allocInfo, &descriptorSet));

    // 绑定 Environment Map (注意：这里用的是之前生成的 envCubemap，不是 hdrTexture)
    VkDescriptorImageInfo imageInfo = { envCubemapSampler, envCubemapImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet writeDescriptorSet = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descriptorSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo, nullptr, nullptr };
    vkUpdateDescriptorSets(device, 1, &writeDescriptorSet, 0, nullptr);

    // Pipeline Layout (增加 PushConstant 大小，因为要传 roughness)
    // float roughness 占 4 字节，mat4*2 占 128 字节 -> 132 字节
    VkPushConstantRange pushConstantRange = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::mat4) * 2 + sizeof(float) };
    VkPipelineLayoutCreateInfo pipelineLayoutCI = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &descriptorSetLayout, 1, &pushConstantRange };
    VkPipelineLayout pipelineLayout;
    VK_CHECK(vkCreatePipelineLayout(device, &pipelineLayoutCI, nullptr, &pipelineLayout));

    // Shaders
    auto vertCode = readFile("shaders/cubemapvert.spv");
    auto fragCode = readFile("shaders/prefilterfrag.spv"); // 新 shader
    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    // Pipeline States (简化)
    VkPipelineInputAssemblyStateCreateInfo inputAssemblyState = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkPipelineRasterizationStateCreateInfo rasterizationState = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };
    VkPipelineColorBlendAttachmentState blendAttachmentState{};
    blendAttachmentState.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo colorBlendState = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &blendAttachmentState };
    VkPipelineDepthStencilStateCreateInfo depthStencilState = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_COMPARE_OP_LESS_OR_EQUAL, VK_FALSE, VK_FALSE };

    // Viewport 是动态的，因为 Mipmap 大小会变
    VkPipelineViewportStateCreateInfo viewportState = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr };
    std::vector<VkDynamicState> dynamicStates = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamicState = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, (uint32_t)dynamicStates.size(), dynamicStates.data() };

    VkPipelineMultisampleStateCreateInfo multisampleState = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT };

    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo vertexInputState = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &bindingDescription, (uint32_t)attributeDescriptions.size(), attributeDescriptions.data() };

    VkPipelineShaderStageCreateInfo shaderStages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main" }
    };

    VkGraphicsPipelineCreateInfo pipelineCI = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, shaderStages, &vertexInputState, &inputAssemblyState, nullptr, &viewportState, &rasterizationState, &multisampleState, &depthStencilState, &colorBlendState, &dynamicState, pipelineLayout, renderPass, 0 };
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineCI, nullptr, &pipeline));

    // 3. 渲染循环 (多级 Mipmap)
    glm::mat4 captureProjection = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 10.0f);
    captureProjection[1][1] *= -1;
    glm::mat4 captureViews[] = {
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(1.0f,  0.0f,  0.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(-1.0f,  0.0f,  0.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, -1.0f,  0.0f), glm::vec3(0.0f,  0.0f, -1.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  1.0f,  0.0f), glm::vec3(0.0f,  0.0f,  1.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  0.0f,  1.0f), glm::vec3(0.0f, -1.0f,  0.0f)),
        glm::lookAt(glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f,  0.0f, -1.0f), glm::vec3(0.0f, -1.0f,  0.0f))
    };

    std::vector<VkFramebuffer> tempFramebuffers;
    std::vector<VkImageView> tempImageViews;

    VkCommandBuffer cmd = beginSingleTimeCommands();

    // 转换布局：Undefined -> Transfer Dst (因为我们要渲染到它)
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcAccessMask = 0;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = prefilterCubeImage;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, numMips, 0, 6 };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    // 外层循环：遍历 Mipmap 层级
    for (uint32_t mip = 0; mip < numMips; mip++) {
        // 计算当前层级的 roughness
        float roughness = (float)mip / (float)(numMips - 1);

        // 计算当前层级的尺寸
        uint32_t mipWidth = static_cast<uint32_t>(dim * std::pow(0.5, mip));
        uint32_t mipHeight = static_cast<uint32_t>(dim * std::pow(0.5, mip));

        // 转换当前 Mip 层级为 Color Attachment (准备渲染)
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; // 或者是上一轮的状态，这里简化处理
        barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.subresourceRange.baseMipLevel = mip;
        barrier.subresourceRange.levelCount = 1;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

        // 内层循环：渲染 6 个面
        for (uint32_t i = 0; i < 6; i++) {
            // 为当前 mip 的当前 face 创建一个临时的 ImageView 和 Framebuffer
            VkImageViewCreateInfo layerViewCI{};
            layerViewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            layerViewCI.viewType = VK_IMAGE_VIEW_TYPE_2D;
            layerViewCI.format = format;
            layerViewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, i, 1 }; // 特定 Mip, 特定 Face
            layerViewCI.image = prefilterCubeImage;

            VkImageView layerView;
            VK_CHECK(vkCreateImageView(device, &layerViewCI, nullptr, &layerView));

            tempImageViews.push_back(layerView);

            VkFramebufferCreateInfo fbCI = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, renderPass, 1, &layerView, mipWidth, mipHeight, 1 };
            VkFramebuffer fb;
            VK_CHECK(vkCreateFramebuffer(device, &fbCI, nullptr, &fb));

            tempFramebuffers.push_back(fb);

            // Render
            VkRenderPassBeginInfo renderPassInfo = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, renderPass, fb, {{0, 0}, {mipWidth, mipHeight}}, 1, nullptr };
            VkClearValue clearVal = { 0.0f, 0.0f, 0.2f, 1.0f };
            renderPassInfo.pClearValues = &clearVal;

            vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

            // 动态视口
            VkViewport viewport{};
            viewport.width = (float)mipWidth; viewport.height = (float)mipHeight; viewport.minDepth = 0.0f; viewport.maxDepth = 1.0f;
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            VkRect2D scissor{}; scissor.extent = { mipWidth, mipHeight };
            vkCmdSetScissor(cmd, 0, 1, &scissor);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &descriptorSet, 0, nullptr);

            struct { glm::mat4 view; glm::mat4 proj; float roughness; } pushBlock;
            pushBlock.view = captureViews[i];
            pushBlock.proj = captureProjection;
            pushBlock.roughness = roughness; // 传入 Roughness

            vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pushBlock), &pushBlock);

            VkDeviceSize offsets[] = { 0 };
            vkCmdBindVertexBuffers(cmd, 0, 1, &cubeVertexBuffer, offsets);
            vkCmdBindIndexBuffer(cmd, cubeIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, static_cast<uint32_t>(cubeIndices.size()), 1, 0, 0, 0);

            vkCmdEndRenderPass(cmd);

            // 记得要在这里销毁临时的 view 和 fb，但因为命令还没提交，必须延迟销毁
            // 为了代码简单，我们先不销毁，或者用 vector 存起来最后销毁
            // (实际生产中应该用 vector 存起来，这里省略)
            // ... vector.push_back(fb); vector.push_back(layerView);
        }

        // 转换回 Shader Read Only (为下一级或者最终使用做准备)
        barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    }

    endSingleTimeCommands(cmd);

    for (auto fb : tempFramebuffers) {
        vkDestroyFramebuffer(device, fb, nullptr);
    }
    for (auto view : tempImageViews) {
        vkDestroyImageView(device, view, nullptr);
    }

    // ... 清理资源 (RenderPass, Layout, Pipeline, Framebuffers...)
    vkDestroyRenderPass(device, renderPass, nullptr);
    vkDestroyDescriptorPool(device, descriptorPool, nullptr);
    vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
    vkDestroyShaderModule(device, vertModule, nullptr);
    vkDestroyShaderModule(device, fragModule, nullptr);
    // 别忘了清理循环里创建的 fb 和 view (如果没用 vector 存，这里会泄露)

    std::cout << "Prefilter map generated!" << std::endl;
}

void PBRApplication::generateBRDFLUT() {
    std::cout << "Generating BRDF LUT..." << std::endl;

    VkFormat format = VK_FORMAT_R16G16_SFLOAT; // RG16 浮点，只需要两个通道
    int32_t dim = 512;

    // 1. 创建 Image (2D)
    VkImageCreateInfo imageCI{};
    imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageCI.imageType = VK_IMAGE_TYPE_2D;
    imageCI.format = format;
    imageCI.extent = { (uint32_t)dim, (uint32_t)dim, 1 };
    imageCI.mipLevels = 1;
    imageCI.arrayLayers = 1;
    imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
    imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageCI.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; // 既作为输出，也作为输入

    VK_CHECK(vkCreateImage(device, &imageCI, nullptr, &brdfLUTImage));

    VkMemoryRequirements memReqs;
    vkGetImageMemoryRequirements(device, brdfLUTImage, &memReqs);
    VkMemoryAllocateInfo memAllocInfo{};
    memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    memAllocInfo.allocationSize = memReqs.size;
    memAllocInfo.memoryTypeIndex = findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(device, &memAllocInfo, nullptr, &brdfLUTImageMemory));
    VK_CHECK(vkBindImageMemory(device, brdfLUTImage, brdfLUTImageMemory, 0));

    // View
    VkImageViewCreateInfo viewCI{};
    viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewCI.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewCI.format = format;
    viewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    viewCI.image = brdfLUTImage;
    VK_CHECK(vkCreateImageView(device, &viewCI, nullptr, &brdfLUTImageView));

    // Sampler (Clamp to Edge 很重要，防止边缘采样出错)
    VkSamplerCreateInfo samplerCI{};
    samplerCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerCI.magFilter = VK_FILTER_LINEAR;
    samplerCI.minFilter = VK_FILTER_LINEAR;
    samplerCI.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerCI.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCI.minLod = 0.0f;
    samplerCI.maxLod = 1.0f;
    VK_CHECK(vkCreateSampler(device, &samplerCI, nullptr, &brdfLUTSampler));

    // 2. 准备管线
    // RenderPass
    VkAttachmentDescription attDesc{};
    attDesc.format = format;
    attDesc.samples = VK_SAMPLE_COUNT_1_BIT;
    attDesc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attDesc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attDesc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attDesc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attDesc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attDesc.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorRef = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription subpassDescription{};
    subpassDescription.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpassDescription.colorAttachmentCount = 1;
    subpassDescription.pColorAttachments = &colorRef;

    VkRenderPassCreateInfo renderPassCI{};
    renderPassCI.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassCI.attachmentCount = 1;
    renderPassCI.pAttachments = &attDesc;
    renderPassCI.subpassCount = 1;
    renderPassCI.pSubpasses = &subpassDescription;

    VkRenderPass renderPass;
    VK_CHECK(vkCreateRenderPass(device, &renderPassCI, nullptr, &renderPass));

    // Framebuffer
    VkFramebufferCreateInfo fbCI = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, renderPass, 1, &brdfLUTImageView, (uint32_t)dim, (uint32_t)dim, 1 };
    VkFramebuffer framebuffer;
    VK_CHECK(vkCreateFramebuffer(device, &fbCI, nullptr, &framebuffer));

    // Pipeline Layout (空的，因为不需要 DescriptorSet，也不需要 PushConstant)
    VkPipelineLayoutCreateInfo pipelineLayoutCI = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 0, nullptr, 0, nullptr };
    VkPipelineLayout pipelineLayout;
    VK_CHECK(vkCreatePipelineLayout(device, &pipelineLayoutCI, nullptr, &pipelineLayout));

    // Shaders
    auto vertCode = readFile("shaders/brdfvert.spv");
    auto fragCode = readFile("shaders/brdffrag.spv");
    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    // Pipeline States
    VkPipelineInputAssemblyStateCreateInfo inputAssemblyState = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkPipelineRasterizationStateCreateInfo rasterizationState = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };
    VkPipelineColorBlendAttachmentState blendAttachmentState{};
    blendAttachmentState.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo colorBlendState = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &blendAttachmentState };
    VkPipelineDepthStencilStateCreateInfo depthStencilState = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_COMPARE_OP_LESS_OR_EQUAL, VK_FALSE, VK_FALSE };
    VkViewport viewport = { 0.0f, 0.0f, (float)dim, (float)dim, 0.0f, 1.0f };
    VkRect2D scissor = { {0, 0}, {(uint32_t)dim, (uint32_t)dim} };
    VkPipelineViewportStateCreateInfo viewportState = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &viewport, 1, &scissor };
    VkPipelineMultisampleStateCreateInfo multisampleState = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT };

    // 【关键】顶点输入为空 (Empty Vertex Input)
    // 因为我们在 Shader 里用 gl_VertexIndex 生成三角形
    VkPipelineVertexInputStateCreateInfo vertexInputState = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 0, nullptr, 0, nullptr };

    VkPipelineShaderStageCreateInfo shaderStages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main" }
    };

    VkGraphicsPipelineCreateInfo pipelineCI = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, shaderStages, &vertexInputState, &inputAssemblyState, nullptr, &viewportState, &rasterizationState, &multisampleState, &depthStencilState, &colorBlendState, nullptr, pipelineLayout, renderPass, 0 };
    VkPipeline pipeline;
    VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineCI, nullptr, &pipeline));

    // 3. 渲染
    VkCommandBuffer cmd = beginSingleTimeCommands();

    VkRenderPassBeginInfo renderPassInfo = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, renderPass, framebuffer, {{0, 0}, {(uint32_t)dim, (uint32_t)dim}}, 1, nullptr };
    VkClearValue clearVal = { 0.0f, 0.0f, 0.0f, 1.0f };
    renderPassInfo.pClearValues = &clearVal;

    vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    // 绘制 3 个顶点 (一个三角形)
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);

    endSingleTimeCommands(cmd);

    // 4. 清理
    vkDestroyFramebuffer(device, framebuffer, nullptr);
    vkDestroyRenderPass(device, renderPass, nullptr);
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
    vkDestroyShaderModule(device, vertModule, nullptr);
    vkDestroyShaderModule(device, fragModule, nullptr);

    std::cout << "BRDF LUT generated!" << std::endl;
}

void PBRApplication::createSkyboxPipeline(){
	// 创建天空盒描述符集布局
    VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
    VkDescriptorSetLayoutCreateInfo layoutInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &binding };
    if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &skyboxDescriptorSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("failed to create skybox descriptor set layout!");
    }

	// 创建天空盒管线布局
    VkPushConstantRange pushConstantRange = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4) * 2 };
    VkPipelineLayoutCreateInfo pipelineLayoutInfo = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &skyboxDescriptorSetLayout, 1, &pushConstantRange };
    if (vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &skyboxPipelineLayout) != VK_SUCCESS) {
        throw std::runtime_error("failed to create skybox pipeline layout!");
    }

    auto vertCode = readFile("shaders/skyboxvert.spv");
    auto fragCode = readFile("shaders/skyboxfrag.spv");
    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    VkPipelineShaderStageCreateInfo shaderStages[] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main" }
    };

    //
    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo vertexInputInfo = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &bindingDescription, (uint32_t)attributeDescriptions.size(), attributeDescriptions.data() };

    VkPipelineInputAssemblyStateCreateInfo inputAssembly = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };

    VkPipelineRasterizationStateCreateInfo rasterizer = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f };

    VkPipelineMultisampleStateCreateInfo multisampling = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, msaaSamples, VK_FALSE, 1.0f, nullptr, VK_FALSE, VK_FALSE }; // 记得用 msaaSamples

    // 【关键】深度测试：LESS_OR_EQUAL
    VkPipelineDepthStencilStateCreateInfo depthStencil = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_TRUE, VK_FALSE, VK_COMPARE_OP_LESS_OR_EQUAL, VK_FALSE, VK_FALSE };

    VkPipelineColorBlendAttachmentState colorBlendAttachment = {
    VK_FALSE,
    VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
    VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD,
    0xF
    };

    VkPipelineColorBlendStateCreateInfo colorBlending = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &colorBlendAttachment };

    // Dynamic State (Viewport/Scissor)
    std::vector<VkDynamicState> dynamicStates = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamicState = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, (uint32_t)dynamicStates.size(), dynamicStates.data() };

    VkViewport viewport = {}; // Dynamic
    VkRect2D scissor = {};    // Dynamic
    VkPipelineViewportStateCreateInfo viewportState = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &viewport, 1, &scissor };

    VkGraphicsPipelineCreateInfo pipelineInfo = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, shaderStages, &vertexInputInfo, &inputAssembly, nullptr, &viewportState, &rasterizer, &multisampling, &depthStencil, &colorBlending, &dynamicState, skyboxPipelineLayout, renderPass, 0 };

    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &skyboxPipeline) != VK_SUCCESS) {
        throw std::runtime_error("failed to create skybox pipeline!");
    }

    vkDestroyShaderModule(device, vertModule, nullptr);
    vkDestroyShaderModule(device, fragModule, nullptr);
}

void PBRApplication::createSkyboxDescriptorSet() {
    VkDescriptorSetAllocateInfo allocInfo = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, descriptorPool, 1, &skyboxDescriptorSetLayout };
    if (vkAllocateDescriptorSets(device, &allocInfo, &skyboxDescriptorSet) != VK_SUCCESS) {
        throw std::runtime_error("failed to allocate skybox descriptor set!");
    }

    VkDescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfo.imageView = envCubemapImageView; // 之前 convert 生成的
    imageInfo.sampler = envCubemapSampler;     // 之前 convert 生成的

    VkWriteDescriptorSet descriptorWrite = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, skyboxDescriptorSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo, nullptr, nullptr };

    vkUpdateDescriptorSets(device, 1, &descriptorWrite, 0, nullptr);
}

void PBRApplication::cleanupIBLResources() {
    vkDeviceWaitIdle(device); // 确保 GPU 不再使用这些资源

    // 销毁所有 IBL 预计算资源
    // 【注意】这里必须检查句柄是否有效，否则重复调用 cleanupIBLResources 会崩溃
    // 假设未初始化的句柄是 0 (VK_NULL_HANDLE)

    if (envCubemapImageView) vkDestroyImageView(device, envCubemapImageView, nullptr);
    if (envCubemapSampler) vkDestroySampler(device, envCubemapSampler, nullptr);
    if (envCubemapImage) vkDestroyImage(device, envCubemapImage, nullptr);
    if (envCubemapImageMemory) vkFreeMemory(device, envCubemapImageMemory, nullptr);
    envCubemapImageView = VK_NULL_HANDLE; envCubemapSampler = VK_NULL_HANDLE; envCubemapImage = VK_NULL_HANDLE; envCubemapImageMemory = VK_NULL_HANDLE;

    if (irradianceCubeImageView) vkDestroyImageView(device, irradianceCubeImageView, nullptr);
    if (irradianceCubeSampler) vkDestroySampler(device, irradianceCubeSampler, nullptr);
    if (irradianceCubeImage) vkDestroyImage(device, irradianceCubeImage, nullptr);
    if (irradianceCubeImageMemory) vkFreeMemory(device, irradianceCubeImageMemory, nullptr);
    irradianceCubeImageView = VK_NULL_HANDLE; irradianceCubeSampler = VK_NULL_HANDLE; irradianceCubeImage = VK_NULL_HANDLE; irradianceCubeImageMemory = VK_NULL_HANDLE;

    if (prefilterCubeImageView) vkDestroyImageView(device, prefilterCubeImageView, nullptr);
    if (prefilterCubeSampler) vkDestroySampler(device, prefilterCubeSampler, nullptr);
    if (prefilterCubeImage) vkDestroyImage(device, prefilterCubeImage, nullptr);
    if (prefilterCubeImageMemory) vkFreeMemory(device, prefilterCubeImageMemory, nullptr);
    prefilterCubeImageView = VK_NULL_HANDLE; prefilterCubeSampler = VK_NULL_HANDLE; prefilterCubeImage = VK_NULL_HANDLE; prefilterCubeImageMemory = VK_NULL_HANDLE;

    if (brdfLUTImageView) vkDestroyImageView(device, brdfLUTImageView, nullptr);
    if (brdfLUTSampler) vkDestroySampler(device, brdfLUTSampler, nullptr);
    if (brdfLUTImage) vkDestroyImage(device, brdfLUTImage, nullptr);
    if (brdfLUTImageMemory) vkFreeMemory(device, brdfLUTImageMemory, nullptr);
    brdfLUTImageView = VK_NULL_HANDLE; brdfLUTSampler = VK_NULL_HANDLE; brdfLUTImage = VK_NULL_HANDLE; brdfLUTImageMemory = VK_NULL_HANDLE;

    // 释放 unique_ptr 拥有的原始 HDR 纹理
    hdrTexture.reset();
}

void PBRApplication::setupIBL(const std::string& hdrPath) {

    // 0. 安全清理旧资源
    cleanupIBLResources();
    
    // 1. 加载新的 HDR 纹理
    hdrTexture = std::make_unique<Texture>(*this, hdrPath);

    // 2. 生成所有 IBL 资产
    // 这些函数会创建新的 Vulkan 句柄并赋值给成员变量
    convertHDRToCubemap();
    generateIrradianceCube();
    generatePrefilteredCube();
    generateBRDFLUT();
    
    // 3. 更新依赖这些资产的 Descriptor Sets
    // 必须重建或更新所有依赖 IBL 资源的描述符集
    createDescriptorSets();     // 更新 PBR 物体描述符 (Binding 6, 7, 8)
    createSkyboxDescriptorSet(); // 更新 Skybox 描述符
    
    std::cout << "IBL setup completed for: " << hdrPath << std::endl;
}

void PBRApplication::createPointShadowResources() {
    // 1. 定义格式
    VkFormat colorFormat = VK_FORMAT_R32_SFLOAT; // 用于存储线性距离
    VkFormat depthFormat = findDepthFormat();      // 用于深度测试

    // 循环为每个光源创建独立的资源
    for (int i = 0; i < MAX_LIGHTS; i++) {

        // =========================================================================
        // A. 创建 Color Cubemap (R32) - 这就是我们的 Shadow Map
        // =========================================================================
        {
            VkImageCreateInfo imageCI{};
            imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            imageCI.imageType = VK_IMAGE_TYPE_2D;
            imageCI.format = colorFormat;
            imageCI.extent = { POINT_SHADOW_DIM, POINT_SHADOW_DIM, 1 };
            imageCI.mipLevels = 1;
            imageCI.arrayLayers = 6; // Cubemap 必须是 6 层
            imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
            imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
            // Usage: 
            // - COLOR_ATTACHMENT: 我们要渲染到它
            // - SAMPLED: 我们要在 PBR Shader 中采样它
            imageCI.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            imageCI.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT; // 标记为 Cubemap
            imageCI.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            imageCI.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

            // 【修改点】使用数组 pointShadowImages[i]
            if (vkCreateImage(device, &imageCI, nullptr, &pointShadowImages[i]) != VK_SUCCESS) {
                throw std::runtime_error("failed to create point shadow image!");
            }

            // 分配内存
            VkMemoryRequirements memReqs;
            vkGetImageMemoryRequirements(device, pointShadowImages[i], &memReqs);
            VkMemoryAllocateInfo memAllocInfo{};
            memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memAllocInfo.allocationSize = memReqs.size;
            memAllocInfo.memoryTypeIndex = findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

            // 【修改点】使用数组 pointShadowImagesMemory[i]
            if (vkAllocateMemory(device, &memAllocInfo, nullptr, &pointShadowImagesMemory[i]) != VK_SUCCESS) {
                throw std::runtime_error("failed to allocate point shadow image memory!");
            }
            vkBindImageMemory(device, pointShadowImages[i], pointShadowImagesMemory[i], 0);

            // 创建 View (用于 Shader 采样)
            VkImageViewCreateInfo viewCI{};
            viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewCI.viewType = VK_IMAGE_VIEW_TYPE_CUBE; // 这是一个 Cubemap View
            viewCI.format = colorFormat;
            viewCI.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 6 };
            viewCI.image = pointShadowImages[i]; // 【修改点】绑定对应的 Image

            // 【修改点】使用数组 pointShadowImageViews[i]
            if (vkCreateImageView(device, &viewCI, nullptr, &pointShadowImageViews[i]) != VK_SUCCESS) {
                throw std::runtime_error("failed to create point shadow image view!");
            }
        }

        // =========================================================================
        // B. 创建 Depth Cubemap (D32) - 用于渲染时的深度测试
        // =========================================================================
        {
            VkImageCreateInfo imageCI{};
            imageCI.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            imageCI.imageType = VK_IMAGE_TYPE_2D;
            imageCI.format = depthFormat;
            imageCI.extent = { POINT_SHADOW_DIM, POINT_SHADOW_DIM, 1 };
            imageCI.mipLevels = 1;
            imageCI.arrayLayers = 6; // 必须匹配 Color Attachment 的层数
            imageCI.samples = VK_SAMPLE_COUNT_1_BIT;
            imageCI.tiling = VK_IMAGE_TILING_OPTIMAL;
            // Usage: DEPTH_STENCIL_ATTACHMENT
            imageCI.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
            imageCI.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
            imageCI.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            imageCI.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

            // 【修改点】使用数组 pointShadowDepthImages[i]
            if (vkCreateImage(device, &imageCI, nullptr, &pointShadowDepthImages[i]) != VK_SUCCESS) {
                throw std::runtime_error("failed to create point shadow depth image!");
            }

            VkMemoryRequirements memReqs;
            vkGetImageMemoryRequirements(device, pointShadowDepthImages[i], &memReqs);
            VkMemoryAllocateInfo memAllocInfo{};
            memAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            memAllocInfo.allocationSize = memReqs.size;
            memAllocInfo.memoryTypeIndex = findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

            // 【修改点】使用数组 pointShadowDepthImagesMemory[i]
            if (vkAllocateMemory(device, &memAllocInfo, nullptr, &pointShadowDepthImagesMemory[i]) != VK_SUCCESS) {
                throw std::runtime_error("failed to allocate point shadow depth image memory!");
            }
            vkBindImageMemory(device, pointShadowDepthImages[i], pointShadowDepthImagesMemory[i], 0);

            // 创建 View (用于 Framebuffer 绑定)
            VkImageViewCreateInfo viewCI{};
            viewCI.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewCI.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
            viewCI.format = depthFormat;
            viewCI.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 6 };
            viewCI.image = pointShadowDepthImages[i]; // 【修改点】

            // 【修改点】使用数组 pointShadowDepthImageViews[i]
            if (vkCreateImageView(device, &viewCI, nullptr, &pointShadowDepthImageViews[i]) != VK_SUCCESS) {
                throw std::runtime_error("failed to create point shadow depth image view!");
            }
        }
    }

    // =========================================================================
    // C. 创建 Sampler (全局共享，无需数组，保持不变)
    // =========================================================================
    {
        VkSamplerCreateInfo samplerCI{};
        samplerCI.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        samplerCI.magFilter = VK_FILTER_LINEAR;
        samplerCI.minFilter = VK_FILTER_LINEAR;
        samplerCI.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        // Cubemap 采样使用 Clamp to Edge 即可
        samplerCI.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerCI.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerCI.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerCI.mipLodBias = 0.0f;
        samplerCI.maxAnisotropy = 1.0f;
        samplerCI.minLod = 0.0f;
        samplerCI.maxLod = 1.0f;
        samplerCI.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;

        if (vkCreateSampler(device, &samplerCI, nullptr, &pointShadowSampler) != VK_SUCCESS) {
            throw std::runtime_error("failed to create point shadow sampler!");
        }
    }
}

void PBRApplication::createPointShadowRenderPass() {
    // 1. Color Attachment (R32_SFLOAT) - 存储线性距离
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = VK_FORMAT_R32_SFLOAT;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;  // 每帧清除为最大距离
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // 保存结果供采样
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    // 渲染结束后，自动转换为 SHADER_READ_ONLY，方便主 Shader 直接采样
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    // 2. Depth Attachment (D32) - 仅用于深度测试
    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = findDepthFormat();
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE; // 我们不需要保存深度图，因为我们有 R32 距离图
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depthRef{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    // 依赖关系：确保之前的读取操作完成，并且布局转换就绪
    std::array<VkSubpassDependency, 2> dependencies{};

    // 转换进入：确保之前的 Shader 读取结束
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    // 转换出去：确保写入完成，供之后的 Shader 读取
    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    std::array<VkAttachmentDescription, 2> attachments = { colorAttachment, depthAttachment };

    VkRenderPassCreateInfo renderPassInfo{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    renderPassInfo.pAttachments = attachments.data();
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
    renderPassInfo.pDependencies = dependencies.data();

    if (vkCreateRenderPass(device, &renderPassInfo, nullptr, &pointShadowRenderPass) != VK_SUCCESS) {
        throw std::runtime_error("failed to create point shadow render pass!");
    }
}

void PBRApplication::createPointShadowFramebuffer() {
    for (int i = 0; i < MAX_LIGHTS; i++) {
        std::array<VkImageView, 2> attachments = {
            pointShadowImageViews[i],      // Color
            pointShadowDepthImageViews[i]  // Depth
        };

        VkFramebufferCreateInfo framebufferInfo{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        framebufferInfo.renderPass = pointShadowRenderPass; // 共用 RenderPass
        framebufferInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
        framebufferInfo.pAttachments = attachments.data();
        framebufferInfo.width = POINT_SHADOW_DIM;
        framebufferInfo.height = POINT_SHADOW_DIM;
        framebufferInfo.layers = 6;

        if (vkCreateFramebuffer(device, &framebufferInfo, nullptr, &pointShadowFramebuffers[i]) != VK_SUCCESS) {
            throw std::runtime_error("failed to create point shadow framebuffer!");
        }
    }
}

void PBRApplication::createPointShadowPipeline() {
    // 1. Descriptor Set Layout
    // Binding 0: ShadowUniforms (Geometry Shader 用)
    VkDescriptorSetLayoutBinding uboLayoutBinding{};
    uboLayoutBinding.binding = 0;
    uboLayoutBinding.descriptorCount = 1;
    uboLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uboLayoutBinding.pImmutableSamplers = nullptr;
    // Geometry Shader 和 Fragment Shader 都可能用到
    uboLayoutBinding.stageFlags = VK_SHADER_STAGE_GEOMETRY_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &uboLayoutBinding;

    if (vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &pointShadowDescriptorSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("failed to create point shadow descriptor set layout!");
    }

    // 2. Pipeline Layout (Push Constant: Model Matrix)
    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(glm::mat4) + sizeof(glm::vec4) + sizeof(float) * 3 + sizeof(int) * 4;

    std::array<VkDescriptorSetLayout, 2> layouts = {
        pointShadowDescriptorSetLayout,
        descriptorSetLayout
    };

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pipelineLayoutInfo.setLayoutCount = static_cast<uint32_t>(layouts.size());
    pipelineLayoutInfo.pSetLayouts = layouts.data();
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    if (vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &pointShadowPipelineLayout) != VK_SUCCESS) {
        throw std::runtime_error("failed to create point shadow pipeline layout!");
    }

    // 3. Shaders
    auto vertCode = readFile("shaders/shadowvert.spv");
    auto geomCode = readFile("shaders/shadowgeom.spv");
    auto fragCode = readFile("shaders/shadowfrag.spv");

    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule geomModule = createShaderModule(geomCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    VkPipelineShaderStageCreateInfo shaderStages[] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_GEOMETRY_BIT, geomModule, "main" },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main" }
    };

    // 4. Vertex Input
    auto bindingDescription = Vertex::getBindingDescription();
    auto attributeDescriptions = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo vertexInputInfo{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vertexInputInfo.vertexBindingDescriptionCount = 1;
    vertexInputInfo.pVertexBindingDescriptions = &bindingDescription;
    vertexInputInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributeDescriptions.size());
    vertexInputInfo.pVertexAttributeDescriptions = attributeDescriptions.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    // 5. Viewport (Dynamic)
    VkPipelineViewportStateCreateInfo viewportState{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    // 6. Rasterizer
    VkPipelineRasterizationStateCreateInfo rasterizer{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    // 阴影渲染常用技巧：剔除正面，只渲染背面，可以有效减少自遮挡（Shadow Acne）
    // 但对于非常薄的物体可能会导致阴影丢失。这里先设为 BACK 也就是常规剔除背面。
    // 如果有 Acne 问题，可以改为 VK_CULL_MODE_FRONT_BIT
    rasterizer.cullMode = VK_CULL_MODE_FRONT_BIT;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE; // 我们用线性距离，通常不太依赖 DepthBias

    // 7. Multisampling (关闭)
    VkPipelineMultisampleStateCreateInfo multisampling{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // 8. Depth Stencil
    VkPipelineDepthStencilStateCreateInfo depthStencil{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;

    // 9. Color Blend (R32 不需要混合)
    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = 0xF;
    colorBlendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    // 10. Dynamic State
    std::vector<VkDynamicState> dynamicStates = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamicState{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkGraphicsPipelineCreateInfo pipelineInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pipelineInfo.stageCount = 3; // Vert + Geom + Frag
    pipelineInfo.pStages = shaderStages;
    pipelineInfo.pVertexInputState = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = pointShadowPipelineLayout;
    pipelineInfo.renderPass = pointShadowRenderPass;
    pipelineInfo.subpass = 0;

    if (vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pointShadowPipeline) != VK_SUCCESS) {
        throw std::runtime_error("failed to create point shadow pipeline!");
    }

    vkDestroyShaderModule(device, vertModule, nullptr);
    vkDestroyShaderModule(device, geomModule, nullptr);
    vkDestroyShaderModule(device, fragModule, nullptr);
}

void PBRApplication::createPointShadowUniformBuffers() {
    VkDeviceSize bufferSize = sizeof(ShadowUniforms);

    // Resize vectors
    pointShadowUniformBuffers.resize(MAX_FRAMES_IN_FLIGHT);
    pointShadowUniformBuffersMemory.resize(MAX_FRAMES_IN_FLIGHT);
    pointShadowUniformBuffersMapped.resize(MAX_FRAMES_IN_FLIGHT);

    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; f++) {
        for (int i = 0; i < MAX_LIGHTS; i++) {
            createBuffer(bufferSize,
                VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                pointShadowUniformBuffers[f][i],
                pointShadowUniformBuffersMemory[f][i]);

            vkMapMemory(device, pointShadowUniformBuffersMemory[f][i], 0, bufferSize, 0, &pointShadowUniformBuffersMapped[f][i]);
        }
    }
}

void PBRApplication::createPointShadowDescriptorPool() {
    // MAX_FRAMES * MAX_LIGHTS
    uint32_t count = static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT * MAX_LIGHTS);

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSize.descriptorCount = count;

    VkDescriptorPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    poolInfo.maxSets = count; // 重要：最大集合数也要增加

    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pointShadowDescriptorPool) != VK_SUCCESS) {
        throw std::runtime_error("failed to create point shadow descriptor pool!");
    }
}

void PBRApplication::createPointShadowDescriptorSets() {
    // 总共需要的 Sets 数量
    uint32_t totalSets = static_cast<uint32_t>(MAX_FRAMES_IN_FLIGHT * MAX_LIGHTS);
    std::vector<VkDescriptorSetLayout> layouts(totalSets, pointShadowDescriptorSetLayout);

    VkDescriptorSetAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    allocInfo.descriptorPool = pointShadowDescriptorPool;
    allocInfo.descriptorSetCount = totalSets;
    allocInfo.pSetLayouts = layouts.data();

    // 临时扁平数组用于分配
    std::vector<VkDescriptorSet> flatSets(totalSets);
    if (vkAllocateDescriptorSets(device, &allocInfo, flatSets.data()) != VK_SUCCESS) {
        throw std::runtime_error("failed to allocate point shadow descriptor sets!");
    }

    // 分配回二维数组并更新
    pointShadowDescriptorSets.resize(MAX_FRAMES_IN_FLIGHT);
    for (size_t f = 0; f < MAX_FRAMES_IN_FLIGHT; f++) {
        for (int i = 0; i < MAX_LIGHTS; i++) {
            pointShadowDescriptorSets[f][i] = flatSets[f * MAX_LIGHTS + i];

            VkDescriptorBufferInfo bufferInfo{};
            bufferInfo.buffer = pointShadowUniformBuffers[f][i];
            bufferInfo.offset = 0;
            bufferInfo.range = sizeof(ShadowUniforms);

            VkWriteDescriptorSet descriptorWrite{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            descriptorWrite.dstSet = pointShadowDescriptorSets[f][i];
            descriptorWrite.dstBinding = 0;
            descriptorWrite.dstArrayElement = 0;
            descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            descriptorWrite.descriptorCount = 1;
            descriptorWrite.pBufferInfo = &bufferInfo;

            vkUpdateDescriptorSets(device, 1, &descriptorWrite, 0, nullptr);
        }
    }
}

void PBRApplication::updatePointShadowUniformBuffer(uint32_t currentImage) {
    // 遍历所有光源
    for (int i = 0; i < MAX_LIGHTS; i++) {
        ShadowUniforms ubo{};

        // 使用当前遍历到的光源位置
        glm::vec3 lightPos = glm::vec3(pointLightPositions[i]);
        float farPlane = 25.0f;

        ubo.lightPos = glm::vec4(lightPos, farPlane);

        glm::mat4 shadowProj = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, farPlane);
        shadowProj[1][1] *= -1;

        ubo.shadowMatrices[0] = shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(1.0, 0.0, 0.0), glm::vec3(0.0, -1.0, 0.0));
        ubo.shadowMatrices[1] = shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(-1.0, 0.0, 0.0), glm::vec3(0.0, -1.0, 0.0));
        ubo.shadowMatrices[2] = shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(0.0, -1.0, 0.0), glm::vec3(0.0, 0.0, -1.0));
        ubo.shadowMatrices[3] = shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(0.0, 1.0, 0.0), glm::vec3(0.0, 0.0, 1.0));
        ubo.shadowMatrices[4] = shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(0.0, 0.0, 1.0), glm::vec3(0.0, -1.0, 0.0));
        ubo.shadowMatrices[5] = shadowProj * glm::lookAt(lightPos, lightPos + glm::vec3(0.0, 0.0, -1.0), glm::vec3(0.0, -1.0, 0.0));

        // 写入对应索引的 Buffer
        memcpy(pointShadowUniformBuffersMapped[currentImage][i], &ubo, sizeof(ubo));
    }
}

void PBRApplication::loadNode(const tinygltf::Node& inputNode, const tinygltf::Model& inputModel, Node* parentNode, std::vector<uint32_t>& indexBuffer, std::vector<Vertex>& vertexBuffer) {
    Node* node = new Node{};
    node->parent = parentNode;
    node->matrix = glm::mat4(1.0f);
    node->name = inputNode.name;

    // 1. 获取节点的局部变换矩阵 (Matrix 或 T/R/S)
    if (inputNode.matrix.size() == 16) {
        node->matrix = glm::make_mat4(inputNode.matrix.data());
    }
    else {
        // 如果没有直接提供 matrix，则由 T/R/S 组合
        glm::vec3 translation = glm::vec3(0.0f);
        glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 scale = glm::vec3(1.0f);

        if (inputNode.translation.size() == 3)
            translation = glm::make_vec3(inputNode.translation.data());
        if (inputNode.rotation.size() == 4)
            rotation = glm::make_quat(inputNode.rotation.data());
        if (inputNode.scale.size() == 3)
            scale = glm::make_vec3(inputNode.scale.data());

        node->matrix = glm::translate(glm::mat4(1.0f), translation) * glm::mat4(rotation) * glm::scale(glm::mat4(1.0f), scale);
    }

    // 2. 处理该节点的 Mesh (如果有)
    if (inputNode.mesh > -1) {
        const tinygltf::Mesh& gltfMesh = inputModel.meshes[inputNode.mesh];
        node->mesh = new Mesh{};
        node->mesh->name = gltfMesh.name;

        // 遍历 Mesh 的所有 Primitives (子网格)
        for (size_t i = 0; i < gltfMesh.primitives.size(); i++) {
            const tinygltf::Primitive& gltfPrim = gltfMesh.primitives[i];

            // 我们只支持三角形列表
            if (gltfPrim.mode != TINYGLTF_MODE_TRIANGLES) continue;

            Primitive newPrim{};
            newPrim.firstIndex = static_cast<uint32_t>(indexBuffer.size());
            newPrim.materialIndex = gltfPrim.material; // 记录材质索引，稍后处理

            // --- 读取索引数据 (Indices) ---
            {
                const tinygltf::Accessor& accessor = inputModel.accessors[gltfPrim.indices];
                const tinygltf::BufferView& bufferView = inputModel.bufferViews[accessor.bufferView];
                const tinygltf::Buffer& buffer = inputModel.buffers[bufferView.buffer];

                newPrim.indexCount = static_cast<uint32_t>(accessor.count);
                const void* dataPtr = &(buffer.data[accessor.byteOffset + bufferView.byteOffset]);

                // glTF 索引可能是 u16 或 u32，我们需要统一转为 u32
                switch (accessor.componentType) {
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
                    const uint32_t* buf = static_cast<const uint32_t*>(dataPtr);
                    for (size_t index = 0; index < accessor.count; index++) {
                        indexBuffer.push_back(buf[index] + static_cast<uint32_t>(vertexBuffer.size()));
                    }
                    break;
                }
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
                    const uint16_t* buf = static_cast<const uint16_t*>(dataPtr);
                    for (size_t index = 0; index < accessor.count; index++) {
                        indexBuffer.push_back(buf[index] + static_cast<uint32_t>(vertexBuffer.size()));
                    }
                    break;
                }
                case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: { // 【新增】
                    const uint8_t* buf = static_cast<const uint8_t*>(dataPtr);
                    for (size_t index = 0; index < accessor.count; index++) {
                        indexBuffer.push_back(buf[index] + static_cast<uint32_t>(vertexBuffer.size()));
                    }
                    break;
                }
                }

            }

            // --- 读取顶点属性 (Attributes) ---
            // 为了简单，我们假设 POSITION, NORMAL, TEXCOORD_0 都存在
            const float* positionBuffer = nullptr;
            const float* normalBuffer = nullptr;
            const float* texCoordsBuffer = nullptr;
            const float* tangentBuffer = nullptr;
            const float* colorBuffer = nullptr;
            if (gltfPrim.attributes.find("COLOR_0") != gltfPrim.attributes.end()) {
                const tinygltf::Accessor& accessor = inputModel.accessors[gltfPrim.attributes.find("COLOR_0")->second];
                const tinygltf::BufferView& view = inputModel.bufferViews[accessor.bufferView];
                colorBuffer = reinterpret_cast<const float*>(&(inputModel.buffers[view.buffer].data[accessor.byteOffset + view.byteOffset]));
            }
            size_t vertexCount = 0;

            // 获取各属性的数据指针
            if (gltfPrim.attributes.find("POSITION") != gltfPrim.attributes.end()) {
                const tinygltf::Accessor& accessor = inputModel.accessors[gltfPrim.attributes.find("POSITION")->second];
                const tinygltf::BufferView& view = inputModel.bufferViews[accessor.bufferView];
                positionBuffer = reinterpret_cast<const float*>(&(inputModel.buffers[view.buffer].data[accessor.byteOffset + view.byteOffset]));
                vertexCount = accessor.count;
            }
            if (gltfPrim.attributes.find("NORMAL") != gltfPrim.attributes.end()) {
                const tinygltf::Accessor& accessor = inputModel.accessors[gltfPrim.attributes.find("NORMAL")->second];
                const tinygltf::BufferView& view = inputModel.bufferViews[accessor.bufferView];
                normalBuffer = reinterpret_cast<const float*>(&(inputModel.buffers[view.buffer].data[accessor.byteOffset + view.byteOffset]));
            }
            if (gltfPrim.attributes.find("TEXCOORD_0") != gltfPrim.attributes.end()) {
                const tinygltf::Accessor& accessor = inputModel.accessors[gltfPrim.attributes.find("TEXCOORD_0")->second];
                const tinygltf::BufferView& view = inputModel.bufferViews[accessor.bufferView];
                texCoordsBuffer = reinterpret_cast<const float*>(&(inputModel.buffers[view.buffer].data[accessor.byteOffset + view.byteOffset]));
            }
            if (gltfPrim.attributes.find("TANGENT") != gltfPrim.attributes.end()) {
                const tinygltf::Accessor& accessor = inputModel.accessors[gltfPrim.attributes.find("TANGENT")->second];
                const tinygltf::BufferView& view = inputModel.bufferViews[accessor.bufferView];
                tangentBuffer = reinterpret_cast<const float*>(&(inputModel.buffers[view.buffer].data[accessor.byteOffset + view.byteOffset]));
            }

            // 组装 Vertex 并添加到全局 buffer
            for (size_t v = 0; v < vertexCount; v++) {
                Vertex vert{};
                vert.pos = glm::make_vec3(&positionBuffer[v * 3]);
                vert.normal = normalBuffer ? glm::normalize(glm::vec3(normalBuffer[v * 3], normalBuffer[v * 3 + 1], normalBuffer[v * 3 + 2])) : glm::vec3(0.0f);
                vert.texCoord = texCoordsBuffer ? glm::make_vec2(&texCoordsBuffer[v * 2]) : glm::vec2(0.0f);
                // 这里不做 Y-flip，因为 tinygltf 读出来的 UV 通常符合 Vulkan 坐标系 (左上角原点)
                // 如果发现贴图反了，可以在这里用 1.0 - uv.y

                vert.color = glm::vec3(1.0f); // 默认白色

                // 处理切线 (如果有)
                if (tangentBuffer) {
                    vert.tangent = glm::make_vec3(&tangentBuffer[v * 4]);
                }
                else {
                    vert.tangent = glm::vec3(0.0f);
                }

                if (colorBuffer) {
                    // 假设是 vec3 或 vec4，这里取前3位
                    // 注意：这里简化处理，严谨的需要检查 accessor.type 是 VEC3 还是 VEC4
                    vert.color = glm::make_vec3(&colorBuffer[v * 3]); // 简单假设 VEC3
                    // 如果是 VEC4，你可以用 accessor.type 判断步长，这里暂略
                }
                else {
                    vert.color = glm::vec3(1.0f);
                }

                vertexBuffer.push_back(vert);
            }

            node->mesh->primitives.push_back(newPrim);
        }
    }

    // 3. 递归处理子节点
    if (parentNode) {
        parentNode->children.push_back(node);
    }
    else {
        nodes.push_back(node); // 根节点
    }
    linearNodes.push_back(node); // 记录到线性列表，方便管理

    for (int childIndex : inputNode.children) {
        loadNode(inputModel.nodes[childIndex], inputModel, node, indexBuffer, vertexBuffer);
    }
}

// --- 主加载函数 ---
void PBRApplication::loadGLTFFile(std::string filename) {
    tinygltf::Model gltfModel;
    tinygltf::TinyGLTF loader;
    std::string err;
    std::string warn;

    bool ret = false;
    if (filename.find(".glb") != std::string::npos) {
        ret = loader.LoadBinaryFromFile(&gltfModel, &err, &warn, filename); // 加载 .glb
    }
    else {
        ret = loader.LoadASCIIFromFile(&gltfModel, &err, &warn, filename); // 加载 .gltf
    }

    if (!warn.empty()) std::cout << "GLTF Warn: " << warn << std::endl;
    if (!err.empty()) std::cerr << "GLTF Error: " << err << std::endl;
    if (!ret) throw std::runtime_error("Failed to parse glTF file");

    // 清空现有数据
    vertices.clear();
    indices.clear();
    nodes.clear();
    linearNodes.clear(); // 别忘了清理内存 (delete nodes)，这里暂略

    loadGLTFMaterials(gltfModel);

    // 获取默认场景
    const tinygltf::Scene& scene = gltfModel.scenes[gltfModel.defaultScene > -1 ? gltfModel.defaultScene : 0];

    // 遍历场景根节点
    for (size_t i = 0; i < scene.nodes.size(); i++) {
        const tinygltf::Node& node = gltfModel.nodes[scene.nodes[i]];
        loadNode(node, gltfModel, nullptr, indices, vertices);
    }

    std::cout << "GLTF loaded: " << vertices.size() << " vertices, " << indices.size() << " indices." << std::endl;
}

void PBRApplication::drawNode(VkCommandBuffer commandBuffer, Node* node, glm::mat4 accumulatedTransform, VkPipelineLayout currentPipelineLayout, bool bindMaterials, uint32_t firstSet, int renderMode) {
    glm::mat4 globalTransform = accumulatedTransform * node->matrix;

    if (node->mesh) {
        for (const auto& primitive : node->mesh->primitives) {

            if (bindMaterials) { // 只在主渲染 Pass 进行过滤，阴影 Pass 不管
                bool isTransparent = false;
                // 检查当前 Primitive 使用的材质是否是 BLEND 模式
                if (primitive.materialIndex >= 0 && primitive.materialIndex < materials.size()) {
                    if (materials[primitive.materialIndex].alphaMode == ALPHAMODE_BLEND) {
                        isTransparent = true;
                    }
                }

                // 逻辑：
                // renderMode == 1 (不透明 Pass): 遇到透明物体 -> 跳过 (continue)
                if (renderMode == 1 && isTransparent) continue;

                // renderMode == 2 (透明 Pass): 遇到不透明物体 -> 跳过 (continue)
                if (renderMode == 2 && !isTransparent) continue;
            }


            // =========================================================
            // 修复点 1: 根据管线类型推送不同大小的 PushConstants
            // =========================================================
            if (bindMaterials) {
                // [主渲染通道]: 需要完整的材质参数 (104 bytes, Vert + Frag)
                MaterialPushConsts pc{};
                pc.modelMatrix = globalTransform;

                // 默认 Fallback 值
                pc.baseColorFactor = glm::vec4(1.0f);
                pc.metallicFactor = this->metallic;
                pc.roughnessFactor = this->roughness;
                pc.occlusionStrength = 1.0f;
                pc.useMetallicMap = 0;
                pc.useRoughnessMap = 0;
                pc.useNormalMap = 0;
                pc.useOcclusionMap = 0;

                // 如果有材质，填充材质参数
                if (primitive.materialIndex >= 0 && primitive.materialIndex < materials.size()) {
                    const auto& mat = materials[primitive.materialIndex];
                    pc.baseColorFactor = mat.baseColorFactor;
                    pc.metallicFactor = mat.metallicFactor;
                    pc.roughnessFactor = mat.roughnessFactor;
                    pc.occlusionStrength = mat.occlusionStrength;
                    pc.useMetallicMap = mat.useMetallicMap ? 1 : 0;
                    pc.useRoughnessMap = mat.useRoughnessMap ? 1 : 0;
                    pc.useNormalMap = mat.useNormalMap ? 1 : 0;
                    pc.useOcclusionMap = mat.useOcclusionMap ? 1 : 0;
                }

                vkCmdPushConstants(commandBuffer, currentPipelineLayout,
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0, sizeof(MaterialPushConsts), &pc);

            }
            else {
                // [阴影/天空盒通道]: 只需要模型矩阵 (64 bytes, Vert only)
                // 阴影管线定义时只给了 sizeof(mat4) 的空间，推多了会报错
                vkCmdPushConstants(commandBuffer, currentPipelineLayout,
                    VK_SHADER_STAGE_VERTEX_BIT,
                    0, sizeof(glm::mat4), &globalTransform);
            }

            // =========================================================
            // 修复点 2: 严格限制描述符绑定逻辑
            // =========================================================
            if (bindMaterials) {
                if (primitive.materialIndex >= 0 && primitive.materialIndex < materials.size()) {
                    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        currentPipelineLayout,
                        firstSet, // 使用传入的 Set 索引 (0 或 1)
                        1,
                        &materials[primitive.materialIndex].descriptorSets[currentFrame],
                        0, nullptr);
                }
                else {
                    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                        currentPipelineLayout,
                        firstSet, // 使用传入的 Set 索引
                        1,
                        &descriptorSets[currentFrame],
                        0, nullptr);
                }
            }
            // 如果 bindMaterials == false，什么都不做，直接用外部绑定的 Set (如阴影UBO)

            // 绘制
            vkCmdDrawIndexed(commandBuffer, primitive.indexCount, 1, primitive.firstIndex, 0, 0);
        }
    }

    for (Node* child : node->children) {
        drawNode(commandBuffer, child, globalTransform, currentPipelineLayout, bindMaterials, firstSet, renderMode);
    }
}

void PBRApplication::loadGLTFMaterials(const tinygltf::Model& model) {
    materials.clear(); // 清空旧材质
    std::cout << "Loading GLTF Materials..." << std::endl;

    for (const auto& mat : model.materials) {
        PBRMaterial pbrMat;
        pbrMat.name = mat.name;

        // 1. 读取基础参数
        if (mat.values.find("baseColorFactor") != mat.values.end()) {
            pbrMat.baseColorFactor = glm::make_vec4(mat.values.at("baseColorFactor").ColorFactor().data());
        }
        if (mat.values.find("metallicFactor") != mat.values.end()) {
            pbrMat.metallicFactor = (float)mat.values.at("metallicFactor").Factor();
        }
        if (mat.values.find("roughnessFactor") != mat.values.end()) {
            pbrMat.roughnessFactor = (float)mat.values.at("roughnessFactor").Factor();
        }

        // 2. 纹理加载辅助 Lambda
        // 自动处理 SRGB (颜色图) vs UNORM (数据图)
        auto loadTextureFromIndex = [&](int texIndex, bool isSRGB) -> Texture* {
            if (texIndex < 0 || texIndex >= model.textures.size()) return nullptr;

            int imageIndex = model.textures[texIndex].source;
            if (imageIndex < 0 || imageIndex >= model.images.size()) return nullptr;

            const tinygltf::Image& img = model.images[imageIndex];

            // 确定格式
            VkFormat format = isSRGB ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;

            // 情况 A: TinyGLTF 已经解码了数据 (raw pixels) -> 使用构造函数 3
            if (!img.image.empty()) {
                // 检查通道数：Vulkan 最好用 4 通道 (RGBA)。如果 gltf 里是 RGB (3通道)，需要手动补 A。
                if (img.component == 3) {
                    std::vector<unsigned char> rgba(img.width * img.height * 4);
                    const unsigned char* rgb = img.image.data();
                    for (size_t i = 0; i < img.width * img.height; i++) {
                        rgba[i * 4 + 0] = rgb[i * 3 + 0];
                        rgba[i * 4 + 1] = rgb[i * 3 + 1];
                        rgba[i * 4 + 2] = rgb[i * 3 + 2];
                        rgba[i * 4 + 3] = 255; // Alpha
                    }
                    // 使用转换后的数据
                    auto newTex = std::make_unique<Texture>(*this, (void*)rgba.data(), img.width, img.height, format);
                    Texture* ptr = newTex.get();
                    loadedTextures.push_back(std::move(newTex));
                    return ptr;
                }
                else {
                    // 或者是 RGBA，直接用
                    auto newTex = std::make_unique<Texture>(*this, (void*)img.image.data(), img.width, img.height, format);
                    Texture* ptr = newTex.get();
                    loadedTextures.push_back(std::move(newTex));
                    return ptr;
                }
            }
            // 情况 B: 未解码的 BufferView (PNG/JPG 数据) -> 使用构造函数 2
            else if (img.bufferView >= 0) {
                const tinygltf::BufferView& view = model.bufferViews[img.bufferView];
                const unsigned char* data = &model.buffers[view.buffer].data[view.byteOffset];

                auto newTex = std::make_unique<Texture>(*this, (const void*)data, view.byteLength);
                Texture* ptr = newTex.get();
                loadedTextures.push_back(std::move(newTex));
                return ptr;
            }

            return nullptr;
            };

        // 3. 加载各类型纹理
        // Base Color (SRGB)
        if (mat.values.find("baseColorTexture") != mat.values.end()) {
            pbrMat.baseColorTexture = loadTextureFromIndex(mat.values.at("baseColorTexture").TextureIndex(), true);
        }
        // Metallic-Roughness (Linear/UNORM)
        if (mat.values.find("metallicRoughnessTexture") != mat.values.end()) {
            pbrMat.metallicRoughnessTexture = loadTextureFromIndex(mat.values.at("metallicRoughnessTexture").TextureIndex(), false);
        }
        // Normal (Linear/UNORM)
        if (mat.additionalValues.find("normalTexture") != mat.additionalValues.end()) {
            pbrMat.normalTexture = loadTextureFromIndex(mat.additionalValues.at("normalTexture").TextureIndex(), false);
        }
        // Occlusion (Linear/UNORM)
        if (mat.additionalValues.find("occlusionTexture") != mat.additionalValues.end()) {
            pbrMat.occlusionTexture = loadTextureFromIndex(mat.additionalValues.at("occlusionTexture").TextureIndex(), false);
        }
        // Emissive (SRGB)
        if (mat.additionalValues.find("emissiveTexture") != mat.additionalValues.end()) {
            pbrMat.emissiveTexture = loadTextureFromIndex(mat.additionalValues.at("emissiveTexture").TextureIndex(), true);
        }

        pbrMat.useMetallicMap = (pbrMat.metallicRoughnessTexture != nullptr);
        pbrMat.useRoughnessMap = (pbrMat.metallicRoughnessTexture != nullptr);
        pbrMat.useNormalMap = (pbrMat.normalTexture != nullptr);
        pbrMat.useOcclusionMap = (pbrMat.occlusionTexture != nullptr);
        pbrMat.useOcclusionMap = (pbrMat.occlusionTexture != nullptr);
        pbrMat.occlusionStrength = 1.0f;

        // 4. 创建描述符集 (占位，下一步实现)
        

        if (mat.alphaMode == "BLEND") {
            pbrMat.alphaMode = ALPHAMODE_BLEND;
        }
        else if (mat.alphaMode == "MASK") {
            pbrMat.alphaMode = ALPHAMODE_MASK;
        }
        else {
            pbrMat.alphaMode = ALPHAMODE_OPAQUE;
        }

        createMaterialDescriptorSets(pbrMat);

        materials.push_back(pbrMat);
    }
    std::cout << "Loaded " << materials.size() << " materials from GLTF." << std::endl;
}

void PBRApplication::reloadMaterialTexture(PBRMaterial& mat, Texture*& texPtr, std::string path, int binding) {
    vkDeviceWaitIdle(device);
    try {
        std::cout << "Reloading texture for material [" << mat.name << "]: " << path << std::endl;
        auto newTex = std::make_unique<Texture>(*this, path);
        Texture* rawPtr = newTex.get();
        loadedTextures.push_back(std::move(newTex)); // 接管内存

        texPtr = rawPtr; // 更新材质指针

        // 更新描述符集
        for (auto& set : mat.descriptorSets) {
            VkDescriptorImageInfo imageInfo{};
            imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            imageInfo.imageView = rawPtr->getImageView();
            imageInfo.sampler = rawPtr->getSampler();

            VkWriteDescriptorSet descriptorWrite{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
            descriptorWrite.dstSet = set;
            descriptorWrite.dstBinding = binding;
            descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            descriptorWrite.descriptorCount = 1;
            descriptorWrite.pImageInfo = &imageInfo;
            vkUpdateDescriptorSets(device, 1, &descriptorWrite, 0, nullptr);
        }
    }
    catch (const std::exception& e) {
        std::cerr << "Reload Error: " << e.what() << std::endl;
    }
}

void PBRApplication::createMaterialDescriptorSets(PBRMaterial& mat) {
    
}