#pragma once

// Graphics API used for the editor's visible presentation surface.
// In Vulkan mode the scene is currently rendered by the OpenGL compatibility
// renderer, uploaded to Vulkan images, and composed with the editor UI.
enum class GraphicsAPI : int
{
    OpenGL = 0,
    Vulkan = 1
};

// User preference is kept separate from the backend currently presenting the
// editor. Hybrid presentation is active; native Vulkan scene passes are still
// a separate migration task.
enum class RendererMode : int
{
    Automatic = 0,
    OpenGLOnly = 1,
    Hybrid = 2,
    VulkanOnly = 3
};
