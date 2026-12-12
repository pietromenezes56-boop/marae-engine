#pragma once

#include <memory>
#include <cstdint>

struct GLFWwindow;
struct ImDrawData;

class VulkanImGuiRenderer
{
public:
    VulkanImGuiRenderer();
    ~VulkanImGuiRenderer();

    VulkanImGuiRenderer(const VulkanImGuiRenderer&) = delete;
    VulkanImGuiRenderer& operator=(const VulkanImGuiRenderer&) = delete;

    bool Initialize(GLFWwindow* window);
    // Uploads the legacy scene framebuffer to a sampled Vulkan image so the
    // Vulkan swapchain can present the complete editor viewport.
    bool UploadSceneTexture(const uint8_t* rgbaPixels, int width, int height);
    std::uint64_t GetSceneTextureId() const;
    bool Render(ImDrawData* drawData);
    void Shutdown();
    bool IsInitialized() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_Impl;
};
