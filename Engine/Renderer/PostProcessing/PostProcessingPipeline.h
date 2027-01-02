#pragma once

#include <glad/glad.h>
#include "PostProcessingShader.h"
#include "GpuPassTimer.h"
#include "CommonStructs.h"
#include "../../../Math/Vector3.h"
#include <cstdint>
#include <array>
#include <glm/glm.hpp>

class PostProcessingPipeline
{
public:
    enum class QualityLevel : uint8_t
    {
        Low = 0,
        Medium = 1,
        High = 2,
        Ultra = 3
    };

    PostProcessingPipeline();
    ~PostProcessingPipeline();

    bool Init(int width, int height);
    void Destroy();
    void Resize(int width, int height);
    void SetQuality(QualityLevel q);
    void InvalidateTemporalHistory() { m_TAAHistoryValid = false; }
    void ReleaseTemporalHistory();
    void SetTemporalHistoryUVOffset(const glm::vec2& offset) { m_TAAHistoryUVOffset = offset; }

    GLuint GetSceneFBO()    const { return m_SceneFBO; }
    GLuint GetSceneTex()    const { return m_SceneHDR; }
    GLuint GetSceneEmissionTex() const { return m_SceneEmission; }
    GLuint GetSceneDepth()  const { return m_SceneDepth; }
    bool IsValid() const { return m_Valid; }
    int GetWidth()  const { return m_Width; }
    int GetHeight() const { return m_Height; }
    void SetLUTTexture(GLuint texID);
    void SetElapsedTime(float t) { m_ElapsedTime = t; }
    void SetVolumeProfiling(bool enabled);
    struct VolumeProfile
    {
        uint64_t Count = 0;
        double SumMs = 0.0;
        double MaxMs = 0.0;
    };
    const VolumeProfile& GetVolumeProfile() const { return m_VolumeProfile; }
    void ResetVolumeProfile() { m_VolumeProfile = {}; }
    void SetVolumeShadows(const GLuint* maps, const glm::mat4* matrices,
                          const float* farPlanes, int count);
    void SetSunRadiance(const glm::vec3& radiance) { m_SunRadiance = radiance; }
    void SetLocalVolumes(const VolumetricLocalLight* lights, int count, const GLuint* maps, int mapCount);

    void Execute(const BlendedSettings& settings,
                 const glm::mat4& view,
                 const glm::mat4& projection,
                 const glm::vec3& cameraPosition,
                 GLuint targetFBO = 0,
                 GLuint sceneInputTexture = 0);

    void ExecuteFogOnly(const GlobalLightingSettings& lighting,
                        const glm::mat4& view,
                        const glm::mat4& projection,
                        const glm::vec3& cameraPosition,
                        GLuint targetFBO = 0);

    PostProcessingShader& Shader() { return m_Shader; }

private:
    bool CreateBuffers(int width, int height);
    bool EnsureTemporalBuffers();
    bool EnsureVolumeBuffer(int width, int height);
    bool EnsureVolumeHistory();
    void DestroyBuffers();

    void BlitToTarget(GLuint sourceTex, GLuint targetFBO);
    void DrawFullscreen();

    int m_Width = 0;
    int m_Height = 0;
    QualityLevel m_Quality = QualityLevel::High;
    float m_ElapsedTime = 0.0f;
    std::array<GLuint, 4> m_VolumeShadowMaps{};
    std::array<glm::mat4, 4> m_VolumeShadowMatrices{};
    std::array<float, 4> m_VolumeShadowFarPlanes{};
    int m_VolumeShadowCount = 0;
    glm::vec3 m_SunRadiance = glm::vec3(1.0f);
    std::array<VolumetricLocalLight, kMaxVolumetricLocalLights> m_LocalVolumes{};
    std::array<GLuint, kMaxVolumetricLocalShadowMaps> m_LocalVolumeMaps{};
    int m_LocalVolumeCount = 0;
    int m_LocalVolumeMapCount = 0;

    GLuint m_SceneFBO    = 0;
    GLuint m_SceneHDR    = 0;
    GLuint m_SceneEmission = 0;
    GLuint m_SceneDepth  = 0;
    GLuint m_VolumeFBO = 0;
    GLuint m_VolumeTex = 0;
    GLuint m_VolumeNoise = 0;
    GLuint m_VolumeHistoryFBO[2]{};
    GLuint m_VolumeHistoryColor[2]{};
    GLuint m_VolumeHistoryDepth[2]{};
    glm::mat4 m_PreviousVolumeVP{1.0f};
    bool m_VolumeHistoryValid = false;
    int m_VolumeHistoryIndex = 0;
    int m_VolumeWidth = 0;
    int m_VolumeHeight = 0;

    // Temporal history used only when TAA is enabled; invalidated on resize or toggle-off.
    GLuint m_TAAHistoryFBO = 0;
    GLuint m_TAAHistoryColor = 0;
    GLuint m_TAAHistoryDepthFBO = 0;
    GLuint m_TAAHistoryDepth = 0;
    bool m_TAAHistoryValid = false;
    glm::vec2 m_TAAHistoryUVOffset = glm::vec2(0.0f);

    GLuint m_PingPongFBO[2] = { 0, 0 };
    GLuint m_PingPongTex[2] = { 0, 0 };

    static constexpr int kBloomMips = 6;
    GLuint m_BloomExtractFBO = 0;
    GLuint m_BloomExtractTex = 0;
    GLuint m_BloomFBO[2]     = { 0, 0 };
    GLuint m_BloomTex[2]     = { 0, 0 };
    int     m_BloomMipWidth[kBloomMips]  = {};
    int     m_BloomMipHeight[kBloomMips] = {};

    GLuint m_LUTTex = 0;

    PostProcessingShader m_Shader;
    PostProcessingShader m_VolumeShader;
    PostProcessingShader m_VolumeResolveShader;
    GpuPassTimer m_VolumeTimer;
    bool m_ProfileVolume = false;
    uint64_t m_VolumeFrame = 0;
    VolumeProfile m_VolumeProfile;
    bool m_Valid = false;
};
