# VkPBR - Vulkan Physically Based Renderer

**VkPBR** 是一个基于 **Vulkan API** 构建的高性能实时渲染引擎，专注于实现物理真实感渲染（Physically Based Rendering）。项目从零搭建了底层渲染架构，完整实现了金属度-粗糙度工作流，并集成了 IBL 预计算、全向阴影以及可视化调试工具，旨在探索现代图形 API 在高画质渲染中的应用。

## 核心功能 (Key Features)

- **物理真实感渲染 (PBR)**
  - 基于 **Cook-Torrance BRDF** 光照模型。
  - 支持 **Metallic-Roughness**（金属度-粗糙度）工作流。
  - 精确处理 Albedo、Normal、Metallic、Roughness、AO 五种材质贴图。
- **基于图像的照明 (IBL)**
  - 支持加载 `.hdr` 高动态范围环境贴图。
  - **实时预计算管线**：自动生成 Irradiance Map（漫反射）、Prefiltered Map（镜面反射）及 BRDF LUT。
  - 完美复现 Epic Games 的 Split Sum Approximation 环境光照算法。
- **阴影系统**
  - **点光源阴影**。
  - 利用 **Geometry Shader** 实现一次绘制六面 Cubemap。
  - 支持多点光源投影，配合 PCF (Percentage-Closer Filtering) 柔化阴影边缘。
- **现代渲染管线**
  - **MSAA (Multi-Sample Anti-Aliasing)** 多重采样抗锯齿。
  - **glTF 2.0** 模型加载与复杂场景图（Scene Graph）解析。
  - **Double Buffering**：多帧并行渲染（Frames in Flight），最大化 CPU/GPU 利用率。
- **交互式调试**
  - 集成 **Dear ImGui**，支持运行时 UI 交互。
  - **热重载 (Hot-Reloading)**：支持运行时动态切换纹理、调整材质参数（金/粗/AO）。
  - **自由漫游相机**：支持 WASD + 鼠标控制场景漫游。

## 关键技术 (Tech Stack)

- **Graphics API**: Vulkan 1.3
- **Language**: C++17
- **Windowing**: GLFW
- **Math**: GLM
- **GUI**: Dear ImGui
- **Asset Loading**: TinyGLTF (Models), stb_image (Textures)

------

## 系统运行流程 (System Workflow)

> 此部分详细描述了 `PBRApplication::run()` 的执行逻辑，用于梳理核心管线的初始化与渲染循环。

### 1. 初始化阶段 (Initialization)

程序启动后，首先调用 `initWindow` 初始化 GLFW 窗口，随后进入 `initVulkan` 执行核心初始化：

1. **基础组件构建** (`VulkanBase::initVulkanBase`)

   - 创建 Vulkan Instance、Debug Messenger。
   - 选择 Physical Device（评分机制），创建 Logical Device。
   - 创建 Surface 和 SwapChain（支持窗口大小重置）。

2. **资源准备**

   - **RenderPass 创建**：定义颜色附件（MSAA）、深度附件和 Resolve 附件。
   - **Shadow Resources**：为每个点光源创建 `R32_SFLOAT` 格式的 Color Cubemap 和 Depth Cubemap，用于存储线性距离和深度测试。
   - **Pipelines 构建**：编译 SPV Shader，创建主 PBR 管线、阴影管线（含 Geometry Shader）、天空盒管线。
   - **Uniform Buffers**：创建 UBO 缓冲区并映射内存（Persistent Mapping），用于传输 MVP 矩阵和光照数据。

3. **IBL 预计算管线 (The "One-Time" Bake)**

   - *这是一个自动执行的一次性流程，位于 `setupIBL`：*

   1. **加载 HDR**：读取 `.hdr` 文件至 CPU，创建临时纹理。
   2. **HDR -> Cubemap**：运行 Compute/Graphics 管道将等距柱状图（Equirectangular）展开为 6 面 Cubemap (`envCubemapImage`)。
   3. **Irradiance Map 生成**：对 Cubemap 进行卷积，生成低频漫反射辐照度图。
   4. **Prefiltered Map 生成**：根据粗糙度（Roughness）生成多级 Mipmaps，存储高频镜面反射数据。
   5. **BRDF LUT 生成**：通过离屏渲染预计算 2D 查找表（Look-Up Table）。

   - *注：所有生成过程使用 `SingleTimeCommands` 提交，并包含必要的 Image Layout Transition。*

4. **场景与描述符绑定**

   - **模型加载**：使用 `TinyGLTF` 解析场景，上传 Vertex/Index Buffer 到 GPU (Device Local)。
   - **Descriptor Pool**：根据材质数量动态分配足够大的描述符池。
   - **Descriptor Sets 更新**：将 UBO、各种纹理（Albedo/Normal/PBR）、IBL 贴图（Irradiance/Prefilter/LUT）以及阴影贴图数组绑定到 Descriptor Sets。

### 2. 渲染循环 (Main Loop)

进入 `mainLoop()`，只要窗口未关闭，持续执行 `drawFrame()`：

1. **同步等待 (Synchronization)**
   - 等待上一帧的 Fence (`inFlightFences`) 归位，确保 CPU 不会覆盖 GPU 正在使用的资源。
   - 获取 SwapChain 的下一张图片索引 (`imageIndex`)。
2. **数据更新 (Update State)**
   - **Camera & Input**：处理键盘鼠标输入，更新相机 View/Projection 矩阵。
   - **Uniforms**：更新 UBO 数据（相机矩阵、光源位置/颜色、材质参数滑块值）。
   - **Shadow Uniforms**：计算每个点光源的 6 个 View-Projection 矩阵（用于 Cubemap 投影）。
3. **命令录制 (Record Command Buffer)**
   - **Pass 1: Shadow Map Generation (Off-screen)**
     - 遍历所有开启的点光源。
     - 绑定 `pointShadowPipeline` 和 `pointShadowFramebuffers`。
     - 利用 **Geometry Shader** 将图元一次性分发到 Cubemap 的 6 个 Layer。
     - 输出线性深度（距离）到 R32 浮点纹理。
   - **Pass 2: Main Lighting Pass (On-screen)**
     - 绑定主 `renderPass` 和 `graphicsPipeline`。
     - **Bind Descriptors**：绑定全局资源（UBO, IBL, Shadows）和材质特定资源（Albedo, Normal 等）。
     - **Push Constants**：推送当前物体的 Model Matrix 和材质属性（金/粗/AO）。
     - 绘制场景物体（PBR Shading）。
     - 绘制天空盒（Skybox）。
   - **Pass 3: UI Overlay**
     - 绘制 ImGui 界面（材质编辑器、性能监控）。
4. **提交与呈现 (Submit & Present)**
   - 将 Command Buffer 提交至 Graphics Queue。
   - 请求 Present Queue 将渲染结果显示到屏幕。
   - 处理窗口大小变化（Resize），必要时重建 SwapChain。

### 3. 资源清理 (Cleanup)

程序退出前调用 `vkDeviceWaitIdle`，随后按创建顺序的**逆序**销毁所有 Vulkan 对象（Pipelines -> Buffers -> Textures -> Device -> Instance），确保无内存泄漏。

------

## 操作说明 (Controls)

- **W / A / S / D**: 前后左右移动相机。
- **Space / Shift**: 垂直升降相机。
- **方向键**: 旋转相机视角。
- **GUI 面板**:
  - `Materials List`: 选择并编辑材质参数（BaseColor, Metallic, Roughness, AO）。
  - `Texture Loader`: 实时加载硬盘上的纹理文件并应用到当前材质。
  - `Light Manager`: 独立控制 4 个点光源的开关、颜色和位置。
  - `IBL Settings`: 切换天空盒显示/隐藏，控制 IBL 光照强度。

## 演示视频

<video src="Example.mp4"></video>