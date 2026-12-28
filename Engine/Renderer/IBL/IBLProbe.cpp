#include "IBLProbe.h"

#include <glad/glad.h>
#include <glm/gtc/matrix_transform.hpp>

#include "../../../Renderer/Sky/SkyRenderer.h"
#include "../../../Engine/Lighting/LightingManager.h"
#include "../../../Engine/Lighting/LightingSettings.h"

namespace
{
    const char* kFilterVertexSource = R"GLSL(
#version 330 core
out vec2 v_UV;
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_UV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";

    // Port de probe_filter.frag (Doriax, MIT) para GLSL 330 / OpenGL classico.
    // Duas saidas: irradiancia (mode 2) e GGX pre-filtrado (mode 0).
    // A conversao sRGB foi removida: a pipeline da Marae trabalha em linear HDR.
    const char* kFilterFragmentSource = R"GLSL(
#version 330 core
in vec2 v_UV;
out vec4 fragColor;

uniform samplerCube u_probeSource;
uniform vec4 u_Params;  // x=roughness, y=face, z=samples, w=mode (2=irradiance, 0=GGX)
uniform vec4 u_Source;  // x=destSize, y=srcSize, z=srcMipCount, w=srcLevel

const float PI = 3.14159265359;
const int MAX_SAMPLES = 128;

vec3 faceDirection(int face, vec2 st)
{
    vec2 c = st * 2.0 - 1.0;
    if (face == 0) return vec3( 1.0, -c.y, -c.x);
    if (face == 1) return vec3(-1.0, -c.y,  c.x);
    if (face == 2) return vec3( c.x,  1.0,  c.y);
    if (face == 3) return vec3( c.x, -1.0,  c.y);
    if (face == 4) return vec3( c.x, -c.y,  1.0);
    return vec3(-c.x, -c.y, -1.0);
}

float radicalInverse(uint bits)
{
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

vec3 sampleSource(vec3 direction, float lod)
{
    return textureLod(u_probeSource, direction, lod).rgb;
}

vec3 filterGGX(int face, float roughness)
{
    vec3 n = normalize(faceDirection(face, v_UV));
    float alpha = roughness * roughness;
    float a2 = alpha * alpha;
    vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, n));
    vec3 bitangent = cross(n, tangent);

    int count = int(u_Params.z + 0.5);
    float sourceSize = u_Source.y;
    float texelSolidAngle = 4.0 * PI / (6.0 * sourceSize * sourceSize);
    float maxLod = u_Source.z - 1.0;

    vec3 color = vec3(0.0);
    float weight = 0.0;
    for (int i = 0; i < MAX_SAMPLES; i++)
    {
        if (i >= count) break;
        vec2 xi = vec2(float(i) / float(count), radicalInverse(uint(i)));
        float phi = 2.0 * PI * xi.x;
        float cosTheta = sqrt((1.0 - xi.y) / (1.0 + (a2 - 1.0) * xi.y));
        float sinTheta = sqrt(max(0.0, 1.0 - cosTheta * cosTheta));
        vec3 h = normalize(tangent * (cos(phi) * sinTheta) + bitangent * (sin(phi) * sinTheta) + n * cosTheta);
        vec3 l = 2.0 * dot(n, h) * h - n;
        float ndotl = dot(n, l);
        if (ndotl > 0.0)
        {
            float d = cosTheta * cosTheta * (a2 - 1.0) + 1.0;
            float pdf = a2 / (PI * d * d) * 0.25 + 0.0001;
            float sampleSolidAngle = 1.0 / (float(count) * pdf);
            float lod = clamp(0.5 * log2(sampleSolidAngle / texelSolidAngle) + 1.0, 0.0, maxLod);
            color += sampleSource(l, lod) * ndotl;
            weight += ndotl;
        }
    }
    return color / max(weight, 0.0001);
}

vec3 filterIrradiance(int face)
{
    vec3 n = normalize(faceDirection(face, v_UV));
    vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    vec3 tangent = normalize(cross(up, n));
    vec3 bitangent = cross(n, tangent);

    int count = int(u_Params.z + 0.5);
    float sourceSize = u_Source.y;
    float texelSolidAngle = 4.0 * PI / (6.0 * sourceSize * sourceSize);
    float maxLod = u_Source.z - 1.0;

    vec3 color = vec3(0.0);
    for (int i = 0; i < MAX_SAMPLES; i++)
    {
        if (i >= count) break;
        vec2 xi = vec2(float(i) / float(count), radicalInverse(uint(i)));
        float phi = 2.0 * PI * xi.x;
        float cosTheta = sqrt(1.0 - xi.y);
        float sinTheta = sqrt(xi.y);
        vec3 l = tangent * (cos(phi) * sinTheta) + bitangent * (sin(phi) * sinTheta) + n * cosTheta;
        float sampleSolidAngle = PI / (float(count) * max(cosTheta, 0.0001));
        float lod = clamp(0.5 * log2(sampleSolidAngle / texelSolidAngle) + 1.0, 0.0, maxLod);
        color += sampleSource(l, lod);
    }
    return color / float(max(count, 1));
}

void main()
{
    int face = int(u_Params.y + 0.5);
    int mode = int(u_Params.w + 0.5);
    vec3 color = (mode == 2) ? filterIrradiance(face) : filterGGX(face, u_Params.x);
    fragColor = vec4(color, 1.0);
}
)GLSL";

    bool CompileShader(GLuint shader, const char* source, const char* name)
    {
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok == GL_TRUE) return true;
        char log[1024] = { 0 };
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        fprintf(stderr, "[IBLProbe] %s shader error: %s\n", name, log);
        return false;
    }
}

IBLProbe::IBLProbe() = default;

IBLProbe::~IBLProbe()
{
    Shutdown();
}

bool IBLProbe::Init()
{
    if (m_Ready) return true;
    if (!EnsureTargets()) return false;

    const GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    const GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);
    bool ok = CompileShader(vs, kFilterVertexSource, "vertex") &&
              CompileShader(fs, kFilterFragmentSource, "fragment");
    if (ok)
    {
        m_FilterProgram = glCreateProgram();
        glAttachShader(m_FilterProgram, vs);
        glAttachShader(m_FilterProgram, fs);
        glLinkProgram(m_FilterProgram);
        GLint linked = GL_FALSE;
        glGetProgramiv(m_FilterProgram, GL_LINK_STATUS, &linked);
        ok = linked == GL_TRUE;
        if (!ok)
        {
            char log[1024] = { 0 };
            glGetProgramInfoLog(m_FilterProgram, sizeof(log), nullptr, log);
            fprintf(stderr, "[IBLProbe] link error: %s\n", log);
        }
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!ok)
    {
        Shutdown();
        return false;
    }

    m_FilterUParams = glGetUniformLocation(m_FilterProgram, "u_Params");
    m_FilterUSource = glGetUniformLocation(m_FilterProgram, "u_Source");

    glGenVertexArrays(1, &m_FilterVAO);
    m_Ready = true;
    return true;
}

void IBLProbe::Shutdown()
{
    DestroyTargets();
    if (m_FilterProgram) { glDeleteProgram(m_FilterProgram); m_FilterProgram = 0; }
    if (m_FilterVAO) { glDeleteVertexArrays(1, &m_FilterVAO); m_FilterVAO = 0; }
    m_FilterUParams = m_FilterUSource = -1;
    m_Ready = false;
}

bool IBLProbe::EnsureTargets()
{
    if (m_SourceMap != 0) return true;

    auto allocCube = [&](GLuint& tex, int size, int mips) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_CUBE_MAP, tex);
        for (int mip = 0; mip < mips; ++mip)
        {
            const int s = std::max(1, size >> mip);
            for (int face = 0; face < 6; ++face)
                glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, mip,
                             GL_RGB16F, s, s, 0, GL_RGB, GL_FLOAT, nullptr);
        }
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    };

    // Fonte: 128px com cadeia completa de mips para o filtro GGX amostrar por LOD.
    allocCube(m_SourceMap, kSourceSize, 8);
    // Irradiancia: baixa frequencia, 64px sem mips extras.
    allocCube(m_IrradianceMap, kIrradianceSize, 1);
    // Specular GGX: 8 mips = 8 passos de rugosidade.
    allocCube(m_SpecularMap, kSpecularSize, kSpecularMips);

    glGenFramebuffers(1, &m_CaptureFbo);
    glGenFramebuffers(1, &m_FilterFbo);
    return m_SourceMap != 0 && m_IrradianceMap != 0 &&
           m_SpecularMap != 0 && m_CaptureFbo != 0 && m_FilterFbo != 0;
}

void IBLProbe::DestroyTargets()
{
    if (m_SourceMap)     { glDeleteTextures(1, &m_SourceMap);     m_SourceMap = 0; }
    if (m_IrradianceMap) { glDeleteTextures(1, &m_IrradianceMap); m_IrradianceMap = 0; }
    if (m_SpecularMap)   { glDeleteTextures(1, &m_SpecularMap);   m_SpecularMap = 0; }
    if (m_CaptureFbo)    { glDeleteFramebuffers(1, &m_CaptureFbo); m_CaptureFbo = 0; }
    if (m_FilterFbo)     { glDeleteFramebuffers(1, &m_FilterFbo);  m_FilterFbo = 0; }
}

void IBLProbe::CaptureSky(SkyRenderer* skyRenderer,
                          const LightingManager& lighting,
                          const LightingSettings* settings)
{
    static const glm::vec3 directions[6] = {
        {  1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
        {  0.0f,  1.0f, 0.0f }, {  0.0f, -1.0f, 0.0f },
        {  0.0f, 0.0f,  1.0f }, {  0.0f, 0.0f, -1.0f }
    };
    static const glm::vec3 upVectors[6] = {
        { 0.0f, -1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f },
        { 0.0f,  0.0f,  1.0f }, { 0.0f,  0.0f, -1.0f },
        { 0.0f, -1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }
    };
    const glm::mat4 cubeProjection = glm::perspective(
        glm::radians(90.0f), 1.0f, 0.1f, 10000.0f);
    const glm::vec3 origin(0.0f);

    GLint savedFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);
    GLint savedViewport[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_VIEWPORT, savedViewport);
    GLboolean savedDepthTest = glIsEnabled(GL_DEPTH_TEST);
    GLboolean savedDepthMask = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &savedDepthMask);

    glBindFramebuffer(GL_FRAMEBUFFER, m_CaptureFbo);
    glViewport(0, 0, kSourceSize, kSourceSize);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    for (int face = 0; face < 6; ++face)
    {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
            GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, m_SourceMap, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            break;
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        const glm::mat4 cubeView = glm::lookAt(
            origin, origin + directions[face], upVectors[face]);
        if (skyRenderer)
            skyRenderer->Render(cubeView, cubeProjection, lighting, settings);
    }

    glBindTexture(GL_TEXTURE_CUBE_MAP, m_SourceMap);
    glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(savedFbo));
    glViewport(savedViewport[0], savedViewport[1], savedViewport[2], savedViewport[3]);
    if (savedDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask(savedDepthMask);
}

void IBLProbe::DrawFilterPass(GLuint targetFbo, GLenum attachment,
                              int face, int mip, int size,
                              float roughness, int samples, int mode)
{
    (void)attachment;
    glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_CUBE_MAP_POSITIVE_X + face,
        (mode == 2) ? m_IrradianceMap : m_SpecularMap, mip);
    glViewport(0, 0, size, size);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    glUseProgram(m_FilterProgram);
    glUniform4f(m_FilterUParams, roughness, static_cast<float>(face),
                static_cast<float>(samples), static_cast<float>(mode));
    const float srcMips = static_cast<float>(8); // log2(128)+1
    glUniform4f(m_FilterUSource, static_cast<float>(size),
                static_cast<float>(kSourceSize), srcMips, 0.0f);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_CUBE_MAP, m_SourceMap);
    glBindVertexArray(m_FilterVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glDepthMask(GL_TRUE);
}

void IBLProbe::FilterIrradiance()
{
    for (int face = 0; face < 6; ++face)
        DrawFilterPass(m_FilterFbo, GL_COLOR_ATTACHMENT0, face, 0,
                       kIrradianceSize, 0.0f, 64, 2);
}

void IBLProbe::FilterSpecular()
{
    // Rugosidade distribuida uniformemente nos 8 mips; mais samples nos
    // mips de baixa rugosidade onde o lobo GGX e estreito.
    static const int kSamples[kSpecularMips] = { 64, 64, 48, 48, 32, 32, 24, 24 };
    for (int mip = 0; mip < kSpecularMips; ++mip)
    {
        const int size = std::max(1, kSpecularSize >> mip);
        const float roughness = static_cast<float>(mip) / static_cast<float>(kSpecularMips - 1);
        for (int face = 0; face < 6; ++face)
            DrawFilterPass(m_FilterFbo, GL_COLOR_ATTACHMENT0, face, mip, size,
                           roughness, kSamples[mip], 0);
    }
}

void IBLProbe::Update(SkyRenderer* skyRenderer,
                      const LightingManager& lighting,
                      const LightingSettings* settings,
                      bool force)
{
    if (!m_Ready && !Init()) return;
    ++m_FrameCounter;
    // So atualiza quando sujo ou forçado. Nao atualiza automaticamente
    // a cada 5 frames — isso causava flicker por read-while-write.
    if (!force && !m_Dirty) return;

    // O caller (Renderer::Render) espera o FBO de destino continuar bound.
    GLint savedFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);

    CaptureSky(skyRenderer, lighting, settings);
    FilterIrradiance();
    FilterSpecular();

    // Sincroniza: garante que o driver finalizou as escritas no cubemap
    // antes de sair (em OpenGL 3.3 sem compute shaders, Finish e a
    // unica barreira confiavel para evitar read-while-write flicker).
    glFinish();

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(savedFbo));
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);

    m_Dirty = false;
}
