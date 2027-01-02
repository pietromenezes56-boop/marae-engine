#include "PostProcessingPipeline.h"
#include "VolumeBlueNoise.h"
#include <algorithm>

void PostProcessingPipeline::SetLocalVolumes(const VolumetricLocalLight* lights,
    int count, const GLuint* maps, int mapCount)
{
    m_LocalVolumeCount = std::clamp(count, 0, kMaxVolumetricLocalLights);
    m_LocalVolumeMapCount = std::clamp(mapCount, 0, kMaxVolumetricLocalShadowMaps);
    for (int i = 0; i < m_LocalVolumeCount; ++i) m_LocalVolumes[i] = lights[i];
    for (int i = 0; i < m_LocalVolumeMapCount; ++i) m_LocalVolumeMaps[i] = maps[i];
}

void PostProcessingPipeline::SetVolumeShadows(const GLuint* maps,
    const glm::mat4* matrices, const float* farPlanes, int count)
{
    m_VolumeShadowCount = std::clamp(count, 0, 4);
    for (int i = 0; i < m_VolumeShadowCount; ++i)
    {
        m_VolumeShadowMaps[i] = maps[i];
        m_VolumeShadowMatrices[i] = matrices[i];
        m_VolumeShadowFarPlanes[i] = farPlanes[i];
    }
}
#include "../../../Renderer/FullscreenQuad/FullscreenQuad.h"
#include <glad/glad.h>
#include <iostream>
#include <cmath>
#include <cstdlib>
#include <glm/gtc/matrix_inverse.hpp>

namespace
{
    GLuint CreateHDRTexture(int w, int h)
    {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return tex;
    }

    GLuint CreateDepthTexture(int w, int h)
    {
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, w, h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return tex;
    }

    GLuint CreateHalfSizeHDR(int w, int h)
    {
        int hw = std::max(1, w / 2);
        int hh = std::max(1, h / 2);
        return CreateHDRTexture(hw, hh);
    }
}

PostProcessingPipeline::PostProcessingPipeline() = default;

PostProcessingPipeline::~PostProcessingPipeline()
{
    Destroy();
}

void PostProcessingPipeline::SetQuality(QualityLevel q)
{
    m_Quality = q;
}

void PostProcessingPipeline::SetVolumeProfiling(bool enabled)
{
    m_ProfileVolume = enabled;
    if (enabled) m_VolumeTimer.Init();
    else m_VolumeTimer.Destroy();
}

bool PostProcessingPipeline::Init(int width, int height)
{
    Destroy();
    if (!m_Shader.Create() || !m_VolumeShader.CreateVolumeProgram(false) ||
        !m_VolumeResolveShader.CreateVolumeProgram(true))
    {
        std::cerr << "[PostProcessingPipeline] Falha ao compilar shaders de post-processamento." << std::endl;
        return false;
    }
    const bool ok = CreateBuffers(width, height);
    glGenTextures(1, &m_VolumeNoise);
    glBindTexture(GL_TEXTURE_2D, m_VolumeNoise);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 32, 32, 0, GL_RED, GL_UNSIGNED_BYTE, kVolumeBlueNoise);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    FullscreenQuad::Instance().Init();
    m_Valid = ok;
    if (const char* profile = std::getenv("MARAE_VOLUME_PROFILE"))
        if (profile[0] == '1') SetVolumeProfiling(true);
    return ok;
}

void PostProcessingPipeline::Destroy()
{
    m_VolumeTimer.Destroy();
    if (m_VolumeNoise) { glDeleteTextures(1, &m_VolumeNoise); m_VolumeNoise = 0; }
    m_Shader.Destroy();
    m_VolumeShader.Destroy();
    m_VolumeResolveShader.Destroy();
    DestroyBuffers();
    m_Width = 0;
    m_Height = 0;
    m_Valid = false;
}

void PostProcessingPipeline::DestroyBuffers()
{
    auto delTex = [](GLuint& t) { if (t) { glDeleteTextures(1, &t); t = 0; } };
    auto delFBO = [](GLuint& f) { if (f) { glDeleteFramebuffers(1, &f); f = 0; } };

    delFBO(m_SceneFBO);    delTex(m_SceneHDR);    delTex(m_SceneEmission); delTex(m_SceneDepth);
    delFBO(m_VolumeFBO); delTex(m_VolumeTex);
    for (int i = 0; i < 2; ++i)
    {
        delFBO(m_VolumeHistoryFBO[i]);
        delTex(m_VolumeHistoryColor[i]); delTex(m_VolumeHistoryDepth[i]);
    }
    m_VolumeHistoryValid = false;
    m_VolumeWidth = m_VolumeHeight = 0;
    delFBO(m_TAAHistoryFBO); delTex(m_TAAHistoryColor);
    delFBO(m_TAAHistoryDepthFBO); delTex(m_TAAHistoryDepth);
    m_TAAHistoryValid = false;

    for (int i = 0; i < 2; ++i) { delFBO(m_PingPongFBO[i]); delTex(m_PingPongTex[i]); }
    delFBO(m_BloomExtractFBO); delTex(m_BloomExtractTex);
    for (int i = 0; i < 2; ++i) { delFBO(m_BloomFBO[i]); delTex(m_BloomTex[i]); }
}

bool PostProcessingPipeline::EnsureVolumeBuffer(int width, int height)
{
    if (m_VolumeFBO && width == m_VolumeWidth && height == m_VolumeHeight) return true;
    glDeleteFramebuffers(2, m_VolumeHistoryFBO);
    glDeleteTextures(2, m_VolumeHistoryColor);
    glDeleteTextures(2, m_VolumeHistoryDepth);
    std::fill_n(m_VolumeHistoryFBO, 2, 0);
    std::fill_n(m_VolumeHistoryColor, 2, 0);
    std::fill_n(m_VolumeHistoryDepth, 2, 0);
    m_VolumeHistoryValid = false;
    GLint oldFbo = 0, oldTexture = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFbo);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    if (m_VolumeFBO) glDeleteFramebuffers(1, &m_VolumeFBO);
    if (m_VolumeTex) glDeleteTextures(1, &m_VolumeTex);
    m_VolumeTex = CreateHDRTexture(width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &m_VolumeFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, m_VolumeFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_VolumeTex, 0);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, oldFbo);
    glBindTexture(GL_TEXTURE_2D, oldTexture);
    if (!ok)
    {
        glDeleteFramebuffers(1, &m_VolumeFBO); m_VolumeFBO = 0;
        glDeleteTextures(1, &m_VolumeTex); m_VolumeTex = 0;
        m_VolumeWidth = m_VolumeHeight = 0;
        return false;
    }
    m_VolumeWidth = width; m_VolumeHeight = height;
    return true;
}

bool PostProcessingPipeline::EnsureVolumeHistory()
{
    if (m_VolumeHistoryFBO[0] && m_VolumeHistoryFBO[1]) return true;
    GLint oldFbo = 0, oldTexture = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFbo);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    bool ok = true;
    for (int i = 0; i < 2; ++i)
    {
        m_VolumeHistoryColor[i] = CreateHDRTexture(m_VolumeWidth, m_VolumeHeight);
        glGenTextures(1, &m_VolumeHistoryDepth[i]);
        glBindTexture(GL_TEXTURE_2D, m_VolumeHistoryDepth[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32F, m_VolumeWidth, m_VolumeHeight, 0, GL_RED, GL_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &m_VolumeHistoryFBO[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_VolumeHistoryFBO[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_VolumeHistoryColor[i], 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_VolumeHistoryDepth[i], 0);
        const GLenum attachments[] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
        glDrawBuffers(2, attachments);
        ok = ok && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, oldFbo);
    glBindTexture(GL_TEXTURE_2D, oldTexture);
    if (!ok)
    {
        glDeleteFramebuffers(2, m_VolumeHistoryFBO);
        glDeleteTextures(2, m_VolumeHistoryColor);
        glDeleteTextures(2, m_VolumeHistoryDepth);
        std::fill_n(m_VolumeHistoryFBO, 2, 0);
        std::fill_n(m_VolumeHistoryColor, 2, 0);
        std::fill_n(m_VolumeHistoryDepth, 2, 0);
    }
    return ok;
}

bool PostProcessingPipeline::CreateBuffers(int width, int height)
{
    DestroyBuffers();
    m_Width  = std::max(1, width);
    m_Height = std::max(1, height);

    // 1. Scene HDR target RGBA16F + Depth32F
    {
        m_SceneHDR = CreateHDRTexture(m_Width, m_Height);
        m_SceneEmission = CreateHDRTexture(m_Width, m_Height);
        m_SceneDepth = CreateDepthTexture(m_Width, m_Height);
        glGenFramebuffers(1, &m_SceneFBO);
        glBindFramebuffer(GL_FRAMEBUFFER, m_SceneFBO);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_SceneHDR, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, m_SceneEmission, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,  GL_TEXTURE_2D, m_SceneDepth, 0);
        const GLenum db[] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
        glDrawBuffers(2, db);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            std::cerr << "[PostProcessingPipeline] Scene FBO incomplete." << std::endl;
            return false;
        }
    }

    // 2. Ping-pong RGBA16F (full-size) for intermediate passes
    for (int i = 0; i < 2; ++i)
    {
        m_PingPongTex[i] = CreateHDRTexture(m_Width, m_Height);
        glGenFramebuffers(1, &m_PingPongFBO[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, m_PingPongFBO[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_PingPongTex[i], 0);
        const GLenum db = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &db);
    }

    // 3. Bloom downsampled targets
    {
        m_BloomExtractTex = CreateHalfSizeHDR(m_Width, m_Height);
        glGenFramebuffers(1, &m_BloomExtractFBO);
        glBindFramebuffer(GL_FRAMEBUFFER, m_BloomExtractFBO);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_BloomExtractTex, 0);
        const GLenum db = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &db);

        for (int i = 0; i < 2; ++i)
        {
            m_BloomTex[i] = CreateHalfSizeHDR(m_Width, m_Height);
            glGenFramebuffers(1, &m_BloomFBO[i]);
            glBindFramebuffer(GL_FRAMEBUFFER, m_BloomFBO[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_BloomTex[i], 0);
            const GLenum db2 = GL_COLOR_ATTACHMENT0;
            glDrawBuffers(1, &db2);
        }
        for (int m = 0; m < kBloomMips; ++m)
        {
            int div = 1 << (m + 1);
            m_BloomMipWidth[m]  = std::max(1, m_Width  / div);
            m_BloomMipHeight[m] = std::max(1, m_Height / div);
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

bool PostProcessingPipeline::EnsureTemporalBuffers()
{
    if (m_TAAHistoryFBO != 0 && m_TAAHistoryDepthFBO != 0 &&
        m_TAAHistoryColor != 0 && m_TAAHistoryDepth != 0)
        return true;

    GLint previousFramebuffer = 0;
    GLint previousTexture = 0;
    GLint previousActiveTexture = GL_TEXTURE0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousActiveTexture);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);

    m_TAAHistoryColor = CreateHDRTexture(m_Width, m_Height);
    glGenFramebuffers(1, &m_TAAHistoryFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, m_TAAHistoryFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_TAAHistoryColor, 0);
    const GLenum historyColorBuffer = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &historyColorBuffer);
    const bool historyColorComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    m_TAAHistoryDepth = CreateDepthTexture(m_Width, m_Height);
    glGenFramebuffers(1, &m_TAAHistoryDepthFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, m_TAAHistoryDepthFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_TAAHistoryDepth, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool historyDepthComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
    glActiveTexture(static_cast<GLenum>(previousActiveTexture));

    if (!historyColorComplete || !historyDepthComplete)
    {
        std::cerr << "[PostProcessingPipeline] TAA history framebuffer unavailable; temporal AA will be skipped." << std::endl;
        ReleaseTemporalHistory();
        return false;
    }
    m_TAAHistoryValid = false;
    return true;
}

void PostProcessingPipeline::ReleaseTemporalHistory()
{
    if (m_TAAHistoryFBO != 0) glDeleteFramebuffers(1, &m_TAAHistoryFBO);
    if (m_TAAHistoryColor != 0) glDeleteTextures(1, &m_TAAHistoryColor);
    if (m_TAAHistoryDepthFBO != 0) glDeleteFramebuffers(1, &m_TAAHistoryDepthFBO);
    if (m_TAAHistoryDepth != 0) glDeleteTextures(1, &m_TAAHistoryDepth);
    m_TAAHistoryFBO = 0;
    m_TAAHistoryColor = 0;
    m_TAAHistoryDepthFBO = 0;
    m_TAAHistoryDepth = 0;
    m_TAAHistoryValid = false;
}

void PostProcessingPipeline::Resize(int width, int height)
{
    if (width <= 0 || height <= 0) return;
    if (width == m_Width && height == m_Height) return;
    CreateBuffers(width, height);
}

void PostProcessingPipeline::SetLUTTexture(GLuint texID)
{
    m_LUTTex = texID;
}

void PostProcessingPipeline::DrawFullscreen()
{
    FullscreenQuad::Instance().Draw();
}

void PostProcessingPipeline::BlitToTarget(GLuint sourceTex, GLuint targetFBO)
{
    GLint prevFBO = 0;
    GLint vp[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_VIEWPORT, vp);

    glBindFramebuffer(GL_FRAMEBUFFER, targetFBO);
    glViewport(0, 0, m_Width, m_Height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    // Usar tone map + gamma fallback simples via shader dedicado
    m_Shader.UseToneMapOnlyPass();
    // Settings são passados diretamente? No fallback, faz blit neutral:
    // Usar composite pass como 'blit neutro' é mais seguro — porém para
    // um blit simples quando pp está desligado, usamos um tone map only
    // com tone desabilitado e gamma 1.0 se não houver configuração.
    // Em vez disso, faremos blit de textura via FBO.

    // Revert: blit de framebuffer clona o buffer sem filtragem apropriada;
    // melhor usar shader fullscreen para garantir conversão correta.
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sourceTex);
    DrawFullscreen();
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
}

void PostProcessingPipeline::Execute(const BlendedSettings& settings,
                                    const glm::mat4& view,
                                    const glm::mat4& projection,
                                    const glm::vec3& cameraPosition,
                                    GLuint targetFBO,
                                    GLuint sceneInputTexture)
{
    if (!m_Valid) return;

    GLuint compositeInput = sceneInputTexture != 0 ? sceneInputTexture : m_SceneHDR;
    BlendedSettings compositeSettings = settings;
    if (settings.Global.TemporalAAEnabled && EnsureTemporalBuffers())
    {
        // Temporal accumulation must happen in scene-linear color before tone
        // mapping and grading. Keep its result in ping-pong target 1, then run
        // the visual filters over that resolved image exactly once.
        ExecuteFogOnly(settings.Global, view, projection, cameraPosition, m_PingPongFBO[1]);
        compositeInput = m_PingPongTex[1];
        compositeSettings.Global.FogEnabled = false;
        compositeSettings.Global.ScreenSpaceAOEnabled = false;
        compositeSettings.Global.ScreenSpaceReflectionsEnabled = false;
        compositeSettings.Global.TemporalAAEnabled = false;
    }

    GLint prevFBO = 0;
    GLint vp[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_VIEWPORT, vp);
    GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    GLboolean blend = glIsEnabled(GL_BLEND);
    GLboolean cull = glIsEnabled(GL_CULL_FACE);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    const float vw = (float)m_Width;
    const float vh = (float)m_Height;

    // Determine se PP completo é necessário
    bool hasBloom = settings.Bloom.Enabled && settings.Bloom.Intensity > 0.0001f;

    // ---- PASSO 1: BLOOM EXTRACT + BLUR ----
    GLuint bloomResultTex = 0;
    if (hasBloom)
    {
        int hw = std::max(1, m_Width  / 2);
        int hh = std::max(1, m_Height / 2);

        // 1a. Extrair bright pass -> ExtractTex
        glBindFramebuffer(GL_FRAMEBUFFER, m_BloomExtractFBO);
        glViewport(0, 0, hw, hh);
        m_Shader.UseBloomExtractPass();
        m_Shader.SetBloom(settings.Bloom);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, compositeInput);
        DrawFullscreen();

        // 1b. Blur gaussiano separável em pares (H + V) por mip
        GLuint srcTex  = m_BloomExtractTex;
        GLuint srcW = hw, srcH = hh;
        int passes = 2;
        switch (m_Quality)
        {
            case QualityLevel::Low:    passes = 1; break;
            case QualityLevel::Medium: passes = 2; break;
            case QualityLevel::High:   passes = 3; break;
            case QualityLevel::Ultra:  passes = 4; break;
        }
        GLuint readTex = srcTex;
        for (int p = 0; p < passes; ++p)
        {
            // Horizontal -> BloomFBO[0]
            glBindFramebuffer(GL_FRAMEBUFFER, m_BloomFBO[0]);
            glViewport(0, 0, srcW, srcH);
            m_Shader.UseBloomBlurPass(true);
            m_Shader.SetViewportSize((float)srcW, (float)srcH);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, readTex);
            DrawFullscreen();

            // Vertical -> BloomFBO[1]
            glBindFramebuffer(GL_FRAMEBUFFER, m_BloomFBO[1]);
            glViewport(0, 0, srcW, srcH);
            m_Shader.UseBloomBlurPass(false);
            m_Shader.SetViewportSize((float)srcW, (float)srcH);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, m_BloomTex[0]);
            DrawFullscreen();

            readTex = m_BloomTex[1];
        }
        bloomResultTex = readTex;
    }

    // ---- PASSO 2: COMPOSITE FINAL (ColorGrading, LUT, TM, Vignette, Grain, Chromatic, DoF, Sharpen, LensDistort) ----
    glBindFramebuffer(GL_FRAMEBUFFER, targetFBO);
    glViewport(0, 0, m_Width, m_Height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    m_Shader.UseCompositePass();
    m_Shader.SetFogOnlyPass(false);
    m_Shader.SetViewportSize(vw, vh);
    m_Shader.SetElapsedTime(m_ElapsedTime);
    m_Shader.SetFogCamera(glm::inverse(projection), glm::inverse(view), projection, cameraPosition);
    m_Shader.SetVolumeShadows(m_VolumeShadowMatrices.data(),
                              m_VolumeShadowFarPlanes.data(), m_VolumeShadowCount);
    m_Shader.SetLocalVolumes(m_LocalVolumes.data(), m_LocalVolumeCount);
    m_Shader.SetTemporalHistoryValid(false);
    m_Shader.SetTemporalHistoryUVOffset(m_TAAHistoryUVOffset);
    m_Shader.SetAdvancedEffectQuality(static_cast<int>(m_Quality));

    glm::vec3 sunDir(compositeSettings.Global.SunDirection.X, compositeSettings.Global.SunDirection.Y, compositeSettings.Global.SunDirection.Z);
    if (glm::length(sunDir) > 0.0001f)
        sunDir = glm::normalize(sunDir);
    else
        sunDir = glm::vec3(-0.4f, -1.0f, -0.4f);

    glm::vec3 sunWorldPos = cameraPosition - sunDir * 1000.0f;
    glm::vec4 clipPos = projection * view * glm::vec4(sunWorldPos, 1.0f);

    glm::vec2 sunScreenPos(0.5f, 0.5f);
    bool sunInFront = (clipPos.w > 0.001f);
    if (sunInFront)
    {
        glm::vec3 ndc = glm::vec3(clipPos) / clipPos.w;
        sunScreenPos = glm::vec2(ndc.x, ndc.y) * 0.5f + 0.5f;
    }
    m_Shader.SetGodRaysSunScreen(sunScreenPos, sunInFront);
    // Direcao (mundo) em que a luz solar viaja: alimenta o scattering volumetrico
    // world-space e o lens flare.
    m_Shader.SetSunDirectionWorld(sunDir);
    m_Shader.SetSunRadiance(m_SunRadiance);

    // Calcula altitude do sol: dot com vetor "cima" negado (SunDirection aponta para baixo)
    // SunDirection = direcao em que o sol ilumina (aponta DA fonte para a cena).
    // altitude = quanto o sol esta acima do horizonte: 0 = horizonte, 1 = zenite.
    if (compositeSettings.Global.GodRaysEnabled)
    {
        // O sol fica na direcao oposta a SunDirection (que aponta para a cena)
        const glm::vec3 sunUp = -sunDir; // vetor apontando para a fonte luminosa
        float sunAltitude = glm::clamp(sunUp.y, 0.0f, 1.0f); // componente Y normalizada
        compositeSettings.Global.GodRaysSunAltitude = sunAltitude;
    }

    m_Shader.SetGlobalLighting(compositeSettings.Global);
    m_Shader.SetColorGrading(compositeSettings.Color);
    m_Shader.SetToneMapping(compositeSettings.Tone);
    m_Shader.SetLUT(compositeSettings.Lut);
    m_Shader.SetBloom(compositeSettings.Bloom);
    m_Shader.SetVignette(compositeSettings.Vignette);
    m_Shader.SetChromatic(compositeSettings.Chromatic);
    m_Shader.SetSharpen(compositeSettings.Sharpen);
    m_Shader.SetLensDistort(compositeSettings.LensDistortion);
    m_Shader.SetFilmGrain(compositeSettings.FilmGrain);
    m_Shader.SetDoF(compositeSettings.DoF);
    m_Shader.SetMotionBlur(compositeSettings.MotionBlur);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, compositeInput);

    if (hasBloom && bloomResultTex != 0)
    {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, bloomResultTex);
    }
    else
    {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    if (m_LUTTex != 0 && settings.Lut.Enabled)
    {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, m_LUTTex);
    }
    else
    {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_SceneDepth);
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, sceneInputTexture == 0 ? m_SceneEmission : 0);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_VolumeNoise);
    for (int i = 0; i < 4; ++i)
    {
        glActiveTexture(GL_TEXTURE6 + i);
        glBindTexture(GL_TEXTURE_2D, i < m_VolumeShadowCount ? m_VolumeShadowMaps[i] : 0);
    }
    for (int i = 0; i < kMaxVolumetricLocalShadowMaps; ++i)
    {
        glActiveTexture(GL_TEXTURE10 + i);
        glBindTexture(GL_TEXTURE_CUBE_MAP, i < m_LocalVolumeMapCount ? m_LocalVolumeMaps[i] : 0);
    }

    glActiveTexture(GL_TEXTURE0);
    const bool needsVolumes =
        ((settings.Global.VolumetricLightEnabled && settings.Global.VolumetricLightIntensity > 0.001f) ||
         (settings.Global.GodRaysEnabled && settings.Global.GodRaysIntensity > 0.001f) ||
         (settings.Global.LightShaftsEnabled && settings.Global.LightShaftsIntensity > 0.001f)) &&
        (m_VolumeShadowCount > 0 || m_LocalVolumeCount > 0 || glm::dot(m_SunRadiance, m_SunRadiance) > 0.000001f);
    // The volumetric target is RGBA16F, allocated only on size changes.
    constexpr float volumeScales[] = { 0.25f, 0.5f, 0.75f };
    const float volumeScale = volumeScales[std::clamp(settings.Global.VolumetricResolution, 0, 2)];
    const bool reducedVolume = needsVolumes && EnsureVolumeBuffer(
        std::max(1, static_cast<int>(m_Width * volumeScale)),
        std::max(1, static_cast<int>(m_Height * volumeScale)));
    static const bool profileComposite = std::getenv("MARAE_VOLUME_PROFILE_COMPOSITE") != nullptr;
    m_Shader.SetVolumePass(false, reducedVolume);
    if (reducedVolume)
    {
        // Integrate at the selected quality resolution, then reconstruct against scene depth.
        glActiveTexture(GL_TEXTURE15);
        glBindTexture(GL_TEXTURE_2D, 0);
        const bool haveHistory = EnsureVolumeHistory();
        const glm::mat4 currentVP = projection * view;
        float matrixDelta = 0.0f;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                matrixDelta = std::max(matrixDelta, std::abs(currentVP[c][r] - m_PreviousVolumeVP[c][r]));
        const bool historyValid = haveHistory && m_VolumeHistoryValid && matrixDelta < 0.5f;
        const bool resolveHistory = historyValid && matrixDelta > 0.00001f;
        const int write = 1 - m_VolumeHistoryIndex;
        // A stationary camera has stable noise. Write directly to history and
        // skip the otherwise redundant full half-resolution resolve pass.
        const GLuint volumeTarget = haveHistory && !resolveHistory ? m_VolumeHistoryFBO[write] : m_VolumeFBO;
        glBindFramebuffer(GL_FRAMEBUFFER, volumeTarget);
        glViewport(0, 0, m_VolumeWidth, m_VolumeHeight);
        m_VolumeShader.UseCompositePass();
        m_VolumeShader.SetFogCamera(glm::inverse(projection), glm::inverse(view), projection, cameraPosition);
        m_VolumeShader.SetVolumeShadows(m_VolumeShadowMatrices.data(), m_VolumeShadowFarPlanes.data(), m_VolumeShadowCount);
        m_VolumeShader.SetLocalVolumes(m_LocalVolumes.data(), m_LocalVolumeCount);
        m_VolumeShader.SetSunDirectionWorld(sunDir);
        m_VolumeShader.SetSunRadiance(m_SunRadiance);
        m_VolumeShader.SetGlobalLighting(compositeSettings.Global);
        if (m_ProfileVolume)
        {
            GpuPassTimer::Sample sample;
            while (m_VolumeTimer.Poll(sample))
            {
                ++m_VolumeProfile.Count;
                m_VolumeProfile.SumMs += sample.Milliseconds;
                m_VolumeProfile.MaxMs = std::max(m_VolumeProfile.MaxMs, sample.Milliseconds);
                if (sample.Frame % 120 == 0)
                    std::cout << "[Volume GPU] frame=" << sample.Frame
                              << " ms=" << sample.Milliseconds << std::endl;
            }
            m_VolumeTimer.Begin(m_VolumeFrame++);
        }
        DrawFullscreen();
        if (resolveHistory)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, m_VolumeHistoryFBO[write]);
            glActiveTexture(GL_TEXTURE15);
            glBindTexture(GL_TEXTURE_2D, m_VolumeTex);
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, m_VolumeHistoryColor[m_VolumeHistoryIndex]);
            glActiveTexture(GL_TEXTURE5);
            glBindTexture(GL_TEXTURE_2D, m_VolumeHistoryDepth[m_VolumeHistoryIndex]);
            m_VolumeResolveShader.UseCompositePass();
            m_VolumeResolveShader.SetFogCamera(glm::inverse(projection), glm::inverse(view), projection, cameraPosition);
            m_VolumeResolveShader.SetGlobalLighting(compositeSettings.Global);
            m_VolumeResolveShader.SetVolumeHistory(m_PreviousVolumeVP, true);
            m_VolumeResolveShader.SetVolumeResolve();
            DrawFullscreen();
        }
        if (haveHistory)
        {
            m_VolumeHistoryIndex = write;
            m_PreviousVolumeVP = currentVP;
            m_VolumeHistoryValid = true;
        }
        else m_VolumeHistoryValid = false;
        if (m_ProfileVolume && !profileComposite) m_VolumeTimer.End();
        glBindFramebuffer(GL_FRAMEBUFFER, targetFBO);
        glViewport(0, 0, m_Width, m_Height);
        glActiveTexture(GL_TEXTURE15);
        glBindTexture(GL_TEXTURE_2D, m_VolumeHistoryValid ? m_VolumeHistoryColor[m_VolumeHistoryIndex] : m_VolumeTex);
        m_Shader.UseCompositePass();
        m_Shader.SetVolumePass(false, true);
        glActiveTexture(GL_TEXTURE0);
    }
    else m_VolumeHistoryValid = false;
    DrawFullscreen();
    if (reducedVolume && m_ProfileVolume && profileComposite) m_VolumeTimer.End();

    // Limpeza de estado
    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_2D, 0);
    for (int i = 0; i < 4; ++i)
    {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, 0);
    for (int i = 0; i < kMaxVolumetricLocalShadowMaps; ++i)
    {
        glActiveTexture(GL_TEXTURE10 + i);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    }
    for (int i = 0; i < 4; ++i)
    {
        glActiveTexture(GL_TEXTURE6 + i);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // Restauro de estado
    if (depthTest) glEnable(GL_DEPTH_TEST);
    if (blend)     glEnable(GL_BLEND);
    if (cull)      glEnable(GL_CULL_FACE);
    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
}

void PostProcessingPipeline::ExecuteFogOnly(const GlobalLightingSettings& lighting,
                                           const glm::mat4& view,
                                           const glm::mat4& projection,
                                           const glm::vec3& cameraPosition,
                                           GLuint targetFBO)
{
    const bool anySceneEffect = lighting.FogEnabled || lighting.ScreenSpaceAOEnabled ||
        lighting.ScreenSpaceReflectionsEnabled || lighting.TemporalAAEnabled;
    if (!m_Valid || !anySceneEffect || m_SceneHDR == 0 || m_SceneDepth == 0)
        return;

    GLint previousFramebuffer = 0;
    GLint previousViewport[4] = { 0, 0, 0, 0 };
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean blend = glIsEnabled(GL_BLEND);
    const GLboolean cull = glIsEnabled(GL_CULL_FACE);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previousFramebuffer);
    glGetIntegerv(GL_VIEWPORT, previousViewport);

    const bool useTAA = lighting.TemporalAAEnabled && EnsureTemporalBuffers();
    const GLuint compositeFBO = useTAA ? m_PingPongFBO[0] : targetFBO;
    glBindFramebuffer(GL_FRAMEBUFFER, compositeFBO);
    glViewport(0, 0, m_Width, m_Height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    m_Shader.UseCompositePass();
    m_Shader.SetFogOnlyPass(true);
    m_Shader.SetVolumePass(false, false);
    m_Shader.SetViewportSize(static_cast<float>(m_Width), static_cast<float>(m_Height));
    m_Shader.SetGlobalLighting(lighting);
    m_Shader.SetFogCamera(glm::inverse(projection), glm::inverse(view), projection, cameraPosition);
    m_Shader.SetTemporalHistoryValid(useTAA && m_TAAHistoryValid);
    m_Shader.SetTemporalHistoryUVOffset(m_TAAHistoryUVOffset);
    m_Shader.SetAdvancedEffectQuality(static_cast<int>(m_Quality));

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_SceneHDR);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, m_SceneDepth);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, m_TAAHistoryColor);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, m_TAAHistoryDepth);
    glActiveTexture(GL_TEXTURE0);
    DrawFullscreen();

    if (useTAA)
    {
        // Publish the filtered image, then preserve its color and current depth
        // for next frame. Depth rejection limits ghosting without motion vectors.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, compositeFBO);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, targetFBO);
        glBlitFramebuffer(0, 0, m_Width, m_Height, 0, 0, m_Width, m_Height,
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_TAAHistoryFBO);
        glBlitFramebuffer(0, 0, m_Width, m_Height, 0, 0, m_Width, m_Height,
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_SceneFBO);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_TAAHistoryDepthFBO);
        glBlitFramebuffer(0, 0, m_Width, m_Height, 0, 0, m_Width, m_Height,
                          GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        m_TAAHistoryValid = true;
    }
    else
    {
        m_TAAHistoryValid = false;
    }

    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);

    if (depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previousFramebuffer));
    glViewport(previousViewport[0], previousViewport[1], previousViewport[2], previousViewport[3]);
}
