#pragma once

#include "../Engine/Renderer/PostProcessing/PostProcessingPipeline.h"
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <thread>
#include <chrono>
#include <cstdlib>

inline void APIENTRY VolumeBenchmarkDebugMessage(GLenum, GLenum, GLuint, GLenum severity,
                                                  GLsizei, const char* message, const void*)
{
    static int messages = 0;
    if (++messages > 12) return;
    if (severity == 0x9146 || severity == 0x9147)
        std::cerr << "[Volume GL debug] " << message << "\n";
}

// Repeatable synthetic OpenGL workload. No scene files are modified.
inline int RunVolumeGpuBenchmark(int width, int height)
{
    if (!glfwInit()) return 2;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    const bool debugGL = std::getenv("MARAE_BENCH_GL_DEBUG") != nullptr;
    if (debugGL) glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
    GLFWwindow* window = glfwCreateWindow(width, height, "Marae volume benchmark", nullptr, nullptr);
    if (!window) { glfwTerminate(); return 3; }
    glfwMakeContextCurrent(window);
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    { glfwDestroyWindow(window); glfwTerminate(); return 4; }
    using DebugCallback = void (APIENTRY *)(decltype(&VolumeBenchmarkDebugMessage), const void*);
    auto debugCallback = reinterpret_cast<DebugCallback>(glfwGetProcAddress("glDebugMessageCallback"));
    if (debugGL && debugCallback)
    {
        glEnable(0x92E0); // GL_DEBUG_OUTPUT
        glEnable(0x8242); // GL_DEBUG_OUTPUT_SYNCHRONOUS, benchmark diagnostics only
        debugCallback(VolumeBenchmarkDebugMessage, nullptr);
    }
    std::cout << "[Volume benchmark] " << glGetString(GL_RENDERER) << " "
              << width << "x" << height << "\n";
    int result = 0;
    {
        PostProcessingPipeline pipeline;
        if (!pipeline.Init(width, height)) result = 5;
        else
        {
            pipeline.SetVolumeProfiling(true);
            GLuint shadow = 0;
            glGenTextures(1, &shadow);
            glBindTexture(GL_TEXTURE_2D, shadow);
            constexpr int side = 256;
            std::array<float, side * side> depths{};
            for (int y = 0; y < side; ++y)
                for (int x = 0; x < side; ++x)
                    depths[y*side+x] = ((x/24 + y/40) % 3 == 0) ? 0.35f : 0.95f;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, side, side, 0, GL_RED, GL_FLOAT, depths.data());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glm::mat4 shadowMatrix(1.0f);
            if (std::getenv("MARAE_BENCH_SHADOW_COVERAGE"))
                shadowMatrix = glm::ortho(-60.0f, 60.0f, -60.0f, 60.0f, 0.1f, 160.0f) *
                    glm::lookAt(glm::vec3(30,60,30), glm::vec3(0,0,-30), glm::vec3(0,1,0));
            float farPlane = 120.0f;
            pipeline.SetVolumeShadows(&shadow, &shadowMatrix, &farPlane, 1);
            pipeline.SetSunRadiance(glm::vec3(1.0f));
            BlendedSettings settings;
            settings.Global.VolumetricLightEnabled = true;
            const bool volumeOff = std::getenv("MARAE_BENCH_NO_VOLUME") != nullptr;
            if (volumeOff) settings.Global.VolumetricLightEnabled = false;
            settings.Global.VolumetricLightIntensity = 1.0f;
            settings.Global.VolumetricLightDensity = 0.06f;
            settings.Global.VolumetricLightMaxDistance = 120.0f;
            settings.Global.LightEffectsQuality = 3;
            settings.Global.VolumetricSteps = 24;
            if (const char* v = std::getenv("MARAE_BENCH_STEPS"))
                settings.Global.VolumetricSteps = std::clamp(std::atoi(v), 16, 24);
            if (const char* v = std::getenv("MARAE_BENCH_RESOLUTION"))
                settings.Global.VolumetricResolution = std::clamp(std::atoi(v), 0, 2);
            const bool moving = std::getenv("MARAE_BENCH_MOVING") != nullptr;
            const bool local = std::getenv("MARAE_BENCH_LOCAL") != nullptr;
            if (local)
            {
                VolumetricLocalLight light;
                light.Position = Vector3(0, 1, -5);
                light.Direction = Vector3(0, -0.2f, -1);
                light.Range = 12.0f;
                light.Intensity = 3.0f;
                light.Type = 1;
                light.InnerCos = 0.93f;
                light.OuterCos = 0.8f;
                pipeline.SetLocalVolumes(&light, 1, nullptr, 0);
            }
            const glm::mat4 view(1.0f);
            const glm::mat4 projection = glm::perspective(glm::radians(60.0f), float(width)/height, 0.1f, 500.0f);
            // A depth step exercises bilateral reconstruction and ray termination.
            glBindFramebuffer(GL_FRAMEBUFFER, pipeline.GetSceneFBO());
            glClearColor(0.15f, 0.15f, 0.15f, 1.0f);
            glClearDepth(0.998);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glEnable(GL_SCISSOR_TEST);
            glScissor(0, 0, width/2, height/2);
            glClearDepth(0.985);
            glClear(GL_DEPTH_BUFFER_BIT);
            glDisable(GL_SCISSOR_TEST);
            GpuPassTimer totalTimer;
            totalTimer.Init();
            double totalMs = 0.0;
            uint64_t totalCount = 0;
            for (int frame = 0; frame < 160; ++frame)
            {
                if (frame == 32) pipeline.ResetVolumeProfile();
                GpuPassTimer::Sample sample;
                while (totalTimer.Poll(sample))
                    if (sample.Frame >= 32) { totalMs += sample.Milliseconds; ++totalCount; }
                const glm::mat4 frameView = moving ? glm::translate(view, glm::vec3(0.02f * std::sin(frame * 0.04f), 0, 0)) : view;
                totalTimer.Begin(frame);
                pipeline.Execute(settings, frameView, projection, glm::vec3(0), 0);
                totalTimer.End();
                glFlush();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            const auto stats = pipeline.GetVolumeProfile();
            std::cout << "[Volume benchmark] total_samples=" << totalCount
                      << " total_mean_ms=" << (totalCount ? totalMs/totalCount : 0) << "\n";
            totalTimer.Destroy();
            std::cout << "[Volume benchmark] samples=" << stats.Count
                      << " mean_ms=" << (stats.Count ? stats.SumMs/stats.Count : 0)
                      << " max_ms=" << stats.MaxMs << "\n";
            if (!totalCount || (!volumeOff && !stats.Count)) result = 6;
            const GLenum error = glGetError();
            if (error != GL_NO_ERROR)
            {
                std::cerr << "[Volume benchmark] OpenGL error=" << error << "\n";
                result = 7;
            }
            glDeleteTextures(1, &shadow);
        }
    }
    glfwDestroyWindow(window);
    glfwTerminate();
    return result;
}
