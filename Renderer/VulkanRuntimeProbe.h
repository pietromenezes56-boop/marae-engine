#pragma once

#include <iosfwd>

namespace VulkanRuntimeProbe
{
    // Validate the Vulkan loader and inspect each physical device for the
    // baseline currently required by Marae's Vulkan UI backend: Vulkan 1.0,
    // a graphics queue, and VK_KHR_swapchain. Presentation support is verified
    // later against the real GLFW window before switching away from OpenGL.
    bool RunDiagnostics(std::ostream& output);
}
