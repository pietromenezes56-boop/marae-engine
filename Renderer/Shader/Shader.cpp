#include "Shader.h"

#include <glad/glad.h>

#include <glm/gtc/type_ptr.hpp>

#include <iostream>
#include <atomic>
#include <string>
#include <algorithm>
#include <cstring>
#include "../../Platform/Compat/MsvcCompat.h"

static std::atomic<int> s_ShaderCount{ 0 };

namespace
{
    bool CheckShaderStage(unsigned int shader, const char* label)
    {
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled == GL_TRUE)
            return true;

        GLint logLength = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        std::string log(static_cast<size_t>(std::max(1, logLength)), '\0');
        glGetShaderInfoLog(shader, logLength, nullptr, log.data());
        std::cerr << "[Shader] Falha ao compilar " << label << ": " << log << std::endl;
        FILE* f = nullptr;
        fopen_s(&f, "shader_error.log", "a");
        if (f) { fprintf(f, "[Shader] Falha ao compilar %s: %s\n", label, log.c_str()); fclose(f); }
        return false;
    }

    bool CheckShaderProgram(unsigned int program, const char* label)
    {
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked == GL_TRUE)
            return true;

        GLint logLength = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        std::string log(static_cast<size_t>(std::max(1, logLength)), '\0');
        glGetProgramInfoLog(program, logLength, nullptr, log.data());
        std::cerr << "[Shader] Falha ao vincular " << label << ": " << log << std::endl;
        FILE* f = nullptr;
        fopen_s(&f, "shader_error.log", "a");
        if (f) { fprintf(f, "[Shader] Falha ao vincular %s: %s\n", label, log.c_str()); fclose(f); }
        return false;
    }
}

Shader::Shader()
    : m_ProgramID(0)
{
}

// Note: move operations removed for this instrumentation run; Shader remains copyable.

bool Shader::Create()
{
    const char* vertexShaderSource =
        "#version 330 core\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 1) in vec3 aNormal;\n"
        "layout(location = 2) in vec2 aTexCoord;\n"
        "layout(location = 3) in uvec4 aJointIndices;\n"
        "layout(location = 4) in vec4 aJointWeights;\n"
        "layout(location = 5) in vec4 aInstanceModel0;\n"
        "layout(location = 6) in vec4 aInstanceModel1;\n"
        "layout(location = 7) in vec4 aInstanceModel2;\n"
        "layout(location = 8) in vec4 aInstanceModel3;\n"
        "\n"
        "out vec2 TexCoord;\n"
        "out vec3 Normal;\n"
        "out vec3 WorldPos;\n"
        "out vec4 FragPosLightSpace;\n"
        "out vec4 FragPosShadowCascade[4];\n"
        "out float ViewDepth;\n"
        "\n"
        "uniform mat4 u_Model;\n"
        "uniform int u_Instanced;\n"
        "uniform mat4 u_View;\n"
        "uniform mat4 u_Projection;\n"
        "uniform mat4 u_LightSpaceMatrix;\n"
        "uniform int u_ReflectionClipEnabled;\n"
        "uniform vec4 u_ReflectionClipPlane;\n"
        "uniform mat4 u_ShadowCascadeMatrices[4];\n"
        "uniform mat4 u_SkinMatrices[48];\n"
        "uniform int u_SkinningEnabled;\n"
        "\n"
        "void main()\n"
        "{\n"
        "   mat4 skinMatrix = mat4(1.0);\n"
        "   float totalWeight = dot(aJointWeights, vec4(1.0));\n"
        "   if (u_SkinningEnabled != 0 && totalWeight > 0.0001) {\n"
        "       skinMatrix = u_SkinMatrices[aJointIndices.x] * aJointWeights.x +\n"
        "                    u_SkinMatrices[aJointIndices.y] * aJointWeights.y +\n"
        "                    u_SkinMatrices[aJointIndices.z] * aJointWeights.z +\n"
        "                    u_SkinMatrices[aJointIndices.w] * aJointWeights.w;\n"
        "       skinMatrix = skinMatrix * (1.0 / totalWeight);\n"
        "   }\n"
        "   vec4 skinnedPosition = skinMatrix * vec4(aPos, 1.0);\n"
        "   mat4 instanceModel = mat4(aInstanceModel0, aInstanceModel1, aInstanceModel2, aInstanceModel3);\n"
        "   mat4 modelMatrix = (u_Instanced != 0) ? instanceModel : u_Model;\n"
        "   vec4 worldPosition = modelMatrix * skinnedPosition;\n"
        "   TexCoord = aTexCoord;\n"
        "   Normal = mat3(transpose(inverse(modelMatrix * skinMatrix))) * aNormal;\n"
        "   WorldPos = worldPosition.xyz;\n"
        "   gl_ClipDistance[0] = u_ReflectionClipEnabled != 0 ?\n"
        "       dot(u_ReflectionClipPlane, worldPosition) : 1.0;\n"
        "   FragPosLightSpace = u_LightSpaceMatrix * worldPosition;\n"
        "   for (int cascade = 0; cascade < 4; ++cascade)\n"
        "       FragPosShadowCascade[cascade] = u_ShadowCascadeMatrices[cascade] * worldPosition;\n"
        "   ViewDepth = -(u_View * worldPosition).z;\n"
        "   gl_Position = u_Projection * u_View * worldPosition;\n"
        "}\n";

    // ---------------------------------------------------------------------------
    // Fragment shader de ILUMINACAO HDR PURA (sem post-processamento inline).
    // A pipeline de Post-Processing aplica: ColorGrading, LUT, ToneMapping,
    // Vignette, FilmGrain, Chromatic, Sharpen, Bloom, DoF, MotionBlur etc.
    //
    // Mantemos os uniforms legados declarados para nao quebrar a API C++,
    // mas somente os de iluminação + fog + global lighting new sao usados.
    // ---------------------------------------------------------------------------
    const char* fragmentShaderSource =
        "#version 330 core\n"
        "\n"
        "uniform vec3 u_Color;\n"
        "uniform float u_Opacity;\n"
        "uniform float u_Metallic;\n"
        "uniform float u_Roughness;\n"
        "uniform float u_Specular;\n"
        "uniform float u_EmissionStrength;\n"
        "uniform int u_MaterialType;\n"
        "uniform int u_ContactCount;\n"
        "uniform mat4 u_ContactWorldToBox[8];\n"
        "uniform vec4 u_ContactInfo[8];\n"
        "struct GlassVolume { mat4 inverseModel; vec3 center; vec3 halfExtent; vec3 transmission; };\n"
        "uniform GlassVolume u_GlassVolumes[16];\n"
        "uniform int u_GlassVolumeCount;\n"
        "uniform int u_HasDiffuseTexture;\n"
        "uniform int u_ReflectionDoubleSided;\n"
        "uniform sampler2D u_Diffuse;\n"
        "uniform sampler2D u_NormalMap;\n"
        "uniform sampler2D u_EmissionMap;\n"
        "uniform int u_HasNormalMap;\n"
        "uniform int u_HasEmissionMap;\n"
        "uniform float u_NormalStrength;\n"
        "uniform int u_UVMode;\n"
        "uniform float u_UVWorldScale;\n"
        "uniform vec3 u_ObjectScale;\n"
        "uniform vec2 u_UVAtlasGrid;\n"
        "uniform vec4 u_CanvasBgColor;\n"
        "uniform vec4 u_UVExtraParams;\n"
        "uniform sampler2D u_ShadowMap;\n"
        "uniform sampler2D u_ShadowOpacityMap;\n"
        "uniform sampler2D u_ShadowCascadeMaps[4];\n"
        "uniform sampler2DArray u_ShadowCascadeOpacityMap;\n"
        "uniform mat4 u_ShadowCascadeMatrices[4];\n"
        "uniform float u_ShadowCascadeFarPlanes[4];\n"
        "uniform float u_ShadowCascadeDepthRanges[4];\n"
        "uniform vec2 u_ShadowCascadeWorldTexelSizes[4];\n"
        "uniform float u_DirectionalSourceAngularRadius;\n"
        "uniform int u_ShadowCascadeCount;\n"
        "uniform samplerCube u_PointShadowMap0;\n"
        "uniform samplerCube u_PointShadowMap1;\n"
        "uniform samplerCube u_PointShadowMap2;\n"
        "uniform samplerCube u_PointShadowMap3;\n"
        "uniform samplerCube u_PointShadowOpacityMap0;\n"
        "uniform samplerCube u_PointShadowOpacityMap1;\n"
        "uniform samplerCube u_PointShadowOpacityMap2;\n"
        "uniform samplerCube u_PointShadowOpacityMap3;\n"
        "uniform float u_PointShadowFarPlanes[4];\n"
        "uniform float u_PointShadowAngularTexelSize;\n"
        "uniform int u_PointShadowEnabled[4];\n"
        "uniform int u_UseShadows;\n"
        "uniform int u_DirectionalShadowsEnabled;\n"
        "uniform int u_DirectionalShadowDistanceSoftening;\n"
        "uniform int u_DirectionalShadowSubTexelFilter;\n"
        "\n"
        "// Luz Direcional\n"
        "uniform vec3 u_LightDirection;\n"
        "uniform vec3 u_LightColor;\n"
        "uniform vec3 u_CameraPosition;\n"
        "uniform float u_LightIntensity;\n"
        "uniform float u_ShadowIntensity;\n"
        "uniform float u_AmbientLight;\n"
        "uniform int u_AdvancedLightingEnabled;\n"
        "uniform int u_EditorSelectionUnlit;\n"
        "uniform int u_ParticleTextured;\n"
        "uniform float u_IndirectIntensity;\n"
        "uniform float u_ContactShadowStrength;\n"
        "uniform float u_ContactShadowDistance;\n"
        "\n"
        "// Point Lights (ate 4)\n"
        "struct PointLight {\n"
        "    vec3  Position;\n"
        "    vec3  Color;\n"
        "    float Intensity;\n"
        "    float Radius;\n"
        "    float SourceRadius;\n"
        "    float ShadowSoftness;\n"
        "    float ShadowStrength;\n"
        "    int   DistanceSoftening;\n"
        "    int   IndirectContribution;\n"
        "    int   ShadowIndex;\n"
        "};\n"
        "uniform int        u_PointLightCount;\n"
        "uniform PointLight u_PointLights[8];\n"
        "\n"
        "// Spot Lights (ate 4)\n"
        "struct SpotLight {\n"
        "    vec3  Position;\n"
        "    vec3  Direction;    // normalizada, aponta na direcao da luz\n"
        "    vec3  Color;\n"
        "    float Intensity;\n"
        "    float Range;\n"
        "    float InnerCos;    // cos(innerAngle) — area de luz plena\n"
        "    float OuterCos;    // cos(outerAngle) — borda da penumbra\n"
        "    float SourceRadius;\n"
        "    float ShadowSoftness;\n"
        "    float ShadowStrength;\n"
        "    int   DistanceSoftening;\n"
        "    int   IndirectContribution;\n"
        "    int   ShadowIndex;\n"
        "};\n"
        "uniform int       u_SpotLightCount;\n"
        "uniform SpotLight u_SpotLights[8];\n"
        "\n"
        "in vec2 TexCoord;\n"
        "in vec3 Normal;\n"
        "in vec3 WorldPos;\n"
        "in vec4 FragPosLightSpace;\n"
        "in vec4 FragPosShadowCascade[4];\n"
        "in float ViewDepth;\n"
        "\n"
        "layout(location = 0) out vec4 FragColor;\n"
        "layout(location = 1) out vec4 EmissionBuffer;\n"
        "\n"
        "// ---- uniforms USADOS ativamente (iluminação e fog) ----\n"
        "uniform int   u_GlobalFogEnabled;\n"
        "uniform vec3  u_GlobalFogColor;\n"
        "uniform float u_GlobalFogDensity;\n"
        "uniform float u_GlobalFogStart;\n"
        "uniform float u_GlobalFogEnd;\n"
        "uniform float u_GlobalGamma;\n"
        "\n"
        "uniform int   u_GlobalLightEnabledNew;\n"
        "uniform float u_GlobalIntensity;\n"
        "uniform float u_GlobalShadowStrength;\n"
        "uniform float u_AmbientIntensity;\n"
        "uniform float u_SkyLightIntensity;\n"
        "uniform float u_SceneExposure;\n"
        "uniform vec3  u_AmbientColorNew;\n"
        "\n"
        "// ---- Local Light uniforms (como o objeto recebe luz) ----\n"
        "uniform int   u_LocalLightEnabled;\n"
        "uniform float u_SunLightInfluence;\n"
        "uniform float u_ArtificialLightInfluence;\n"
        "uniform float u_AmbientLightInfluence;\n"
        "uniform int   u_ReceiveShadows;\n"
        "uniform float u_ShadowStrength;\n"
        "uniform float u_ShadowBias;\n"
        "uniform int   u_EnableReflections;\n"
        "uniform float u_ReflectionStrength;\n"
        "uniform int   u_EnableAO;\n"
        "uniform float u_AOStrength;\n"
        "\n"
        "// ---- uniforms LEGADOS (mantidos para compilar; nao usados no calculo). ----\n"
        "// Eles sao setados pela API mas a pipeline de PP usa os BlendedSettings.\n"
        "uniform int   u_GlobalLightEnabled;\n"
        "uniform float u_GlobalBrightness;\n"
        "uniform float u_GlobalContrast;\n"
        "uniform float u_GlobalSaturation;\n"
        "uniform float u_GlobalExposure;\n"
        "uniform vec3 u_GlobalTint;\n"
        "uniform float u_GlobalVignetteStrength;\n"
        "uniform float u_GlobalVignetteRadius;\n"
        "uniform vec2 u_ViewportSize;\n"
        "uniform int       u_MirrorEnabled;\n"
        "uniform sampler2D u_MirrorTexture;\n"
        "uniform int       u_MirrorCubeEnabled;\n"
        "uniform samplerCube u_MirrorCubeTexture;\n"
        "uniform float     u_MirrorIntensity;\n"
        "uniform float     u_MirrorBlur;\n"
        "uniform int       u_MirrorMode;\n"
        "uniform mat4      u_MirrorViewProjection;\n"
        "uniform int       u_IBLActive;\n"
        "uniform samplerCube u_EnvIrradiance;\n"
        "uniform samplerCube u_EnvSpecular;\n"
        "uniform int u_ToneMapping;\n"
        "uniform float u_Temperature;\n"
        "uniform float u_Tint;\n"
        "uniform int u_FilmGrainEnabled;\n"
        "uniform float u_FilmGrainStrength;\n"
        "uniform float u_FilmGrainSize;\n"
        "uniform float u_FilmGrainSpeed;\n"
        "uniform int u_ChromaticAberrationEnabled;\n"
        "uniform float u_ChromaticAberrationStrength;\n"
        "uniform float u_BloomStrength;\n"
        "uniform float u_SharpenStrength;\n"
        "\n"
        "// Poisson disk: 32 pontos distribuidos irregularmente no disco unitario.\n"
        "// Usamos uniform array em vez de const para compatibilidade com Intel OpenGL 3.3.\n"
        "uniform vec2 u_PoissonDisk[32];\n"
        "\n"
        "float SampleCascadeDepth(int cascade, vec2 uv)\n"
        "{\n"
        "    if (cascade == 0) return texture(u_ShadowCascadeMaps[0], uv).r;\n"
        "    if (cascade == 1) return texture(u_ShadowCascadeMaps[1], uv).r;\n"
        "    if (cascade == 2) return texture(u_ShadowCascadeMaps[2], uv).r;\n"
        "    return texture(u_ShadowCascadeMaps[3], uv).r;\n"
        "}\n"
        "vec2 CascadeTexelSize()\n"
        "{\n"
        "    // All directional cascades have the same allocation size.\n"
        "    return 1.0 / vec2(textureSize(u_ShadowCascadeMaps[0], 0));\n"
        "}\n"
        "\n"
        "float SampleCascadeVisibility(int cascade, vec2 uv, float referenceDepth)\n"
        "{\n"
        "    if (u_DirectionalShadowSubTexelFilter == 0)\n"
        "        return referenceDepth > SampleCascadeDepth(cascade, uv) ? 1.0 : 0.0;\n"
        "    // Interpola quatro comparações de profundidade, não os valores de\n"
        "    // profundidade. Isso suaviza a borda sem criar profundidades falsas\n"
        "    // entre o caster e o fundo do mapa.\n"
        "    vec2 texelSize = CascadeTexelSize();\n"
        "    vec2 texelPosition = uv / texelSize - 0.5;\n"
        "    vec2 baseTexel = floor(texelPosition);\n"
        "    vec2 blend = fract(texelPosition);\n"
        "    vec2 uv00 = (baseTexel + vec2(0.5, 0.5)) * texelSize;\n"
        "    vec2 uv10 = uv00 + vec2(texelSize.x, 0.0);\n"
        "    vec2 uv01 = uv00 + vec2(0.0, texelSize.y);\n"
        "    vec2 uv11 = uv00 + texelSize;\n"
        "    float v00 = referenceDepth > SampleCascadeDepth(cascade, uv00) ? 1.0 : 0.0;\n"
        "    float v10 = referenceDepth > SampleCascadeDepth(cascade, uv10) ? 1.0 : 0.0;\n"
        "    float v01 = referenceDepth > SampleCascadeDepth(cascade, uv01) ? 1.0 : 0.0;\n"
        "    float v11 = referenceDepth > SampleCascadeDepth(cascade, uv11) ? 1.0 : 0.0;\n"
        "    return mix(mix(v00, v10, blend.x), mix(v01, v11, blend.x), blend.y);\n"
        "}\n"
        "\n"
        "float SampleCascadeOpacity(int cascade, vec2 uv)\n"
        "{\n"
        "    return texture(u_ShadowCascadeOpacityMap, vec3(uv, float(cascade))).r;\n"
        "}\n"
        "\n"
        "vec3 SafeNormalize(vec3 value, vec3 fallback)\n"
        "{\n"
        "    float lengthSquared = dot(value, value);\n"
        "    return lengthSquared > 0.00000001 ? value * inversesqrt(lengthSquared) : fallback;\n"
        "}\n"
        "\n"
        "const float PI = 3.14159265359;\n"
        "vec3 FresnelSchlick(float cosTheta, vec3 F0)\n"
        "{\n"
        "    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);\n"
        "}\n"
        "// ---- IBL (extraido de ibl.glsl / Doriax, MIT) ----\n"
        "const float ENV_GGX_LODS = 7.0;\n"
        "vec2 envBRDFApprox(float NdotV, float roughness)\n"
        "{\n"
        "    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);\n"
        "    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);\n"
        "    vec4 r = roughness * c0 + c1;\n"
        "    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;\n"
        "    return vec2(-1.04, 1.04) * a004 + r.zw;\n"
        "}\n"
        "vec3 envRadianceGGX(vec3 specularLight, float NdotV, float roughness, vec3 F0)\n"
        "{\n"
        "    vec2 f_ab = envBRDFApprox(NdotV, roughness);\n"
        "    vec3 Fr = max(vec3(1.0 - roughness), F0) - F0;\n"
        "    vec3 k_S = F0 + Fr * pow(1.0 - NdotV, 5.0);\n"
        "    vec3 FssEss = k_S * f_ab.x + f_ab.y;\n"
        "    return specularLight * FssEss;\n"
        "}\n"
        "vec3 envRadianceLambertian(vec3 irradiance, float NdotV, float roughness, vec3 diffuseColor, vec3 F0)\n"
        "{\n"
        "    vec2 f_ab = envBRDFApprox(NdotV, roughness);\n"
        "    vec3 Fr = max(vec3(1.0 - roughness), F0) - F0;\n"
        "    vec3 k_S = F0 + Fr * pow(1.0 - NdotV, 5.0);\n"
        "    vec3 FssEss = k_S * f_ab.x + f_ab.y;\n"
        "    float Ems = (1.0 - (f_ab.x + f_ab.y));\n"
        "    vec3 F_avg = (F0 + (1.0 - F0) / 21.0);\n"
        "    vec3 FmsEms = Ems * FssEss * F_avg / (1.0 - F_avg * Ems);\n"
        "    vec3 k_D = diffuseColor * (1.0 - FssEss + FmsEms);\n"
        "    return (FmsEms + k_D) * irradiance;\n"
        "}\n"
        "float DistributionGGX(vec3 normal, vec3 halfVector, float roughness)\n"
        "{\n"
        "    float alpha = roughness * roughness;\n"
        "    float alpha2 = alpha * alpha;\n"
        "    float NdotH = max(dot(normal, halfVector), 0.0);\n"
        "    float denominator = NdotH * NdotH * (alpha2 - 1.0) + 1.0;\n"
        "    return alpha2 / max(PI * denominator * denominator, 0.000001);\n"
        "}\n"
        "float GeometrySchlickGGX(float NdotV, float roughness)\n"
        "{\n"
        "    float k = (roughness + 1.0);\n"
        "    k = (k * k) * 0.125;\n"
        "    return NdotV / max(NdotV * (1.0 - k) + k, 0.000001);\n"
        "}\n"
        "vec3 EvaluateDirectBRDF(vec3 baseColor, float metallic, float roughness, float specularLevel,\n"
        "                        vec3 normal, vec3 lightDir, vec3 viewDir)\n"
        "{\n"
        "    float NdotL = max(dot(normal, lightDir), 0.0);\n"
        "    float NdotV = max(dot(normal, viewDir), 0.0);\n"
        "    if (NdotL <= 0.0 || NdotV <= 0.0) return vec3(0.0);\n"
        "    vec3 halfVector = SafeNormalize(lightDir + viewDir, normal);\n"
        "    vec3 F0 = mix(vec3(0.04 * clamp(specularLevel, 0.0, 1.0)), baseColor, metallic);\n"
        "    vec3 F = FresnelSchlick(max(dot(halfVector, viewDir), 0.0), F0);\n"
        "    float D = DistributionGGX(normal, halfVector, roughness);\n"
        "    float G = GeometrySchlickGGX(NdotV, roughness) * GeometrySchlickGGX(NdotL, roughness);\n"
        "    vec3 specularBRDF = (D * G * F) / max(4.0 * NdotV * NdotL, 0.0001);\n"
        "    vec3 diffuseBRDF = (1.0 - F) * (1.0 - metallic) * baseColor / PI;\n"
        "    return (diffuseBRDF + specularBRDF) * NdotL;\n"
        "}\n"
        "\n"
        "// Variante para luzes locais: alarga o lobo especular conforme o tamanho\n"
        "// fisico da fonte (SourceRadius) e a distancia, aproximando uma luz de area.\n"
        "// Remove o brilho pontual duro que faz as luzes artificiais parecerem chapadas.\n"
        "vec3 EvaluateDirectBRDFSoft(vec3 baseColor, float metallic, float roughness, float specularLevel,\n"
        "                            vec3 normal, vec3 lightDir, vec3 viewDir,\n"
        "                            float sourceRadius, float distanceToLight)\n"
        "{\n"
        "    float angularRadius = atan(max(sourceRadius, 0.0) / max(distanceToLight, 1e-3));\n"
        "    float softRoughness = clamp(roughness + angularRadius * 0.5, 0.04, 1.0);\n"
        "    return EvaluateDirectBRDF(baseColor, metallic, softRoughness, specularLevel, normal, lightDir, viewDir);\n"
        "}\n"
        "\n"
         "float CalculateShadowCascade(int cascade, vec3 normal, vec3 lightDir, vec3 worldDx, vec3 worldDy)\n"
        "{\n"
        "    float NdotL = dot(normal, lightDir);\n"
        "    if (NdotL <= 0.0)\n"
        "        return 1.0;\n"
        "\n"
        "    // Normal Offset Bias adaptativo por cascata:\n"
        "    // Desloca a coordenada ao longo da normal geometrica para evitar auto-sombra\n"
        "    // e eliminar vazamento de bordas (contact edge bleeding) em quinas de 90 graus.\n"
        "    float normalBiasScale = clamp(1.0 - NdotL, 0.0, 1.0);\n"
        "    vec2 worldTexelSize = max(u_ShadowCascadeWorldTexelSizes[cascade], vec2(0.00001));\n"
        "    float normalOffset = min(worldTexelSize.x, worldTexelSize.y) * (0.5 + 0.5 * normalBiasScale);\n"
        "    vec3 biasedWorldPos = WorldPos + normal * normalOffset;\n"
        "    vec4 fragPosLightSpace = u_ShadowCascadeMatrices[cascade] * vec4(biasedWorldPos, 1.0);\n"
        "    if (abs(fragPosLightSpace.w) <= 0.00001)\n"
        "        return 0.0;\n"
        "    vec3 projCoords = fragPosLightSpace.xyz / fragPosLightSpace.w;\n"
        "    projCoords = projCoords * 0.5 + 0.5;\n"
        "\n"
        "    if (projCoords.x <= 0.0 || projCoords.x >= 1.0 ||\n"
        "        projCoords.y <= 0.0 || projCoords.y >= 1.0 ||\n"
        "        projCoords.z <= 0.0 || projCoords.z >= 1.0)\n"
        "        return 0.0;\n"
        "\n"
        "    float currentDepth = projCoords.z;\n"
        "\n"
        "    // Receiver Plane Depth Bias (Gradiente de plano receptor):\n"
        "    // Calcula a inclinacao analitica do plano nos eixos U e V do mapa de sombras.\n"
        "    // Isso elimina 100% os degraus em ziguezague (shadow acne) causados pela inclinacao\n"
        "    // da superficie sem criar descolamento de sombra (peter-panning).\n"
        "    vec3 dx = (u_ShadowCascadeMatrices[cascade] * vec4(worldDx, 0.0)).xyz * 0.5;\n"
        "    vec3 dy = (u_ShadowCascadeMatrices[cascade] * vec4(worldDy, 0.0)).xyz * 0.5;\n"
        "    float det = dx.x * dy.y - dx.y * dy.x;\n"
        "    vec2 dz_duv = vec2(0.0);\n"
        "    // Scale the degeneracy test to the projected pixel footprint.\n"
        "    // A fixed threshold disables plane correction on high-resolution cascades.\n"
        "    float derivativeScale = length(dx.xy) * length(dy.xy);\n"
        "    if (derivativeScale > 1e-20 && abs(det) > derivativeScale * 1e-4)\n"
        "    {\n"
        "        dz_duv = vec2(\n"
        "            dy.y * dx.z - dx.y * dy.z,\n"
        "            dx.x * dy.z - dy.x * dx.z\n"
        "        ) / det;\n"
        "    }\n"
        "    dz_duv = clamp(dz_duv, vec2(-5.0), vec2(5.0));\n"
        "\n"
        "    vec2 texelSize = CascadeTexelSize();\n"
        "    float slopeTexelBias = (abs(dz_duv.x) * texelSize.x + abs(dz_duv.y) * texelSize.y) * 0.5;\n"
        "    float baseBias = max(0.25 * min(worldTexelSize.x, worldTexelSize.y) / max(u_ShadowCascadeDepthRanges[cascade], 0.001), 0.000001);\n"
        "    float totalBias = slopeTexelBias + baseBias;\n"
        "\n"
        "    // Profundidade do oclusor no centro do texel. O vão entre oclusor\n"
        "    // e receptor, em unidades de mundo, define a penumbra física: a\n"
        "    // sombra de contato fica concentrada e a projetada ao longe se\n"
        "    // difunde — como numa fonte de luz estendida real.\n"
        "    float blockerDepth = SampleCascadeDepth(cascade, projCoords.xy);\n"
        "    float worldDepthRange = max(u_ShadowCascadeDepthRanges[cascade], 0.001);\n"
        "    float preliminaryGap = max(currentDepth - totalBias - blockerDepth, 0.0) * worldDepthRange;\n"
        "    float contactWeight = clamp(u_ContactShadowStrength, 0.0, 1.0) *\n"
        "        (1.0 - smoothstep(0.0, max(u_ContactShadowDistance, 0.01), preliminaryGap));\n"
        "    totalBias *= mix(1.0, 0.5, contactWeight);\n"
        "    float occluderGap = max(currentDepth - totalBias - blockerDepth, 0.0) * worldDepthRange;\n"
        "    if (u_DirectionalShadowDistanceSoftening == 0)\n"
        "        occluderGap = 0.0;\n"
        "\n"
        "    // Penumbra geométrica de uma fonte distante extensa:\n"
        "    // raio = vão oclusor-receptor * tan(raio angular aparente do Sol/Lua).\n"
        "    float penumbraWorld = occluderGap * tan(max(u_DirectionalSourceAngularRadius, 0.0));\n"
        "    vec2 radiusUV = vec2(penumbraWorld) / worldTexelSize * texelSize;\n"
        // O piso do kernel define a largura mínima da penumbra. Nas cascatas
        // próximas (texel sub-centimétrico) um piso de 1 texel somado à
        // interpolação do SubTexelFilter tira o serrilhado da borda. Nas
        // cascatas esparsas o piso fica menor para não repetir o borrão escuro
        // de vários metros que um piso alto criava no contato.
        "    float minRadiusTexels = 0.9;\n"
        "    radiusUV = max(radiusUV, texelSize * minRadiusTexels);\n"
        "    // Account for the receiver pixel footprint without widening the penumbra\n"
        "    // by more than two shadow texels at grazing angles.\n"
        "    vec2 pixelRadius = min((abs(dx.xy) + abs(dy.xy)) * 0.5, texelSize * 2.0);\n"
        "    radiusUV = max(radiusUV, pixelRadius);\n"
        "    radiusUV = min(radiusUV, texelSize * float(textureSize(u_ShadowCascadeMaps[0], 0).x) * 0.05);\n"
        "    float penumbraTexels = max(radiusUV.x / texelSize.x, radiusUV.y / texelSize.y);\n"
        // Amostragem grossa (metade da resolução) no interior da sombra: se todas
        // as amostras concordam (tudo iluminado ou tudo sombreado), evita o loop
        // caro. Apenas nas bordas da sombra roda o filtro completo.
        // A pegada do teste precisa caber dentro do kernel fino e precisa incluir
        // a amostra central. Com a pegada antiga (minimo de 2 texels, sem o
        // centro) o teste declarava "sem sombra" onde o nucleo do filtro ainda
        // via o oclusor: a espinha de sombras estreitas era apagada (faixa clara
        // dentro da sombra) e o miolo ficava erodido em relacao a penumbra.
        "    vec2 coarseRadiusUV = radiusUV * 0.70710678;\n"
        "    float coarseSum = SampleCascadeVisibility(\n"
        "        cascade, projCoords.xy, currentDepth - totalBias) *\n"
        "        clamp(SampleCascadeOpacity(cascade, projCoords.xy), 0.0, 1.0);\n"
        "    vec2 coarseOffsets[4] = vec2[4](\n"
        "        vec2(-coarseRadiusUV.x, -coarseRadiusUV.y),\n"
        "        vec2( coarseRadiusUV.x, -coarseRadiusUV.y),\n"
        "        vec2(-coarseRadiusUV.x,  coarseRadiusUV.y),\n"
        "        vec2( coarseRadiusUV.x,  coarseRadiusUV.y)\n"
        "    );\n"
        "    for (int c = 0; c < 4; ++c)\n"
        "    {\n"
        "        vec2 sampleUV = projCoords.xy + coarseOffsets[c];\n"
        "        float sampleOpacity = clamp(SampleCascadeOpacity(cascade, sampleUV), 0.0, 1.0);\n"
        "        float expectedDepth = currentDepth + dot(dz_duv, coarseOffsets[c]);\n"
        "        coarseSum += SampleCascadeVisibility(cascade, sampleUV, expectedDepth - totalBias) * sampleOpacity;\n"
        "    }\n"
        "    if (penumbraTexels <= 1.0 && coarseSum <= 0.001) return 0.0;\n"
        "    if (penumbraTexels <= 1.0 && coarseSum >= 4.999) return 1.0;\n"
        "\n"
        // Use up to 32 sample counts only on shadow edges for smooth anti-aliasing.
        "    int sampleCount = penumbraTexels < 3.0 ? 16 : (penumbraTexels < 7.0 ? 24 : 32);\n"
        "\n"
        "    // Kernel fixo em coordenadas do shadow map: sem ruído por pixel,\n"
        "    // reduz cintilação temporal enquanto a câmera se move.\n"
        "    float shadow = 0.0;\n"
        "    for (int i = 0; i < 32; ++i)\n"
        "    {\n"
        "        if (i >= sampleCount) break;\n"
        "        vec2 offset = u_PoissonDisk[i] * radiusUV;\n"
        "        vec2 sampleUV = projCoords.xy + offset;\n"
        "        float sampleOpacity = clamp(SampleCascadeOpacity(cascade, sampleUV), 0.0, 1.0);\n"
        "        float expectedDepth = currentDepth + dot(dz_duv, offset);\n"
        "        shadow += SampleCascadeVisibility(\n"
        "            cascade, sampleUV, expectedDepth - totalBias) * sampleOpacity;\n"
        "    }\n"
        "    shadow /= float(sampleCount);\n"
        "    return clamp(shadow, 0.0, 1.0);\n"
        "}\n"
        "\n"
        "float CalculateShadow(vec3 normal, vec3 lightDir)\n"
         "{\n"
         "    if (u_UseShadows == 0 || u_DirectionalShadowsEnabled == 0 || u_ShadowCascadeCount <= 0)\n"
         "        return 0.0;\n"
         "\n"
         "    int cascade = 0;\n"
         "    if (u_ShadowCascadeCount > 1 && ViewDepth > u_ShadowCascadeFarPlanes[0]) cascade = 1;\n"
         "    if (u_ShadowCascadeCount > 2 && ViewDepth > u_ShadowCascadeFarPlanes[1]) cascade = 2;\n"
         "    if (u_ShadowCascadeCount > 3 && ViewDepth > u_ShadowCascadeFarPlanes[2]) cascade = 3;\n"
         "\n"
         "    vec3 worldDx = dFdx(WorldPos);\n"
         "    vec3 worldDy = dFdy(WorldPos);\n"
         "    float shadow = CalculateShadowCascade(cascade, normal, lightDir, worldDx, worldDy);\n"
         "    if (cascade == u_ShadowCascadeCount - 1)\n"
         "    {\n"
         "        float shadowEnd = u_ShadowCascadeFarPlanes[cascade];\n"
         "        float fadeWidth = max(1.0, shadowEnd * 0.05);\n"
         "        shadow *= 1.0 - smoothstep(shadowEnd - fadeWidth, shadowEnd, ViewDepth);\n"
         "    }\n"
         "    if (cascade + 1 < u_ShadowCascadeCount)\n"
         "    {\n"
         "        float split = u_ShadowCascadeFarPlanes[cascade];\n"
         "        float fadeWidth = max(1.5, split * 0.10);\n"
         "        float blend = smoothstep(split - fadeWidth, split, ViewDepth);\n"
         "        if (blend > 0.0)\n"
         "        {\n"
         "            float nextShadow = CalculateShadowCascade(cascade + 1, normal, lightDir, worldDx, worldDy);\n"
         "            shadow = mix(shadow, nextShadow, blend);\n"
         "        }\n"
         "    }\n"
         "    return shadow;\n"
         "}\n"
         "\n"
         "float SamplePointShadowDepth(int index, vec3 direction)\n"
        "{\n"
        "    if (index == 0) return texture(u_PointShadowMap0, direction).r;\n"
        "    if (index == 1) return texture(u_PointShadowMap1, direction).r;\n"
        "    if (index == 2) return texture(u_PointShadowMap2, direction).r;\n"
        "    return texture(u_PointShadowMap3, direction).r;\n"
        "}\n"
        "\n"
        "float SamplePointShadowOpacity(int index, vec3 direction)\n"
        "{\n"
        "    if (index == 0) return texture(u_PointShadowOpacityMap0, direction).r;\n"
        "    if (index == 1) return texture(u_PointShadowOpacityMap1, direction).r;\n"
        "    if (index == 2) return texture(u_PointShadowOpacityMap2, direction).r;\n"
        "    return texture(u_PointShadowOpacityMap3, direction).r;\n"
        "}\n"
        "\n"
        // Cubemap depth uses nearest filtering. Recover the direction through
        // the sampled texel center so the receiver-plane comparison uses the
        // same ray that produced the stored radial depth.
        "vec3 PointShadowTexelDirection(vec3 d)\n"
        "{\n"
        "    vec3 a = abs(d);\n"
        "    vec2 uv;\n"
        "    int face;\n"
        "    if (a.x >= a.y && a.x >= a.z)\n"
        "    {\n"
        "        face = d.x >= 0.0 ? 0 : 1;\n"
        "        uv = vec2(d.x >= 0.0 ? -d.z : d.z, -d.y) / max(a.x, 0.000001);\n"
        "    }\n"
        "    else if (a.y >= a.z)\n"
        "    {\n"
        "        face = d.y >= 0.0 ? 2 : 3;\n"
        "        uv = vec2(d.x, d.y >= 0.0 ? d.z : -d.z) / max(a.y, 0.000001);\n"
        "    }\n"
        "    else\n"
        "    {\n"
        "        face = d.z >= 0.0 ? 4 : 5;\n"
        "        uv = vec2(d.z >= 0.0 ? d.x : -d.x, -d.y) / max(a.z, 0.000001);\n"
        "    }\n"
        "    float stepSize = max(u_PointShadowAngularTexelSize, 0.000001);\n"
        "    float resolution = max(1.0, floor(2.0 / stepSize + 0.5));\n"
        "    vec2 texel = clamp(floor((uv + 1.0) / stepSize), vec2(0.0), vec2(resolution - 1.0));\n"
        "    uv = (texel + 0.5) * stepSize - 1.0;\n"
        "    vec3 ray = face == 0 ? vec3(1.0, -uv.y, -uv.x) :\n"
        "               face == 1 ? vec3(-1.0, -uv.y, uv.x) :\n"
        "               face == 2 ? vec3(uv.x, 1.0, uv.y) :\n"
        "               face == 3 ? vec3(uv.x, -1.0, -uv.y) :\n"
        "               face == 4 ? vec3(uv.x, -uv.y, 1.0) : vec3(-uv.x, -uv.y, -1.0);\n"
        "    return SafeNormalize(ray, d);\n"
        "}\n"
        "float PointReceiverDepth(vec3 direction, vec3 fragToLight, vec3 planeNormal, float currentDepth)\n"
        "{\n"
        "    vec3 ray = PointShadowTexelDirection(direction);\n"
        "    float denom = dot(planeNormal, ray);\n"
        "    if (abs(denom) < 0.02) return currentDepth;\n"
        "    float depth = dot(planeNormal, fragToLight) / denom;\n"
        "    return depth > 0.0 && depth < currentDepth * 4.0 ? depth : currentDepth;\n"
        "}\n"
        "\n"
        "float CalculatePointShadow(int index, vec3 fragToLight, vec3 planeNormal, float sourceRadius, float softness, int distanceSoftening)\n"
        "{\n"
        // Sombras locais têm seu próprio enable por luz. Não podem depender
        // de u_UseShadows, que controla apenas o caminho direcional/global.
        "    if (index < 0 || index >= 4 || u_PointShadowEnabled[index] == 0)\n"
        "        return 0.0;\n"
        "    if (dot(fragToLight, fragToLight) <= 0.000001)\n"
        "        return 0.0;\n"
        "\n"
        "    float farPlane = max(u_PointShadowFarPlanes[index], 0.001);\n"
        "    float currentDepth = length(fragToLight);\n"
        "    if (currentDepth >= farPlane)\n"
        "        return 0.0;\n"
        "\n"
         "    // Bias em unidades do mundo: mais forte em superfícies inclinadas,\n"
         "    // mas limitado para não empurrar a sombra para longe do caster.\n"
        "    float planeCos = max(abs(dot(planeNormal, normalize(fragToLight))), 0.15);\n"
        "    float texelBias = currentDepth * u_PointShadowAngularTexelSize * 0.35 / planeCos;\n"
        "    float bias = max(0.002, min(texelBias, currentDepth * 0.02));\n"
        "    // Vão oclusor→receptor em unidades de mundo: mesma física do sol -\n"
        "    // contato nítido, projeção distante difusa.\n"
        "    vec3 centerDir = SafeNormalize(fragToLight, vec3(0.0, 1.0, 0.0));\n"
        "    float blockerDepth = SamplePointShadowDepth(index, centerDir) * farPlane;\n"
        "    float centerReceiverDepth = PointReceiverDepth(centerDir, fragToLight, planeNormal, currentDepth);\n"
        "    float preliminaryGap = max(centerReceiverDepth - bias - blockerDepth, 0.0);\n"
        "    float contactWeight = clamp(u_ContactShadowStrength, 0.0, 1.0) *\n"
        "        (1.0 - smoothstep(0.0, max(u_ContactShadowDistance, 0.01), preliminaryGap));\n"
        "    bias *= mix(1.0, 0.5, contactWeight);\n"
        "    float occluderGap = max(centerReceiverDepth - bias - blockerDepth, 0.0);\n"
        "    if (distanceSoftening == 0) occluderGap = 0.0;\n"
        "    float physicalSourceRadius = max(sourceRadius, 0.0);\n"
        "    float penumbraWorld = occluderGap * physicalSourceRadius /\n"
        "        max(blockerDepth, physicalSourceRadius);\n"
        // Ajuste artistico opcional em torno do valor fisico: 1.0 reproduz
        // exatamente a penumbra de uma fonte esferica real. Valores menores
        // endurecem a borda (estilo) mas nunca abaixo de metade da fisica,
        // para nao transformar uma luz de area real numa sombra dura.
        "    penumbraWorld *= mix(0.5, 1.0, clamp(softness, 0.0, 1.0));\n"
        "    penumbraWorld = min(penumbraWorld, currentDepth * 0.25);\n"
        // Cubemap texels subtendem a growing footprint on receivers farther from
        // the light. A half-texel, four-tap cross leaves that footprint visibly
        // blocky, so keep a one-texel minimum filter and use a disk kernel.
        "    float minFilterWorld = currentDepth * max(u_PointShadowAngularTexelSize * 0.9, 0.00001);\n"
        "    float filterRadius = max(penumbraWorld, minFilterWorld) / max(currentDepth, 0.001);\n"
        "    vec3 referenceUp = abs(centerDir.y) < 0.95 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);\n"
        "    vec3 tangent = SafeNormalize(cross(centerDir, referenceUp), vec3(1.0, 0.0, 0.0));\n"
        "    vec3 bitangent = cross(centerDir, tangent);\n"
        "\n"
        "    float coarseRadius = max(filterRadius, u_PointShadowAngularTexelSize * 2.0);\n"
        // A fast classification must include the exact center texel. Without
        // it, four diagonal taps can all land on one side of a thin shadow
        // while the receiver center is on the other, producing visible bands.
        "    float centerDepth = SamplePointShadowDepth(index, centerDir) * farPlane;\n"
        "    float centerOpacity = clamp(SamplePointShadowOpacity(index, centerDir), 0.0, 1.0);\n"
        "    float coarseSum = (centerDepth < farPlane && centerReceiverDepth - bias > centerDepth)\n"
        "        ? centerOpacity : 0.0;\n"
        "    vec2 coarseDirs[4] = vec2[4](\n"
        "        vec2(-coarseRadius, -coarseRadius),\n"
        "        vec2( coarseRadius, -coarseRadius),\n"
        "        vec2(-coarseRadius,  coarseRadius),\n"
        "        vec2( coarseRadius,  coarseRadius)\n"
        "    );\n"
        "    for (int c = 0; c < 4; ++c)\n"
        "    {\n"
        "        vec3 sampleDirection = SafeNormalize(centerDir +\n"
        "            (tangent * coarseDirs[c].x + bitangent * coarseDirs[c].y), centerDir);\n"
        "        float closestDepth = SamplePointShadowDepth(index, sampleDirection) * farPlane;\n"
        "        float shadowOpacity = clamp(SamplePointShadowOpacity(index, sampleDirection), 0.0, 1.0);\n"
        "        float receiverDepth = PointReceiverDepth(sampleDirection, fragToLight, planeNormal, currentDepth);\n"
        "        coarseSum += (closestDepth < farPlane && receiverDepth - bias > closestDepth)\n"
        "            ? shadowOpacity : 0.0;\n"
        "    }\n"
        "    if (coarseSum <= 0.001) return 0.0;\n"
        "    if (coarseSum >= 4.999) return 1.0;\n"
        "\n"
        "    float shadow = 0.0;\n"
        // Distributed taps remove the cross-shaped/blocky pattern; broader
        // physical penumbrae use more of the 32-point Poisson kernel (edges only).
        "    float penumbraTexels = filterRadius / max(u_PointShadowAngularTexelSize, 0.00001);\n"
        "    int sampleCount = penumbraTexels < 3.0 ? 16 : (penumbraTexels < 8.0 ? 24 : 32);\n"
        "    for (int i = 0; i < 32; ++i)\n"
        "    {\n"
        "        if (i >= sampleCount) break;\n"
        "        vec2 diskOffset = u_PoissonDisk[i] * filterRadius;\n"
        "        vec3 sampleDirection = SafeNormalize(centerDir +\n"
        "            (tangent * diskOffset.x + bitangent * diskOffset.y), centerDir);\n"
        "        float closestDepth = SamplePointShadowDepth(index, sampleDirection) * farPlane;\n"
        "        float shadowOpacity = SamplePointShadowOpacity(index, sampleDirection);\n"
         "        shadowOpacity = clamp(shadowOpacity, 0.0, 1.0);\n"
         "        float receiverDepth = PointReceiverDepth(sampleDirection, fragToLight, planeNormal, currentDepth);\n"
         "        shadow += (closestDepth < farPlane && receiverDepth - bias > closestDepth)\n"
         "            ? shadowOpacity : 0.0;\n"
        "    }\n"
        "    return shadow / float(sampleCount);\n"
        "}\n"
        "\n"
        // Transmissão direta por volumes de vidro em espaço local. O raio mantém
        // o parâmetro em metros mesmo sob escala não uniforme do objeto.
        // Remove somente a região interna ou a face coplanar duplicada de
        // caixas opacas. O restante da face continua sendo desenhado.
        "bool IsHiddenContactSurface()\n"
        "{\n"
        "    vec3 surfaceNormal = SafeNormalize(Normal, vec3(0.0, 1.0, 0.0));\n"
        "    for (int i = 0; i < u_ContactCount; ++i)\n"
        "    {\n"
        "        vec3 q = (u_ContactWorldToBox[i] * vec4(WorldPos, 1.0)).xyz;\n"
        "        vec3 d = (abs(q) - vec3(1.0)) / max(u_ContactInfo[i].xyz, vec3(1e-7));\n"
        "        float nearest = max(d.x, max(d.y, d.z));\n"
        "        if (nearest > 1.0) continue;\n"
        "        if (nearest < -1.0) return true;\n"
        "        int axis = d.x >= d.y && d.x >= d.z ? 0 : (d.y >= d.z ? 1 : 2);\n"
        "        vec3 boxNormal = vec3(0.0); boxNormal[axis] = q[axis] >= 0.0 ? 1.0 : -1.0;\n"
        "        boxNormal = SafeNormalize(transpose(mat3(u_ContactWorldToBox[i])) * boxNormal, surfaceNormal);\n"
        "        float facing = dot(surfaceNormal, boxNormal);\n"
        "        if (facing < -0.9999 || (facing > 0.9999 && u_ContactInfo[i].w > 0.5)) return true;\n"
        "    }\n"
        "    return false;\n"
        "}\n"
        "vec3 GlassLightTransmission(vec3 direction, float maxDistance)\n"
        "{\n"
        "    vec3 transmission = vec3(1.0);\n"
        "    for (int i = 0; i < u_GlassVolumeCount; ++i)\n"
        "    {\n"
        "        vec3 origin = (u_GlassVolumes[i].inverseModel * vec4(WorldPos, 1.0)).xyz - u_GlassVolumes[i].center;\n"
        "        vec3 ray = (u_GlassVolumes[i].inverseModel * vec4(direction, 0.0)).xyz;\n"
        "        vec3 extent = u_GlassVolumes[i].halfExtent;\n"
        "        float nearT = -1e20; float farT = maxDistance; bool hit = true;\n"
        "        for (int axis = 0; axis < 3; ++axis)\n"
        "        {\n"
        "            if (abs(ray[axis]) < 1e-8) { if (abs(origin[axis]) > extent[axis]) hit = false; }\n"
        "            else\n"
        "            {\n"
        "                float a = (-extent[axis] - origin[axis]) / ray[axis];\n"
        "                float b = ( extent[axis] - origin[axis]) / ray[axis];\n"
        "                nearT = max(nearT, min(a, b)); farT = min(farT, max(a, b));\n"
        "            }\n"
        "        }\n"
        // Ignora a superfície receptora quando o raio começa dentro do próprio vidro.
        "        if (hit && nearT > 0.002 && farT >= nearT && nearT < maxDistance)\n"
        "            transmission *= u_GlassVolumes[i].transmission;\n"
        "    }\n"
        "    return transmission;\n"
        "}\n"
        "void main()\n"
        "{\n"
        "    vec2 uv = TexCoord;\n"
        "    bool isOutsideFixed = false;\n"
        "    if (u_UVMode == 1)\n"
        "    {\n"
        "        // Fixar Desenho: mostra a pintura da celula UMA vez (sem duplicar)\n"
        "        // preservando a proporcao real do desenho (sem esticar) e sem\n"
        "        // depender da escala do objeto. O espaco restante da face recebe a\n"
        "        // cor de fundo do canvas.\n"
        "        vec3 absNorm = abs(SafeNormalize(Normal, vec3(0.0, 1.0, 0.0)));\n"
        "        vec2 faceSize = vec2(1.0);\n"
        "        if (absNorm.z >= absNorm.x && absNorm.z >= absNorm.y)\n"
        "            faceSize = vec2(abs(u_ObjectScale.x), abs(u_ObjectScale.y));\n"
        "        else if (absNorm.x >= absNorm.y && absNorm.x >= absNorm.z)\n"
        "            faceSize = vec2(abs(u_ObjectScale.z), abs(u_ObjectScale.y));\n"
        "        else\n"
        "            faceSize = vec2(abs(u_ObjectScale.x), abs(u_ObjectScale.z));\n"
        "        faceSize = max(faceSize, vec2(0.001));\n"
        "\n"
        "        vec2 grid = max(u_UVAtlasGrid, vec2(1.0));\n"
        "        vec2 cellSize = vec2(1.0) / grid;\n"
        "        vec2 cellIdx = clamp(floor(TexCoord * grid), vec2(0.0), grid - vec2(1.0));\n"
        "        vec2 cellMin = cellIdx * cellSize;\n"
        "        vec2 local = clamp((TexCoord - cellMin) / cellSize, vec2(0.0), vec2(1.0));\n"
        "\n"
        "        // Assimila a proporcao da face a do desenho: o desenho entra\n"
        "        // inteiro e sem distorcao, sobrando faixa de fundo apenas no eixo\n"
        "        // em que a face for mais alongada que o desenho.\n"
        "        float drawAspect = cellSize.x / max(cellSize.y, 0.0001);\n"
        "        float faceAspect = faceSize.x / max(faceSize.y, 0.0001);\n"
        "        vec2 fit = vec2(1.0);\n"
        "        if (faceAspect >= drawAspect)\n"
        "            fit.x = drawAspect / faceAspect;\n"
        "        else\n"
        "            fit.y = faceAspect / drawAspect;\n"
        "        // Keep the painted image at a stable one-unit physical size as\n"
        "        // the object grows uniformly too. Non-uniform dimensions still\n"
        "        // preserve the source image aspect ratio; small faces fill fully.\n"
        "        float physicalScale = min(1.0, 1.0 / max(min(faceSize.x, faceSize.y), 1.0));\n"
        "        fit = clamp(fit * physicalScale, vec2(0.0001), vec2(1.0));\n"
        "\n"
        "        // Ancora o desenho (0..1) conforme o alinhamento escolhido.\n"
        "        vec2 anchorN = vec2(0.5);\n"
        "        int align = int(u_UVExtraParams.x + 0.5);\n"
        "        if (align == 1) anchorN = vec2(0.0, 0.0);\n"
        "        else if (align == 2) anchorN = vec2(1.0, 0.0);\n"
        "        else if (align == 3) anchorN = vec2(0.0, 1.0);\n"
        "        else if (align == 4) anchorN = vec2(1.0, 1.0);\n"
        "        vec2 origin = anchorN - anchorN * fit;\n"
        "        vec2 drawUV = (local - origin) / fit;\n"
        "        if (drawUV.x < 0.0 || drawUV.x > 1.0 || drawUV.y < 0.0 || drawUV.y > 1.0)\n"
        "        {\n"
        "            isOutsideFixed = true;\n"
        "            uv = cellMin;\n"
        "        }\n"
        "        else\n"
        "        {\n"
        "            uv = cellMin + drawUV * cellSize;\n"
        "        }\n"
        "    }\n"
        "    else if (u_UVMode == 4)\n"
        "    {\n"
        "        // AutoTileFace: Repete a textura em cada face de acordo com o tamanho do objeto (sem esticar)\n"
        "        vec3 absNorm = abs(SafeNormalize(Normal, vec3(0.0, 1.0, 0.0)));\n"
        "        vec2 faceScale = vec2(1.0);\n"
        "        if (absNorm.z >= absNorm.x && absNorm.z >= absNorm.y)\n"
        "            faceScale = vec2(abs(u_ObjectScale.x), abs(u_ObjectScale.y));\n"
        "        else if (absNorm.x >= absNorm.y && absNorm.x >= absNorm.z)\n"
        "            faceScale = vec2(abs(u_ObjectScale.z), abs(u_ObjectScale.y));\n"
        "        else\n"
        "            faceScale = vec2(abs(u_ObjectScale.x), abs(u_ObjectScale.z));\n"
        "        faceScale = max(faceScale, vec2(0.001));\n"
        "        float repeatFactor = max(u_UVExtraParams.y, 0.01);\n"
        "        vec2 grid = max(u_UVAtlasGrid, vec2(1.0));\n"
        "        vec2 cellSize = vec2(1.0) / grid;\n"
        "        vec2 cellIdx = clamp(floor(TexCoord * grid), vec2(0.0), grid - vec2(1.0));\n"
        "        vec2 cellMin = cellIdx * cellSize;\n"
        "        vec2 localUV = fract((TexCoord - cellMin) / cellSize * faceScale * repeatFactor);\n"
        "        uv = cellMin + localUV * cellSize;\n"
        "    }\n"
        "    else if (u_UVMode == 5)\n"
        "    {\n"
        "        // NineSlice: Preserva cantos e bordas com proporcao original, esticando apenas o miolo\n"
        "        vec3 absNorm = abs(SafeNormalize(Normal, vec3(0.0, 1.0, 0.0)));\n"
        "        vec2 faceScale = vec2(1.0);\n"
        "        if (absNorm.z >= absNorm.x && absNorm.z >= absNorm.y)\n"
        "            faceScale = vec2(abs(u_ObjectScale.x), abs(u_ObjectScale.y));\n"
        "        else if (absNorm.x >= absNorm.y && absNorm.x >= absNorm.z)\n"
        "            faceScale = vec2(abs(u_ObjectScale.z), abs(u_ObjectScale.y));\n"
        "        else\n"
        "            faceScale = vec2(abs(u_ObjectScale.x), abs(u_ObjectScale.z));\n"
        "        faceScale = max(faceScale, vec2(0.001));\n"
        "        float b = clamp(u_UVExtraParams.z, 0.01, 0.45);\n"
        "        vec2 grid = max(u_UVAtlasGrid, vec2(1.0));\n"
        "        vec2 cellSize = vec2(1.0) / grid;\n"
        "        vec2 cellIdx = clamp(floor(TexCoord * grid), vec2(0.0), grid - vec2(1.0));\n"
        "        vec2 cellMin = cellIdx * cellSize;\n"
        "        vec2 t = clamp((TexCoord - cellMin) / cellSize, vec2(0.0), vec2(1.0));\n"
        "        vec2 borderCoord = b / faceScale;\n"
        "        vec2 mappedUV;\n"
        "        // Eixo X\n"
        "        if (t.x < borderCoord.x)\n"
        "            mappedUV.x = (t.x / max(borderCoord.x, 0.0001)) * b;\n"
        "        else if (t.x > 1.0 - borderCoord.x)\n"
        "            mappedUV.x = (1.0 - b) + ((t.x - (1.0 - borderCoord.x)) / max(borderCoord.x, 0.0001)) * b;\n"
        "        else\n"
        "            mappedUV.x = b + ((t.x - borderCoord.x) / max(1.0 - 2.0 * borderCoord.x, 0.0001)) * (1.0 - 2.0 * b);\n"
        "        // Eixo Y\n"
        "        if (t.y < borderCoord.y)\n"
        "            mappedUV.y = (t.y / max(borderCoord.y, 0.0001)) * b;\n"
        "        else if (t.y > 1.0 - borderCoord.y)\n"
        "            mappedUV.y = (1.0 - b) + ((t.y - (1.0 - borderCoord.y)) / max(borderCoord.y, 0.0001)) * b;\n"
        "        else\n"
        "            mappedUV.y = b + ((t.y - borderCoord.y) / max(1.0 - 2.0 * borderCoord.y, 0.0001)) * (1.0 - 2.0 * b);\n"
        "        uv = cellMin + clamp(mappedUV, vec2(0.0), vec2(1.0)) * cellSize;\n"
        "    }\n"
        "    else if (u_UVMode == 3)\n"
        "    {\n"
        "        vec3 absNorm = abs(SafeNormalize(Normal, vec3(0.0, 1.0, 0.0)));\n"
        "        float uvScale = max(u_UVWorldScale, 0.0001);\n"
        "        if (absNorm.y >= absNorm.x && absNorm.y >= absNorm.z)\n"
        "            uv = WorldPos.xz * uvScale;\n"
        "        else if (absNorm.x >= absNorm.y && absNorm.x >= absNorm.z)\n"
        "            uv = WorldPos.zy * uvScale;\n"
        "        else\n"
        "            uv = WorldPos.xy * uvScale;\n"
        "    }\n"
        "\n"
        "    // Fora da area do desenho no modo Fixar Desenho: preenche com a cor de\n"
        "    // fundo do canvas em vez de amostrar um texel arbitrario da textura.\n"
        "    vec4 texColor = isOutsideFixed ? u_CanvasBgColor : texture(u_Diffuse, uv);\n"
        "\n"
        "    float alpha = texColor.a * clamp(u_Opacity, 0.0, 1.0);\n"
        "    if (alpha <= 0.001) discard;\n"
        "    if (u_EditorSelectionUnlit != 0)\n"
        "    {\n"
        "        vec3 unlitColor = u_ParticleTextured != 0 ? texColor.rgb * u_Color : u_Color;\n"
        "        FragColor = vec4(unlitColor, alpha);\n"
        "        EmissionBuffer = vec4(0.0);\n"
        "        return;\n"
        "    }\n"
        "    if (u_ContactCount > 0 && IsHiddenContactSurface()) discard;\n"
        "\n"
        "    vec3 baseColor = texColor.rgb * u_Color;\n"
        "    vec3 emissionColor = vec3(1.0);\n"
        "    if (u_HasEmissionMap != 0)\n"
        "        emissionColor = texture(u_EmissionMap, uv).rgb;\n"
        "    vec3 emission = baseColor * emissionColor * max(u_EmissionStrength, 0.0);\n"
        "    vec3 normal = SafeNormalize(Normal, vec3(0.0, 1.0, 0.0));\n"
        "    if (u_MaterialType == 2 && u_HasDiffuseTexture == 0)\n"
        "    {\n"
        "        vec3 axis = abs(normal);\n"
        "        vec2 woodUV = axis.y >= axis.x && axis.y >= axis.z ? WorldPos.xz :\n"
        "                      (axis.x >= axis.z ? WorldPos.zy : WorldPos.xy);\n"
        "        float broadGrain = sin(woodUV.y * 15.0 + sin(woodUV.x * 2.1) * 1.8 +\n"
        "                              sin(woodUV.y * 3.7 + woodUV.x) * 0.7);\n"
        "        float fineGrain = sin(woodUV.y * 43.0 + sin(woodUV.x * 5.0) * 2.0);\n"
        "        float grain = smoothstep(-0.65, 0.78, broadGrain + fineGrain * 0.12);\n"
        "        float grainAA = max(fwidth(woodUV.y * 15.0), 0.02);\n"
        "        float grainMix = smoothstep(-grainAA, grainAA, grain - 0.48);\n"
        "        baseColor *= mix(0.74, 1.08, grainMix);\n"
        "    }\n"
        "    if (u_HasNormalMap != 0)\n"
        "    {\n"
        "        vec3 dp1 = dFdx(WorldPos);\n"
        "        vec3 dp2 = dFdy(WorldPos);\n"
        "        vec2 duv1 = dFdx(uv);\n"
        "        vec2 duv2 = dFdy(uv);\n"
        "        float determinant = duv1.x * duv2.y - duv1.y * duv2.x;\n"
        "        if (abs(determinant) > 0.000001)\n"
        "        {\n"
        "            float invDet = 1.0 / determinant;\n"
        "            vec3 tangentRaw = (dp1 * duv2.y - dp2 * duv1.y) * invDet;\n"
        "            vec3 bitangentRaw = (dp2 * duv1.x - dp1 * duv2.x) * invDet;\n"
        "            vec3 tangent = SafeNormalize(tangentRaw - normal * dot(normal, tangentRaw),\n"
        "                abs(normal.y) < 0.9 ? SafeNormalize(cross(vec3(0.0, 1.0, 0.0), normal), vec3(1.0, 0.0, 0.0))\n"
        "                                     : SafeNormalize(cross(vec3(1.0, 0.0, 0.0), normal), vec3(0.0, 0.0, 1.0)));\n"
        "            float tangentHandedness = dot(cross(normal, tangent), bitangentRaw) < 0.0 ? -1.0 : 1.0;\n"
        "            vec3 bitangent = SafeNormalize(cross(normal, tangent), vec3(0.0, 0.0, 1.0)) * tangentHandedness;\n"
        "            vec3 mappedNormal = texture(u_NormalMap, uv).xyz * 2.0 - 1.0;\n"
        "            mappedNormal.xy *= clamp(u_NormalStrength, 0.0, 2.0);\n"
        "            normal = SafeNormalize(mat3(tangent, bitangent, normal) * mappedNormal, normal);\n"
        "        }\n"
        "    }\n"
        "    if ((u_ReflectionDoubleSided != 0 || u_MaterialType == 4) && !gl_FrontFacing)\n"
        "        normal = -normal;\n"
        "    vec3 lightDir = SafeNormalize(-u_LightDirection, vec3(0.0, 1.0, 0.0));\n"
        "    vec3 viewDir  = SafeNormalize(u_CameraPosition - WorldPos, vec3(0.0, 0.0, 1.0));\n"
        "    float metallic = clamp(u_Metallic, 0.0, 1.0);\n"
        "    float roughness = clamp(u_Roughness, 0.04, 1.0);\n"
        // Use the geometric receiver plane, not the normal map, for shadow
        // depth comparisons. Derivatives must be evaluated before light loops.
        "    vec3 shadowPlaneNormal = SafeNormalize(cross(dFdx(WorldPos), dFdy(WorldPos)), normal);\n"
        "    if (dot(shadowPlaneNormal, normal) < 0.0) shadowPlaneNormal = -shadowPlaneNormal;\n"
        "    float shadow = CalculateShadow(shadowPlaneNormal, lightDir);\n"
        "    \n"
        "    // Aplicar Local Light settings se habilitado, senão usa valores globais\n"
        "    float receiverShadowStrength = u_ReceiveShadows != 0 ? 1.0 : 0.0;\n"
        "    if (u_LocalLightEnabled != 0)\n"
        "        receiverShadowStrength *= clamp(u_ShadowStrength, 0.0, 1.0);\n"
        "    float shadowStrength = u_GlobalShadowStrength * receiverShadowStrength;\n"
        "    float shadowBias = 0.005;\n"
        "    if (u_LocalLightEnabled != 0)\n"
        "    {\n"
        "        shadowBias = u_ShadowBias;\n"
        "    }\n"
        "    \n"
        "    float shadowMask = shadow * clamp(shadowStrength, 0.0, 1.0);\n"
        "    float globalLightEnabled = u_GlobalLightEnabledNew != 0 ? 1.0 : 0.0;\n"
        "    // A luz do ceu e ambiente escala com a presenca de luz celeste (sol/lua).\n"
        "    // Na ausencia de sol e luzes locais, a cena fica em escuridao total realista (sem brilho radioativo no escuro).\n"
        "    float celestialFactor = clamp(u_LightIntensity, 0.0, 1.0);\n"
        "    vec3 skyColor = u_AmbientColorNew * u_AmbientIntensity * celestialFactor;\n"
        "    vec3 ambientScale = vec3(u_GlobalIntensity) * skyColor;\n"
        "    \n"
        "    // Aplicar influência de luz local\n"
        "    float sunInfluence = u_SunLightInfluence;\n"
        "    float artificialInfluence = u_ArtificialLightInfluence;\n"
        "    float ambientInfluence = u_AmbientLightInfluence;\n"
        "    if (u_LocalLightEnabled == 0)\n"
        "    {\n"
        "        sunInfluence = 1.0;\n"
        "        artificialInfluence = 1.0;\n"
        "        ambientInfluence = 1.0;\n"
        "    }\n"
        "    \n"
        "    vec3 F0 = mix(vec3(0.04 * clamp(u_Specular, 0.0, 1.0)), baseColor, metallic);\n"
        "    vec3 direct = EvaluateDirectBRDF(baseColor, metallic, roughness, u_Specular,\n"
        "        normal, lightDir, viewDir) * u_LightColor * u_LightIntensity * globalLightEnabled * sunInfluence;\n"
        "    direct *= (1.0 - shadowMask);\n"
        "    direct *= GlassLightTransmission(lightDir, 10000.0);\n"
        "    // Atenua a luz do ceu/ambiente em areas sob telhado ou oclusao (evita o quarto cinza lavado)\n"
        "    // Atenua suavemente a luz ambiente sob sombra direta (preserva luz difusa do ceu)\n"
        "    float shadowAmbientOcclusion = mix(1.0, 0.85, shadowMask);\n"
        "    vec3 ambient = baseColor * (1.0 - metallic) * ambientScale * u_AmbientLight * globalLightEnabled * ambientInfluence * shadowAmbientOcclusion / PI;\n"
        "    vec3 localDirectContrib = vec3(0.0);\n"
        "    vec3 localIndirectRadiance = vec3(0.0);\n"
        "    for (int i = 0; i < u_PointLightCount; ++i)\n"
        "    {\n"
        "        vec3  toLight  = u_PointLights[i].Position - WorldPos;\n"
        "        float r        = max(u_PointLights[i].Radius, 0.001);\n"
        "        float distSquared = dot(toLight, toLight);\n"
        "        if (distSquared >= r * r) continue;\n"
        "        float dist     = sqrt(max(distSquared, 0.0));\n"
        "        float normDist = clamp(dist / r, 0.0, 1.0);\n"
        "        float window   = clamp(1.0 - normDist * normDist * normDist * normDist, 0.0, 1.0);\n"
        "        // A queda 1/d² original apagava a luz muito antes da borda do\n"
        "        // range em alcances longos. O penalty é atenuado pelo quadrado\n"
        "        // do range: Range <= 10 fica idêntico ao comportamento anterior.\n"
        "        float distPenalty = 0.18 * min(1.0, 100.0 / (r * r));\n"
        "        float atten    = (window * window) / (1.0 + (dist * dist) * distPenalty) * 2.8;\n"
        "        vec3  toLightDir = SafeNormalize(toLight, vec3(0.0, 1.0, 0.0));\n"
        "        float pointShadow = CalculatePointShadow(\n"
        "            u_PointLights[i].ShadowIndex, -toLight, shadowPlaneNormal,\n"
        "            u_PointLights[i].SourceRadius, u_PointLights[i].ShadowSoftness\n"
        "            , u_PointLights[i].DistanceSoftening\n"
        "        );\n"
         "        float localVisibility = 1.0 - pointShadow * clamp(u_PointLights[i].ShadowStrength, 0.0, 1.0) * receiverShadowStrength;\n"
        "        localDirectContrib += EvaluateDirectBRDFSoft(baseColor, metallic, roughness, u_Specular,\n"
        "            normal, toLightDir, viewDir, u_PointLights[i].SourceRadius, dist) * u_PointLights[i].Color *\n"
        "            u_PointLights[i].Intensity * atten * localVisibility * artificialInfluence *\n"
        "            GlassLightTransmission(toLightDir, dist);\n"
        "        if (u_PointLights[i].IndirectContribution != 0)\n"
        "            localIndirectRadiance += u_PointLights[i].Color * u_PointLights[i].Intensity * atten * 0.015 * artificialInfluence;\n"
        "    }\n"
        "\n"
        "    vec3 spotContrib = vec3(0.0);\n"
        "    for (int i = 0; i < u_SpotLightCount; ++i)\n"
        "    {\n"
        "        vec3  toLight    = u_SpotLights[i].Position - WorldPos;\n"
        "        float r          = max(u_SpotLights[i].Range, 0.001);\n"
        "        float distSquared = dot(toLight, toLight);\n"
        "        if (distSquared >= r * r) continue;\n"
        "        float dist       = sqrt(max(distSquared, 0.0));\n"
        "        vec3  toLightDir = SafeNormalize(toLight, vec3(0.0, 1.0, 0.0));\n"
        "        float cosTheta   = dot(SafeNormalize(-u_SpotLights[i].Direction, vec3(0.0, -1.0, 0.0)), toLightDir);\n"
        "        if (cosTheta <= u_SpotLights[i].OuterCos) continue;\n"
        "        float normDist   = clamp(dist / r, 0.0, 1.0);\n"
        "        float window     = clamp(1.0 - normDist * normDist * normDist * normDist, 0.0, 1.0);\n"
        "        // Mesma compensação de alcance das point lights (ver acima).\n"
        "        float distPenalty = 0.18 * min(1.0, 100.0 / (r * r));\n"
        "        float atten      = (window * window) / (1.0 + (dist * dist) * distPenalty) * 2.8;\n"
        "        float epsilon    = u_SpotLights[i].InnerCos - u_SpotLights[i].OuterCos;\n"
        "        // Penumbra suave: a transicao inner->outer do cone deixa de ter vinco.\n"
        "        float coneLinear = clamp((cosTheta - u_SpotLights[i].OuterCos) / max(epsilon, 0.0001), 0.0, 1.0);\n"
        "        float coneFactor = coneLinear * coneLinear * (3.0 - 2.0 * coneLinear);\n"
        "        float spotShadow = CalculatePointShadow(\n"
        "            u_SpotLights[i].ShadowIndex, -toLight, shadowPlaneNormal,\n"
        "            u_SpotLights[i].SourceRadius, u_SpotLights[i].ShadowSoftness\n"
        "            , u_SpotLights[i].DistanceSoftening\n"
        "        );\n"
         "        float localVisibility = clamp(1.0 - spotShadow * clamp(u_SpotLights[i].ShadowStrength, 0.0, 1.0) * receiverShadowStrength, 0.0, 1.0);\n"
        "        localDirectContrib += EvaluateDirectBRDFSoft(baseColor, metallic, roughness, u_Specular,\n"
        "            normal, toLightDir, viewDir, u_SpotLights[i].SourceRadius, dist) * u_SpotLights[i].Color *\n"
        "            u_SpotLights[i].Intensity * atten * coneFactor * localVisibility * artificialInfluence *\n"
        "            GlassLightTransmission(toLightDir, dist);\n"
        "        if (u_SpotLights[i].IndirectContribution != 0)\n"
        "            localIndirectRadiance += u_SpotLights[i].Color * u_SpotLights[i].Intensity * atten * coneFactor * 0.015 * artificialInfluence;\n"
        "    }\n"
        "\n"
        "    float hemisphere = clamp(normal.y * 0.5 + 0.5, 0.0, 1.0);\n"
        "    // Irradiancia hemisferica proporcional a cor do ceu e ao sol (sem piso constante indevido)\n"
        "    vec3 skyIrradiance = skyColor * mix(0.12, 1.0, hemisphere);\n"
        "    // Sem IBL: irradiancia hemisferica e uma aproximacao ambiente\n"
        "    // barata, nao GI dinamica multi-bounce. Com IBL ativo o probe\n"
        "    // Com IBL ativo, a irradiancia do probe substitui a aproximacao\n"
        "    // hemisferica e o environment specular flat. Sem IBL, o caminho\n"
        "    // antigo continua identico (compatibilidade com projetos leves).\n"
        "    float envApproxWeight = (u_IBLActive != 0) ? 0.0 : 1.0;\n"
        "    vec3 diffuseIndirect = baseColor * (1.0 - metallic) / PI;\n"
        "    vec3 indirect = diffuseIndirect * (skyIrradiance * u_SkyLightIntensity * globalLightEnabled * shadowAmbientOcclusion * envApproxWeight +\n"
        "        localIndirectRadiance) * u_IndirectIntensity;\n"
        "    vec3 reflectedEnvironmentDir = reflect(-viewDir, normal);\n"
        "    float reflectedSky = smoothstep(-0.28, 0.62, reflectedEnvironmentDir.y);\n"
        "    vec3 environmentColor = mix(vec3(0.055, 0.060, 0.068),\n"
        "        max(u_AmbientColorNew, vec3(0.035)) * 1.35, reflectedSky);\n"
        "    float environmentGloss = (1.0 - roughness * 0.78) * u_SkyLightIntensity *\n"
        "        u_IndirectIntensity * globalLightEnabled * shadowAmbientOcclusion * envApproxWeight;\n"
        "    vec3 environmentSpecular = FresnelSchlick(max(dot(normal, viewDir), 0.0), F0) *\n"
        "        environmentColor * environmentGloss;\n"
        "    vec3 iblContribution = vec3(0.0);\n"
        "    if (u_IBLActive != 0)\n"
        "    {\n"
        "        float envNdotV = clamp(dot(normal, viewDir), 0.0, 1.0);\n"
        "        // A irradiancia do probe ja e coseno-convoluida (equivale a\n"
        "        // radiancia / PI). O tinte do ceu escala a resposta inteira.\n"
        "        vec3 envIrradiance = texture(u_EnvIrradiance, normal).rgb * max(u_AmbientColorNew, vec3(0.0));\n"
        "        vec3 envSpecularLight = textureLod(u_EnvSpecular, reflectedEnvironmentDir,\n"
        "            roughness * ENV_GGX_LODS).rgb * max(u_AmbientColorNew, vec3(0.0));\n"
        "        float envVisibility = u_SkyLightIntensity * u_IndirectIntensity *\n"
        "            globalLightEnabled * shadowAmbientOcclusion;\n"
        "        vec3 iblDiffuse = envRadianceLambertian(envIrradiance, envNdotV, roughness,\n"
        "            baseColor * (1.0 - metallic), F0);\n"
        "        vec3 iblSpecular = envRadianceGGX(envSpecularLight, envNdotV, roughness, F0);\n"
        "        iblContribution = (iblDiffuse + iblSpecular) * envVisibility;\n"
        "    }\n"
        "    vec3 finalColor = direct + ambient + localDirectContrib + indirect +\n"
        "        environmentSpecular + iblContribution + emission;\n"
        "\n"
        "    // ---- Mirror reflection (suporta UltraPerformance ate Ultra) ----\n"
        "    if (u_MirrorMode == 1 && u_MirrorEnabled != 0)\n"
        "    {\n"
        "        vec4 reflectedClip = u_MirrorViewProjection * vec4(WorldPos, 1.0);\n"
        "        vec2 mirrorUV = reflectedClip.xy / max(abs(reflectedClip.w), 0.00001) * 0.5 + 0.5;\n"
        "        vec3 mirrorSample;\n"
        "        bool reflectionVisible = reflectedClip.w > 0.0 &&\n"
        "            reflectedClip.z >= -reflectedClip.w && reflectedClip.z <= reflectedClip.w &&\n"
        "            all(greaterThanEqual(mirrorUV, vec2(0.0))) &&\n"
        "            all(lessThanEqual(mirrorUV, vec2(1.0)));\n"
        "        if (reflectionVisible)\n"
        "        {\n"
        "            vec2 blurStep = vec2(u_MirrorBlur * 0.0035);\n"
        "            mirrorSample = texture(u_MirrorTexture, mirrorUV).rgb;\n"
        "            if (u_MirrorBlur > 0.002)\n"
        "            {\n"
        "                mirrorSample = mirrorSample * 0.40 +\n"
        "                    (texture(u_MirrorTexture, mirrorUV + vec2(blurStep.x, 0.0)).rgb +\n"
        "                    texture(u_MirrorTexture, mirrorUV - vec2(blurStep.x, 0.0)).rgb +\n"
        "                    texture(u_MirrorTexture, mirrorUV + vec2(0.0, blurStep.y)).rgb +\n"
        "                    texture(u_MirrorTexture, mirrorUV - vec2(0.0, blurStep.y)).rgb) * 0.15;\n"
        "            }\n"
        "        }\n"
        "        else\n"
        "        {\n"
        "            float reflectedHemi = clamp(reflect(-viewDir, normal).y * 0.5 + 0.5, 0.0, 1.0);\n"
        "            mirrorSample = mix(vec3(0.12, 0.14, 0.17), max(u_AmbientColorNew, vec3(0.12)), reflectedHemi);\n"
        "        }\n"
        "        float mirrorFresnel = mix(0.92, 1.0, pow(1.0 - max(dot(normal, viewDir), 0.0), 3.0));\n"
        "        float mirrorAlpha = clamp(u_MirrorIntensity, 0.0, 1.0) * mirrorFresnel;\n"
        "        finalColor = mix(finalColor, mirrorSample, mirrorAlpha);\n"
        "    }\n"
        "    else if (u_MirrorMode == 3 && u_MirrorCubeEnabled != 0)\n"
        "    {\n"
        "        vec3 cubeReflection = textureLod(u_MirrorCubeTexture, reflectedEnvironmentDir,\n"
        "            clamp(u_MirrorBlur, 0.0, 1.0) * 4.0).rgb;\n"
        "        float cubeFresnel = mix(0.90, 1.0, pow(1.0 - max(dot(normal, viewDir), 0.0), 3.0));\n"
        "        finalColor = mix(finalColor, cubeReflection, clamp(u_MirrorIntensity, 0.0, 1.0) * cubeFresnel);\n"
        "    }\n"
        "    else if (u_MirrorMode == 2)\n"
        "    {\n"
        "        // Modo Ultra Performance / sem FBO: reflexo cromado PBR levissimo apenas para espelho\n"
        "        vec3 reflDir = reflect(-viewDir, normal);\n"
        "        float skyHemi = clamp(reflDir.y * 0.5 + 0.5, 0.0, 1.0);\n"
        "        vec3 chrome = mix(vec3(0.20, 0.25, 0.30), u_AmbientColorNew * 2.5 + vec3(0.85, 0.90, 0.95), skyHemi);\n"
        "        finalColor = mix(finalColor, chrome * baseColor, 0.85);\n"
        "    }\n"
        "\n"
        "    // Vidro transparente ainda precisa mostrar a tonalidade escolhida.\n"
        "    // O highlight quase branco do preset especular antes dominava o\n"
        "    // albedo e, com alpha baixo, fazia a cor parecer não responder.\n"
        "    if (u_MaterialType == 4)\n"
        "    {\n"
        "        vec3 glassTint = mix(vec3(1.0), clamp(baseColor, 0.0, 1.0), 0.72);\n"
        "        float glassFresnel = pow(1.0 - clamp(dot(normal, viewDir), 0.0, 1.0), 5.0);\n"
        "        finalColor = mix(finalColor, environmentColor, 0.18 + 0.62 * glassFresnel);\n"
        "        finalColor *= glassTint;\n"
        "        alpha = clamp(alpha + (1.0 - alpha) * glassFresnel * 0.65, 0.0, 1.0);\n"
        "    }\n"
        "\n"
        "    // Scene exposure pre-PP (pipeline aplica exposure completa no Color Grading).\n"
        "    finalColor *= exp2(u_SceneExposure);\n"
        "\n"
        "    // Fog: aplicado no shader principal porque depende de WorldPos.\n"
        "    if (u_GlobalFogEnabled != 0)\n"
        "    {\n"
        "        float distanceToCamera = length(u_CameraPosition - WorldPos);\n"
        "        float rangeFactor = smoothstep(u_GlobalFogStart, max(u_GlobalFogEnd, u_GlobalFogStart + 0.01), distanceToCamera);\n"
        "        float densityFactor = 1.0 - exp(-max(distanceToCamera - u_GlobalFogStart, 0.0) * u_GlobalFogDensity);\n"
        "        float fogFactor = clamp(rangeFactor * densityFactor, 0.0, 1.0);\n"
        "        finalColor = mix(finalColor, u_GlobalFogColor, fogFactor);\n"
        "    }\n"
        "\n"
        "    // Gamma linear -> monitor? NAO. A pipeline de PP aplica gamma correto\n"
        "    // no tone map final. Saida e LINEAR HDR para o FBO RGBA16F.\n"
        "\n"
        "    FragColor = vec4(max(finalColor, vec3(0.0)), alpha);\n"
        "    EmissionBuffer = vec4(max(emission, vec3(0.0)) * exp2(u_SceneExposure), alpha);\n"
        "}\n";

    unsigned int vertexShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertexShader, 1, &vertexShaderSource, nullptr);
    glCompileShader(vertexShader);
    const bool vertexCompiled = CheckShaderStage(vertexShader, "vertex principal");

    unsigned int fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragmentShader, 1, &fragmentShaderSource, nullptr);
    glCompileShader(fragmentShader);
    const bool fragmentCompiled = CheckShaderStage(fragmentShader, "fragment principal");

    m_ProgramID = glCreateProgram();

    glAttachShader(m_ProgramID, vertexShader);
    glAttachShader(m_ProgramID, fragmentShader);
    glLinkProgram(m_ProgramID);
    const bool programLinked = CheckShaderProgram(m_ProgramID, "programa principal");

    glDeleteShader(vertexShader);
    glDeleteShader(fragmentShader);

    // Nunca deixe o viewport inteiro vazio por causa de uma extensão GLSL
    // incompatível. Alguns drivers recusam construções mais novas usadas
    // somente nas sombras locais (por exemplo, indexação dinâmica de arrays
    // de samplers). Nesse caso, cria um pipeline mínimo de geometria para o
    // editor: o mesh volta a aparecer e o shader completo continua sendo
    // tentado normalmente em drivers compatíveis.
    bool shaderReady = vertexCompiled && fragmentCompiled && programLinked;
    if (!shaderReady)
    {
        const char* fallbackVertexSource =
            "#version 330 core\n"
            "layout(location = 0) in vec3 aPos;\n"
            "uniform mat4 u_Model;\n"
            "uniform mat4 u_View;\n"
            "uniform mat4 u_Projection;\n"
            "void main()\n"
            "{\n"
            "    gl_Position = u_Projection * u_View * u_Model * vec4(aPos, 1.0);\n"
            "}\n";
        const char* fallbackFragmentSource =
            "#version 330 core\n"
            "uniform vec3 u_Color;\n"
            "uniform float u_Opacity;\n"
            "out vec4 FragColor;\n"
            "void main()\n"
            "{\n"
            "    FragColor = vec4(max(u_Color, vec3(0.08)), clamp(u_Opacity, 0.0, 1.0));\n"
            "}\n";

        unsigned int fallbackVertex = glCreateShader(GL_VERTEX_SHADER);
        glShaderSource(fallbackVertex, 1, &fallbackVertexSource, nullptr);
        glCompileShader(fallbackVertex);
        const bool fallbackVertexCompiled =
            CheckShaderStage(fallbackVertex, "vertex fallback");

        unsigned int fallbackFragment = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(fallbackFragment, 1, &fallbackFragmentSource, nullptr);
        glCompileShader(fallbackFragment);
        const bool fallbackFragmentCompiled =
            CheckShaderStage(fallbackFragment, "fragment fallback");

        unsigned int fallbackProgram = glCreateProgram();
        glAttachShader(fallbackProgram, fallbackVertex);
        glAttachShader(fallbackProgram, fallbackFragment);
        glLinkProgram(fallbackProgram);
        const bool fallbackLinked =
            CheckShaderProgram(fallbackProgram, "programa fallback");

        glDeleteShader(fallbackVertex);
        glDeleteShader(fallbackFragment);

        if (fallbackVertexCompiled && fallbackFragmentCompiled && fallbackLinked)
        {
            glDeleteProgram(m_ProgramID);
            m_ProgramID = fallbackProgram;
            shaderReady = true;
            std::cerr << "[Shader] Usando pipeline fallback para manter os meshes visiveis." << std::endl;
        }
        else
        {
            glDeleteProgram(fallbackProgram);
        }
    }

    // Cache uniform locations and set sampler units
    glUseProgram(m_ProgramID);
    m_LocModel            = glGetUniformLocation(m_ProgramID, "u_Model");
    m_LocInstanced        = glGetUniformLocation(m_ProgramID, "u_Instanced");
    m_LocSkinningEnabled  = glGetUniformLocation(m_ProgramID, "u_SkinningEnabled");
    m_LocSkinMatrices     = glGetUniformLocation(m_ProgramID, "u_SkinMatrices[0]");
    m_LocView             = glGetUniformLocation(m_ProgramID, "u_View");
    m_LocProjection       = glGetUniformLocation(m_ProgramID, "u_Projection");
    m_LocCameraPosition   = glGetUniformLocation(m_ProgramID, "u_CameraPosition");
    m_LocLightSpaceMatrix = glGetUniformLocation(m_ProgramID, "u_LightSpaceMatrix");
    m_LocColor            = glGetUniformLocation(m_ProgramID, "u_Color");
    m_LocOpacity          = glGetUniformLocation(m_ProgramID, "u_Opacity");
    m_LocDiffuse          = glGetUniformLocation(m_ProgramID, "u_Diffuse");
    m_LocShadowMap        = glGetUniformLocation(m_ProgramID, "u_ShadowMap");
    m_LocShadowOpacityMap = glGetUniformLocation(m_ProgramID, "u_ShadowOpacityMap");
    m_LocShadowOpacityArray = glGetUniformLocation(m_ProgramID, "u_ShadowCascadeOpacityMap");
    m_LocShadowCascadeFarPlanes = glGetUniformLocation(
        m_ProgramID, "u_ShadowCascadeFarPlanes[0]");
    m_LocShadowCascadeDepthRanges = glGetUniformLocation(
        m_ProgramID, "u_ShadowCascadeDepthRanges[0]");
    m_LocShadowCascadeWorldTexelSizes = glGetUniformLocation(
        m_ProgramID, "u_ShadowCascadeWorldTexelSizes[0]");
    m_LocDirectionalSourceAngularRadius = glGetUniformLocation(
        m_ProgramID, "u_DirectionalSourceAngularRadius");
    m_LocPointShadowAngularTexelSize = glGetUniformLocation(
        m_ProgramID, "u_PointShadowAngularTexelSize");
    m_LocPoissonDisk = glGetUniformLocation(
        m_ProgramID, "u_PoissonDisk[0]");
    m_LocShadowCascadeCount = glGetUniformLocation(
        m_ProgramID, "u_ShadowCascadeCount");
    for (int i = 0; i < MAX_SHADOW_CASCADES; ++i)
    {
        m_LocShadowCascadeMatrices[i] = glGetUniformLocation(
            m_ProgramID,
            (std::string("u_ShadowCascadeMatrices[") + std::to_string(i) + "]").c_str());
    }
    m_LocUseShadows       = glGetUniformLocation(m_ProgramID, "u_UseShadows");
    m_LocDirectionalShadowsEnabled = glGetUniformLocation(
        m_ProgramID, "u_DirectionalShadowsEnabled");
    m_LocDirectionalShadowDistanceSoftening = glGetUniformLocation(
        m_ProgramID, "u_DirectionalShadowDistanceSoftening");
    m_LocDirectionalShadowSubTexelFilter = glGetUniformLocation(
        m_ProgramID, "u_DirectionalShadowSubTexelFilter");
    m_LocMetallic         = glGetUniformLocation(m_ProgramID, "u_Metallic");
    m_LocRoughness        = glGetUniformLocation(m_ProgramID, "u_Roughness");
    m_LocSpecular         = glGetUniformLocation(m_ProgramID, "u_Specular");
    m_LocEmissionStrength = glGetUniformLocation(m_ProgramID, "u_EmissionStrength");
    m_LocMaterialType = glGetUniformLocation(m_ProgramID, "u_MaterialType");
    m_LocContactCount = glGetUniformLocation(m_ProgramID, "u_ContactCount");
    m_CachedContactCount = -1;
    for (int i = 0; i < MAX_CONTACT_BOXES; ++i)
    {
        const std::string index = "[" + std::to_string(i) + "]";
        m_LocContactMatrices[i] = glGetUniformLocation(m_ProgramID, ("u_ContactWorldToBox" + index).c_str());
        m_LocContactInfo[i] = glGetUniformLocation(m_ProgramID, ("u_ContactInfo" + index).c_str());
    }
    m_LocGlassVolumeCount = glGetUniformLocation(m_ProgramID, "u_GlassVolumeCount");
    for (int i = 0; i < MAX_GLASS_VOLUMES; ++i)
    {
        const std::string prefix = "u_GlassVolumes[" + std::to_string(i) + "].";
        auto& loc = m_LocGlassVolumes[i];
        loc.InverseModel = glGetUniformLocation(m_ProgramID, (prefix + "inverseModel").c_str());
        loc.Center = glGetUniformLocation(m_ProgramID, (prefix + "center").c_str());
        loc.HalfExtent = glGetUniformLocation(m_ProgramID, (prefix + "halfExtent").c_str());
        loc.Transmission = glGetUniformLocation(m_ProgramID, (prefix + "transmission").c_str());
    }
    m_LocHasDiffuseTexture = glGetUniformLocation(m_ProgramID, "u_HasDiffuseTexture");

    // Local Light uniforms
    m_LocLocalLightEnabled = glGetUniformLocation(m_ProgramID, "u_LocalLightEnabled");
    m_LocSunLightInfluence = glGetUniformLocation(m_ProgramID, "u_SunLightInfluence");
    m_LocArtificialLightInfluence = glGetUniformLocation(m_ProgramID, "u_ArtificialLightInfluence");
    m_LocAmbientLightInfluence = glGetUniformLocation(m_ProgramID, "u_AmbientLightInfluence");
    m_LocReceiveShadows = glGetUniformLocation(m_ProgramID, "u_ReceiveShadows");
    m_LocShadowStrength = glGetUniformLocation(m_ProgramID, "u_ShadowStrength");
    m_LocShadowBias = glGetUniformLocation(m_ProgramID, "u_ShadowBias");
    m_LocEnableReflections = glGetUniformLocation(m_ProgramID, "u_EnableReflections");
    m_LocReflectionStrength = glGetUniformLocation(m_ProgramID, "u_ReflectionStrength");
    m_LocEnableAO = glGetUniformLocation(m_ProgramID, "u_EnableAO");
    m_LocAOStrength = glGetUniformLocation(m_ProgramID, "u_AOStrength");

    m_LocGlobalEnabled    = glGetUniformLocation(m_ProgramID, "u_GlobalLightEnabled");
    m_LocGlobalBrightness = glGetUniformLocation(m_ProgramID, "u_GlobalBrightness");
    m_LocGlobalContrast   = glGetUniformLocation(m_ProgramID, "u_GlobalContrast");
    m_LocGlobalSaturation = glGetUniformLocation(m_ProgramID, "u_GlobalSaturation");
    m_LocGlobalExposure   = glGetUniformLocation(m_ProgramID, "u_GlobalExposure");
    m_LocGlobalTint       = glGetUniformLocation(m_ProgramID, "u_GlobalTint");
    m_LocGlobalGamma      = glGetUniformLocation(m_ProgramID, "u_GlobalGamma");
    m_LocGlobalFogEnabled = glGetUniformLocation(m_ProgramID, "u_GlobalFogEnabled");
    m_LocGlobalFogColor   = glGetUniformLocation(m_ProgramID, "u_GlobalFogColor");
    m_LocGlobalFogDensity = glGetUniformLocation(m_ProgramID, "u_GlobalFogDensity");
    m_LocGlobalFogStart   = glGetUniformLocation(m_ProgramID, "u_GlobalFogStart");
    m_LocGlobalFogEnd     = glGetUniformLocation(m_ProgramID, "u_GlobalFogEnd");
    m_LocGlobalVignetteStrength = glGetUniformLocation(m_ProgramID, "u_GlobalVignetteStrength");
    m_LocGlobalVignetteRadius = glGetUniformLocation(m_ProgramID, "u_GlobalVignetteRadius");
    m_LocViewportSize     = glGetUniformLocation(m_ProgramID, "u_ViewportSize");

    for (int i = 0; i < MAX_LOCAL_SHADOWS; ++i)
    {
        const std::string index = std::to_string(i);
        m_LocPointShadowMaps[i] = glGetUniformLocation(
            m_ProgramID, ("u_PointShadowMap" + index).c_str());
        m_LocPointShadowOpacityMaps[i] = glGetUniformLocation(
            m_ProgramID, ("u_PointShadowOpacityMap" + index).c_str());
        m_LocPointShadowEnabled[i] = glGetUniformLocation(
            m_ProgramID, ("u_PointShadowEnabled[" + index + "]").c_str());
        m_LocPointShadowFarPlanes[i] = glGetUniformLocation(
            m_ProgramID, ("u_PointShadowFarPlanes[" + index + "]").c_str());
    }

    if (m_LocDiffuse    >= 0) glUniform1i(m_LocDiffuse,    0);
    if (m_LocShadowMap  >= 0) glUniform1i(m_LocShadowMap,  1);
    if (m_LocOpacity >= 0) glUniform1f(m_LocOpacity, 1.0f);
    if (m_LocShadowOpacityMap >= 0) glUniform1i(m_LocShadowOpacityMap, 14);
    if (m_LocShadowOpacityArray >= 0) glUniform1i(m_LocShadowOpacityArray, 14);
    for (int i = 0; i < MAX_SHADOW_CASCADES; ++i)
    {
        const int location = glGetUniformLocation(
            m_ProgramID,
            (std::string("u_ShadowCascadeMaps[") + std::to_string(i) + "]").c_str());
        if (location >= 0)
            glUniform1i(location, 1 + i);
    }
    if (m_LocShadowCascadeFarPlanes >= 0)
    {
        const float defaultFarPlanes[MAX_SHADOW_CASCADES] = { 12.0f, 35.0f, 90.0f, 220.0f };
        glUniform1fv(m_LocShadowCascadeFarPlanes, MAX_SHADOW_CASCADES, defaultFarPlanes);
    }
    if (m_LocShadowCascadeDepthRanges >= 0)
    {
        const float defaultDepthRanges[MAX_SHADOW_CASCADES] = { 40.0f, 80.0f, 160.0f, 320.0f };
        glUniform1fv(m_LocShadowCascadeDepthRanges, MAX_SHADOW_CASCADES, defaultDepthRanges);
    }
    if (m_LocShadowCascadeWorldTexelSizes >= 0)
    {
        const float defaultWorldTexelSizes[MAX_SHADOW_CASCADES * 2] = {
            0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f, 0.1f };
        glUniform2fv(m_LocShadowCascadeWorldTexelSizes, MAX_SHADOW_CASCADES,
            defaultWorldTexelSizes);
    }
    if (m_LocDirectionalSourceAngularRadius >= 0)
        glUniform1f(m_LocDirectionalSourceAngularRadius, glm::radians(0.53f * 0.5f)); // Raio angular real do Sol (disco de 0.53°)
    if (m_LocPointShadowAngularTexelSize >= 0)
        glUniform1f(m_LocPointShadowAngularTexelSize, 2.0f / 512.0f);
    if (m_LocPoissonDisk >= 0)
    {
        const float poissonDisk[64] = {
            -0.94201624f, -0.39906216f,  0.94558609f, -0.76890725f,
            -0.09418410f, -0.92938870f,  0.34495938f,  0.29387760f,
            -0.91588581f,  0.45771432f, -0.81544232f, -0.87912464f,
            -0.38277543f,  0.27676845f,  0.97484398f,  0.75648379f,
             0.44323325f, -0.97511554f,  0.53742981f, -0.47373420f,
            -0.26496911f, -0.41893023f,  0.79197514f,  0.19090188f,
            -0.24188840f,  0.99706507f, -0.81409955f,  0.91437590f,
             0.19984126f,  0.78641367f,  0.14383161f, -0.14100790f,
             0.06562752f,  0.51201965f, -0.65369089f,  0.42841609f,
             0.28787423f, -0.50281231f, -0.47663015f, -0.63115231f,
             0.65878484f,  0.34577593f, -0.78331431f, -0.28019341f,
             0.51245629f,  0.82537664f, -0.33972603f,  0.58225184f,
             0.09351212f, -0.72843215f, -0.52879551f,  0.27889439f,
             0.62773148f, -0.56768302f, -0.87927431f,  0.47123063f,
             0.37690231f,  0.92174537f, -0.12583962f, -0.62887319f,
             0.74963604f,  0.65846986f, -0.59841841f, -0.44123745f
        };
        glUniform2fv(m_LocPoissonDisk, 32, poissonDisk);
    }
    if (m_LocShadowCascadeCount >= 0)
        glUniform1i(m_LocShadowCascadeCount, MAX_SHADOW_CASCADES);
    if (m_LocUseShadows >= 0) glUniform1i(m_LocUseShadows, 1);
    if (m_LocDirectionalShadowsEnabled >= 0)
        glUniform1i(m_LocDirectionalShadowsEnabled, 1);
    if (m_LocMetallic >= 0) glUniform1f(m_LocMetallic, 0.0f);
    if (m_LocRoughness >= 0) glUniform1f(m_LocRoughness, 0.45f);
    if (m_LocSpecular >= 0) glUniform1f(m_LocSpecular, 0.5f);
    if (m_LocEmissionStrength >= 0) glUniform1f(m_LocEmissionStrength, 0.0f);
    if (m_LocGlobalEnabled >= 0) glUniform1i(m_LocGlobalEnabled, 1);
    if (m_LocGlobalBrightness >= 0) glUniform1f(m_LocGlobalBrightness, 1.0f);
    if (m_LocGlobalContrast >= 0) glUniform1f(m_LocGlobalContrast, 1.0f);
    if (m_LocGlobalSaturation >= 0) glUniform1f(m_LocGlobalSaturation, 1.0f);
    if (m_LocGlobalExposure >= 0) glUniform1f(m_LocGlobalExposure, 0.0f);
    if (m_LocGlobalTint >= 0) glUniform3f(m_LocGlobalTint, 1.0f, 1.0f, 1.0f);
    if (m_LocGlobalGamma >= 0) glUniform1f(m_LocGlobalGamma, 1.0f);
    if (m_LocGlobalFogEnabled >= 0) glUniform1i(m_LocGlobalFogEnabled, 0);
    if (m_LocGlobalFogColor >= 0) glUniform3f(m_LocGlobalFogColor, 0.55f, 0.62f, 0.70f);
    if (m_LocGlobalFogDensity >= 0) glUniform1f(m_LocGlobalFogDensity, 0.015f);
    if (m_LocGlobalFogStart >= 0) glUniform1f(m_LocGlobalFogStart, 10.0f);
    if (m_LocGlobalFogEnd >= 0) glUniform1f(m_LocGlobalFogEnd, 250.0f);
    if (m_LocGlobalVignetteStrength >= 0) glUniform1f(m_LocGlobalVignetteStrength, 0.0f);
    if (m_LocGlobalVignetteRadius >= 0) glUniform1f(m_LocGlobalVignetteRadius, 0.72f);
    if (m_LocViewportSize >= 0) glUniform2f(m_LocViewportSize, 1280.0f, 720.0f);
    m_LocToneMapping = glGetUniformLocation(m_ProgramID, "u_ToneMapping");
    m_LocTemperature = glGetUniformLocation(m_ProgramID, "u_Temperature");
    m_LocTint = glGetUniformLocation(m_ProgramID, "u_Tint");
    m_LocFilmGrainEnabled = glGetUniformLocation(m_ProgramID, "u_FilmGrainEnabled");
    m_LocFilmGrainStrength = glGetUniformLocation(m_ProgramID, "u_FilmGrainStrength");
    m_LocFilmGrainSize = glGetUniformLocation(m_ProgramID, "u_FilmGrainSize");
    m_LocFilmGrainSpeed = glGetUniformLocation(m_ProgramID, "u_FilmGrainSpeed");
    m_LocChromaticAberrationEnabled = glGetUniformLocation(m_ProgramID, "u_ChromaticAberrationEnabled");
    m_LocChromaticAberrationStrength = glGetUniformLocation(m_ProgramID, "u_ChromaticAberrationStrength");
    m_LocBloomStrength = glGetUniformLocation(m_ProgramID, "u_BloomStrength");
    m_LocSharpenStrength = glGetUniformLocation(m_ProgramID, "u_SharpenStrength");
    m_LocGlobalLightEnabledNew = glGetUniformLocation(m_ProgramID, "u_GlobalLightEnabledNew");
    m_LocGlobalIntensity = glGetUniformLocation(m_ProgramID, "u_GlobalIntensity");
    m_LocGlobalShadowStrength = glGetUniformLocation(m_ProgramID, "u_GlobalShadowStrength");
    m_LocAmbientIntensity = glGetUniformLocation(m_ProgramID, "u_AmbientIntensity");
    m_LocSkyLightIntensity = glGetUniformLocation(m_ProgramID, "u_SkyLightIntensity");
    m_LocSceneExposure = glGetUniformLocation(m_ProgramID, "u_SceneExposure");
    m_LocAmbientColorNew = glGetUniformLocation(m_ProgramID, "u_AmbientColorNew");
    m_LocAdvancedLightingEnabled = glGetUniformLocation(m_ProgramID, "u_AdvancedLightingEnabled");
    m_LocIndirectIntensity = glGetUniformLocation(m_ProgramID, "u_IndirectIntensity");
    m_LocContactShadowStrength = glGetUniformLocation(m_ProgramID, "u_ContactShadowStrength");
    m_LocContactShadowDistance = glGetUniformLocation(m_ProgramID, "u_ContactShadowDistance");
    m_LocNormalMap = glGetUniformLocation(m_ProgramID, "u_NormalMap");
    m_LocHasNormalMap = glGetUniformLocation(m_ProgramID, "u_HasNormalMap");
    m_LocNormalStrength = glGetUniformLocation(m_ProgramID, "u_NormalStrength");

    // Local Light defaults
    if (m_LocLocalLightEnabled >= 0) glUniform1i(m_LocLocalLightEnabled, 0);
    if (m_LocSunLightInfluence >= 0) glUniform1f(m_LocSunLightInfluence, 1.0f);
    if (m_LocArtificialLightInfluence >= 0) glUniform1f(m_LocArtificialLightInfluence, 1.0f);
    if (m_LocAmbientLightInfluence >= 0) glUniform1f(m_LocAmbientLightInfluence, 1.0f);
    if (m_LocReceiveShadows >= 0) glUniform1i(m_LocReceiveShadows, 1);
    if (m_LocShadowStrength >= 0) glUniform1f(m_LocShadowStrength, 1.0f);
    if (m_LocShadowBias >= 0) glUniform1f(m_LocShadowBias, 0.005f);
    if (m_LocEnableReflections >= 0) glUniform1i(m_LocEnableReflections, 0);
    if (m_LocReflectionStrength >= 0) glUniform1f(m_LocReflectionStrength, 0.5f);
    if (m_LocEnableAO >= 0) glUniform1i(m_LocEnableAO, 1);
    if (m_LocAOStrength >= 0) glUniform1f(m_LocAOStrength, 1.0f);

    m_LocEmissionMap = glGetUniformLocation(m_ProgramID, "u_EmissionMap");
    m_LocHasEmissionMap = glGetUniformLocation(m_ProgramID, "u_HasEmissionMap");
    m_LocUVMode = glGetUniformLocation(m_ProgramID, "u_UVMode");
    m_LocUVWorldScale = glGetUniformLocation(m_ProgramID, "u_UVWorldScale");
    m_LocObjectScale = glGetUniformLocation(m_ProgramID, "u_ObjectScale");
    m_LocUVAtlasGrid = glGetUniformLocation(m_ProgramID, "u_UVAtlasGrid");
    m_LocCanvasBgColor = glGetUniformLocation(m_ProgramID, "u_CanvasBgColor");
    m_LocUVExtraParams = glGetUniformLocation(m_ProgramID, "u_UVExtraParams");

    // Mirror reflection
    m_LocMirrorEnabled   = glGetUniformLocation(m_ProgramID, "u_MirrorEnabled");
    m_LocMirrorTexture   = glGetUniformLocation(m_ProgramID, "u_MirrorTexture");
    m_LocMirrorIntensity = glGetUniformLocation(m_ProgramID, "u_MirrorIntensity");
    m_LocMirrorBlur      = glGetUniformLocation(m_ProgramID, "u_MirrorBlur");
    m_LocMirrorMode      = glGetUniformLocation(m_ProgramID, "u_MirrorMode");
    m_LocMirrorViewProjection = glGetUniformLocation(m_ProgramID, "u_MirrorViewProjection");
    m_LocMirrorCubeTexture = glGetUniformLocation(m_ProgramID, "u_MirrorCubeTexture");
    m_LocMirrorCubeEnabled = glGetUniformLocation(m_ProgramID, "u_MirrorCubeEnabled");
    m_LocReflectionClipEnabled = glGetUniformLocation(m_ProgramID, "u_ReflectionClipEnabled");
    m_LocReflectionClipPlane = glGetUniformLocation(m_ProgramID, "u_ReflectionClipPlane");
    m_LocReflectionDoubleSided = glGetUniformLocation(m_ProgramID, "u_ReflectionDoubleSided");
    // IBL (image-based lighting)
    m_LocIBLActive        = glGetUniformLocation(m_ProgramID, "u_IBLActive");
    m_LocEnvIrradiance    = glGetUniformLocation(m_ProgramID, "u_EnvIrradiance");
    m_LocEnvSpecular      = glGetUniformLocation(m_ProgramID, "u_EnvSpecular");
    if (m_LocIBLActive >= 0) glUniform1i(m_LocIBLActive, 0);
    if (m_LocMirrorMode >= 0) glUniform1i(m_LocMirrorMode, 0);
    if (m_LocToneMapping >= 0) glUniform1i(m_LocToneMapping, 2);
    if (m_LocTemperature >= 0) glUniform1f(m_LocTemperature, 0.0f);
    if (m_LocTint >= 0) glUniform1f(m_LocTint, 0.0f);
    if (m_LocFilmGrainEnabled >= 0) glUniform1i(m_LocFilmGrainEnabled, 0);
    if (m_LocFilmGrainStrength >= 0) glUniform1f(m_LocFilmGrainStrength, 0.0f);
    if (m_LocFilmGrainSize >= 0) glUniform1f(m_LocFilmGrainSize, 1.0f);
    if (m_LocFilmGrainSpeed >= 0) glUniform1f(m_LocFilmGrainSpeed, 1.0f);
    if (m_LocChromaticAberrationEnabled >= 0) glUniform1i(m_LocChromaticAberrationEnabled, 0);
    if (m_LocChromaticAberrationStrength >= 0) glUniform1f(m_LocChromaticAberrationStrength, 0.0f);
    if (m_LocBloomStrength >= 0) glUniform1f(m_LocBloomStrength, 0.0f);
    if (m_LocSharpenStrength >= 0) glUniform1f(m_LocSharpenStrength, 0.0f);
    if (m_LocGlobalLightEnabledNew >= 0) glUniform1i(m_LocGlobalLightEnabledNew, 1);
    if (m_LocGlobalIntensity >= 0) glUniform1f(m_LocGlobalIntensity, 1.0f);
    if (m_LocAmbientIntensity >= 0) glUniform1f(m_LocAmbientIntensity, 1.0f);
    if (m_LocSkyLightIntensity >= 0) glUniform1f(m_LocSkyLightIntensity, 1.0f);
    if (m_LocSceneExposure >= 0) glUniform1f(m_LocSceneExposure, 0.0f);
    if (m_LocAmbientColorNew >= 0) glUniform3f(m_LocAmbientColorNew, 1.0f, 1.0f, 1.0f);
    if (m_LocAdvancedLightingEnabled >= 0) glUniform1i(m_LocAdvancedLightingEnabled, 0);
    if (m_LocIndirectIntensity >= 0) glUniform1f(m_LocIndirectIntensity, 0.35f);
    if (m_LocContactShadowStrength >= 0) glUniform1f(m_LocContactShadowStrength, 0.35f);
    if (m_LocContactShadowDistance >= 0) glUniform1f(m_LocContactShadowDistance, 0.75f);
    if (m_LocNormalMap >= 0) glUniform1i(m_LocNormalMap, 15);
    if (m_LocEmissionMap >= 0) glUniform1i(m_LocEmissionMap, 16);
    if (m_LocHasNormalMap >= 0) glUniform1i(m_LocHasNormalMap, 0);
    if (m_LocHasEmissionMap >= 0) glUniform1i(m_LocHasEmissionMap, 0);
    if (m_LocNormalStrength >= 0) glUniform1f(m_LocNormalStrength, 1.0f);
    if (m_LocUVMode >= 0) glUniform1i(m_LocUVMode, 0);
    if (m_LocUVWorldScale >= 0) glUniform1f(m_LocUVWorldScale, 1.0f);
    if (m_LocObjectScale >= 0) glUniform3f(m_LocObjectScale, 1.0f, 1.0f, 1.0f);
    if (m_LocUVAtlasGrid >= 0) glUniform2f(m_LocUVAtlasGrid, 1.0f, 1.0f);
    if (m_LocCanvasBgColor >= 0) glUniform4f(m_LocCanvasBgColor, 1.0f, 1.0f, 1.0f, 1.0f);
    for (int i = 0; i < MAX_LOCAL_SHADOWS; ++i)
    {
        // Units 1..4 are reserved for the four cascades do sol. As sombras
        // locais ficam depois delas para que os samplers nunca se sobreponham.
        if (m_LocPointShadowMaps[i] >= 0) glUniform1i(m_LocPointShadowMaps[i], 5 + i);
        if (m_LocPointShadowOpacityMaps[i] >= 0) glUniform1i(m_LocPointShadowOpacityMaps[i], 10 + i);
        if (m_LocPointShadowEnabled[i] >= 0) glUniform1i(m_LocPointShadowEnabled[i], 0);
        if (m_LocPointShadowFarPlanes[i] >= 0) glUniform1f(m_LocPointShadowFarPlanes[i], 10.0f);
    }

    m_LocLightDirection  = glGetUniformLocation(m_ProgramID, "u_LightDirection");
    m_LocLightColor      = glGetUniformLocation(m_ProgramID, "u_LightColor");
    m_LocLightIntensity  = glGetUniformLocation(m_ProgramID, "u_LightIntensity");
    m_LocShadowIntensity = glGetUniformLocation(m_ProgramID, "u_ShadowIntensity");
    m_LocAmbientLight    = glGetUniformLocation(m_ProgramID, "u_AmbientLight");

    if (m_LocLightIntensity  >= 0) glUniform1f(m_LocLightIntensity,  1.0f);
    if (m_LocShadowIntensity >= 0) glUniform1f(m_LocShadowIntensity, 0.5f);
    if (m_LocAmbientLight    >= 0) glUniform1f(m_LocAmbientLight,    0.4f);

    // Point light uniforms
    m_LocPointLightCount = glGetUniformLocation(m_ProgramID, "u_PointLightCount");
    if (m_LocPointLightCount >= 0) glUniform1i(m_LocPointLightCount, 0);
    for (int i = 0; i < MAX_POINT_LIGHTS; ++i)
    {
        auto fmt = [&](const char* field) {
            return std::string("u_PointLights[") + std::to_string(i) + "]." + field;
        };
        m_LocPointLights[i].pos       = glGetUniformLocation(m_ProgramID, fmt("Position").c_str());
        m_LocPointLights[i].color     = glGetUniformLocation(m_ProgramID, fmt("Color").c_str());
        m_LocPointLights[i].intensity = glGetUniformLocation(m_ProgramID, fmt("Intensity").c_str());
        m_LocPointLights[i].radius    = glGetUniformLocation(m_ProgramID, fmt("Radius").c_str());
        m_LocPointLights[i].sourceRadius = glGetUniformLocation(m_ProgramID, fmt("SourceRadius").c_str());
        m_LocPointLights[i].shadowSoftness = glGetUniformLocation(m_ProgramID, fmt("ShadowSoftness").c_str());
        m_LocPointLights[i].shadowStrength = glGetUniformLocation(m_ProgramID, fmt("ShadowStrength").c_str());
        m_LocPointLights[i].distanceSoftening = glGetUniformLocation(m_ProgramID, fmt("DistanceSoftening").c_str());
        m_LocPointLights[i].indirectContribution = glGetUniformLocation(m_ProgramID, fmt("IndirectContribution").c_str());
        m_LocPointLights[i].shadowIndex = glGetUniformLocation(m_ProgramID, fmt("ShadowIndex").c_str());
    }

    // Spot light uniforms
    m_LocSpotLightCount = glGetUniformLocation(m_ProgramID, "u_SpotLightCount");
    if (m_LocSpotLightCount >= 0) glUniform1i(m_LocSpotLightCount, 0);
    for (int i = 0; i < MAX_SPOT_LIGHTS; ++i)
    {
        auto fmt = [&](const char* field) {
            return std::string("u_SpotLights[") + std::to_string(i) + "]." + field;
        };
        m_LocSpotLights[i].pos       = glGetUniformLocation(m_ProgramID, fmt("Position").c_str());
        m_LocSpotLights[i].dir       = glGetUniformLocation(m_ProgramID, fmt("Direction").c_str());
        m_LocSpotLights[i].color     = glGetUniformLocation(m_ProgramID, fmt("Color").c_str());
        m_LocSpotLights[i].intensity = glGetUniformLocation(m_ProgramID, fmt("Intensity").c_str());
        m_LocSpotLights[i].range     = glGetUniformLocation(m_ProgramID, fmt("Range").c_str());
        m_LocSpotLights[i].innerCos  = glGetUniformLocation(m_ProgramID, fmt("InnerCos").c_str());
        m_LocSpotLights[i].outerCos  = glGetUniformLocation(m_ProgramID, fmt("OuterCos").c_str());
        m_LocSpotLights[i].sourceRadius = glGetUniformLocation(m_ProgramID, fmt("SourceRadius").c_str());
        m_LocSpotLights[i].shadowSoftness = glGetUniformLocation(m_ProgramID, fmt("ShadowSoftness").c_str());
        m_LocSpotLights[i].shadowStrength = glGetUniformLocation(m_ProgramID, fmt("ShadowStrength").c_str());
        m_LocSpotLights[i].distanceSoftening = glGetUniformLocation(m_ProgramID, fmt("DistanceSoftening").c_str());
        m_LocSpotLights[i].indirectContribution = glGetUniformLocation(m_ProgramID, fmt("IndirectContribution").c_str());
        m_LocSpotLights[i].shadowIndex = glGetUniformLocation(m_ProgramID, fmt("ShadowIndex").c_str());
    }

    // O programa acabou de ser (re)criado, então os uniformes voltaram ao
    // valor padrão; invalida os caches de luz para forçar o reenvio completo
    // no próximo quadro.
    for (int i = 0; i < MAX_POINT_LIGHTS; ++i)
        m_CachedPointLightUniforms[i] = PointLightUniformCache{};
    for (int i = 0; i < MAX_SPOT_LIGHTS; ++i)
        m_CachedSpotLightUniforms[i] = SpotLightUniformCache{};
    m_CachedPointLightCount = 0;
    m_CachedSpotLightCount = 0;

    CreateShadowShader();
    CreatePointShadowShader();

    ++s_ShaderCount;

    return shaderReady;
}

bool Shader::CreateShadowShader()
{
    const char* depthVertexSource =
        "#version 330 core\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 5) in vec4 aInstanceModel0;\n"
        "layout(location = 6) in vec4 aInstanceModel1;\n"
        "layout(location = 7) in vec4 aInstanceModel2;\n"
        "layout(location = 8) in vec4 aInstanceModel3;\n"
        "uniform mat4 u_LightSpaceMatrix;\n"
        "uniform mat4 u_Model;\n"
        "uniform int u_Instanced;\n"
        "void main()\n"
        "{\n"
        "    mat4 instanceModel = mat4(aInstanceModel0, aInstanceModel1, aInstanceModel2, aInstanceModel3);\n"
        "    mat4 modelMatrix = (u_Instanced != 0) ? instanceModel : u_Model;\n"
        "    gl_Position = u_LightSpaceMatrix * modelMatrix * vec4(aPos, 1.0);\n"
        "}\n";

    const char* depthFragmentSource =
        "#version 330 core\n"
        "uniform float u_Opacity;\n"
        "layout(location = 0) out float FragOpacity;\n"
        "void main()\n"
        "{\n"
        "    FragOpacity = clamp(u_Opacity, 0.0, 1.0);\n"
        "}\n";

    unsigned int vShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vShader, 1, &depthVertexSource, nullptr);
    glCompileShader(vShader);
    const bool vertexCompiled = CheckShaderStage(vShader, "vertex de sombra direcional");

    unsigned int fShader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fShader, 1, &depthFragmentSource, nullptr);
    glCompileShader(fShader);
    const bool fragmentCompiled = CheckShaderStage(fShader, "fragment de sombra direcional");

    m_ShadowProgramID = glCreateProgram();
    glAttachShader(m_ShadowProgramID, vShader);
    glAttachShader(m_ShadowProgramID, fShader);
    glLinkProgram(m_ShadowProgramID);
    const bool programLinked = CheckShaderProgram(m_ShadowProgramID, "programa de sombra direcional");

    glDeleteShader(vShader);
    glDeleteShader(fShader);

    if (!vertexCompiled || !fragmentCompiled || !programLinked)
    {
        glDeleteProgram(m_ShadowProgramID);
        m_ShadowProgramID = 0;
        return false;
    }

    glUseProgram(m_ShadowProgramID);
    m_LocShadowModel      = glGetUniformLocation(m_ShadowProgramID, "u_Model");
    m_LocShadowInstanced  = glGetUniformLocation(m_ShadowProgramID, "u_Instanced");
    m_LocShadowLightSpace = glGetUniformLocation(m_ShadowProgramID, "u_LightSpaceMatrix");
    m_LocShadowOpacity    = glGetUniformLocation(m_ShadowProgramID, "u_Opacity");

    return true;
}

bool Shader::CreatePointShadowShader()
{
    const char* vertexShaderSource =
        "#version 330 core\n"
        "layout(location = 0) in vec3 aPos;\n"
        "uniform mat4 u_LightSpaceMatrix;\n"
        "uniform mat4 u_Model;\n"
        "out vec3 WorldPos;\n"
        "void main()\n"
        "{\n"
        "    vec4 worldPosition = u_Model * vec4(aPos, 1.0);\n"
        "    WorldPos = worldPosition.xyz;\n"
        "    gl_Position = u_LightSpaceMatrix * worldPosition;\n"
        "}\n";

    const char* fragmentBody =
        "in vec3 WorldPos;\n"
        "uniform vec3 u_LightPosition;\n"
        "uniform float u_FarPlane;\n"
        "uniform float u_Opacity;\n"
        "layout(location = 0) out float FragOpacity;\n"
        "void main()\n"
        "{\n"
        "    gl_FragDepth = length(WorldPos - u_LightPosition) / max(u_FarPlane, 0.001);\n"
        "    FragOpacity = clamp(u_Opacity, 0.0, 1.0);\n"
        "}\n";

    unsigned int vertexShader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertexShader, 1, &vertexShaderSource, nullptr);
    glCompileShader(vertexShader);
    const bool vertexCompiled = CheckShaderStage(vertexShader, "vertex de sombra local");

    // A sombra local grava gl_FragDepth com a distancia radial do fragmento.
    // Testes de fragmento antecipados (layout(early_fragment_tests)) sao
    // incompativeis com essa escrita: o teste aconteceria com a profundidade
    // projetada, ignorando o gl_FragDepth, e o mapa ficaria com valores que
    // nao batem com a distancia radial usada na amostragem. Isso fazia a
    // sombra da luz artificial desaparecer, por isso o shader e compilado
    // sem testes antecipados.
    auto linkPointProgram = [&](bool reportErrors) -> bool
    {
        std::string fragmentSource = "#version 330 core\n";
        fragmentSource += fragmentBody;
        const char* fragmentShaderSource = fragmentSource.c_str();

        unsigned int fragmentShader = glCreateShader(GL_FRAGMENT_SHADER);
        glShaderSource(fragmentShader, 1, &fragmentShaderSource, nullptr);
        glCompileShader(fragmentShader);
        GLint fragmentCompiled = GL_FALSE;
        glGetShaderiv(fragmentShader, GL_COMPILE_STATUS, &fragmentCompiled);
        if (fragmentCompiled != GL_TRUE)
        {
            if (reportErrors)
                CheckShaderStage(fragmentShader, "fragment de sombra local");
            glDeleteShader(fragmentShader);
            return false;
        }

        const unsigned int program = glCreateProgram();
        glAttachShader(program, vertexShader);
        glAttachShader(program, fragmentShader);
        glLinkProgram(program);
        glDeleteShader(fragmentShader);
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE)
        {
            if (reportErrors)
                CheckShaderProgram(program, "programa de sombra local");
            glDeleteProgram(program);
            return false;
        }

        if (m_PointShadowProgramID != 0)
            glDeleteProgram(m_PointShadowProgramID);
        m_PointShadowProgramID = program;
        m_PointShadowEarlyTests = false;
        return true;
    };

    const bool programLinked = vertexCompiled && linkPointProgram(true);
    glDeleteShader(vertexShader);

    if (!programLinked || m_PointShadowProgramID == 0)
    {
        if (m_PointShadowProgramID != 0)
            glDeleteProgram(m_PointShadowProgramID);
        m_PointShadowProgramID = 0;
        m_PointShadowEarlyTests = false;
        return false;
    }

    glUseProgram(m_PointShadowProgramID);
    m_LocPointShadowModel = glGetUniformLocation(m_PointShadowProgramID, "u_Model");
    m_LocPointShadowLightSpace = glGetUniformLocation(m_PointShadowProgramID, "u_LightSpaceMatrix");
    m_LocPointShadowLightPosition = glGetUniformLocation(m_PointShadowProgramID, "u_LightPosition");
    m_LocPointShadowFarPlane = glGetUniformLocation(m_PointShadowProgramID, "u_FarPlane");
    m_LocPointShadowOpacity = glGetUniformLocation(m_PointShadowProgramID, "u_Opacity");

    return true;
}

void Shader::UseShadowShader()
{
    if (m_ShadowProgramID != 0)
        glUseProgram(m_ShadowProgramID);
}

void Shader::SetShadowModelMatrix(const glm::mat4& model)
{
    if (m_LocShadowModel >= 0 && std::memcmp(&m_CachedShadowModel, &model, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocShadowModel, 1, GL_FALSE, &model[0][0]);
        m_CachedShadowModel = model;
    }
}

void Shader::SetShadowInstanced(bool instanced)
{
    if (m_LocShadowInstanced >= 0 && m_CachedShadowInstanced != instanced)
    {
        glUniform1i(m_LocShadowInstanced, instanced ? 1 : 0);
        m_CachedShadowInstanced = instanced;
    }
}

void Shader::SetShadowOpacity(float opacity)
{
    const float clamped = std::clamp(opacity, 0.0f, 1.0f);
    if (m_LocShadowOpacity >= 0 && m_CachedShadowOpacity != clamped)
    {
        glUniform1f(m_LocShadowOpacity, clamped);
        m_CachedShadowOpacity = clamped;
    }
}

void Shader::SetShadowLightSpaceMatrix(const glm::mat4& matrix)
{
    if (m_LocShadowLightSpace >= 0 && std::memcmp(&m_CachedShadowLightSpace, &matrix, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocShadowLightSpace, 1, GL_FALSE, &matrix[0][0]);
        m_CachedShadowLightSpace = matrix;
    }
}

unsigned int Shader::GetShadowProgramID() const
{
    return m_ShadowProgramID;
}

Shader::~Shader()
{
    if (m_ProgramID != 0)
    {
        glDeleteProgram(m_ProgramID);
        --s_ShaderCount;
        m_ProgramID = 0;
    }

    if (m_ShadowProgramID != 0)
    {
        glDeleteProgram(m_ShadowProgramID);
        m_ShadowProgramID = 0;
    }

    if (m_PointShadowProgramID != 0)
    {
        glDeleteProgram(m_PointShadowProgramID);
        m_PointShadowProgramID = 0;
    }
}

void Shader::Use()
{
    glUseProgram(m_ProgramID);
}

void Shader::SetOffset(float x, float y, float z)
{
    int location = glGetUniformLocation(m_ProgramID, "u_Offset");
    glUniform3f(location, x, y, z);
}

void Shader::SetModelMatrix(const glm::mat4& model)
{
    if (m_LocModel >= 0 && std::memcmp(&m_CachedModel, &model, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocModel, 1, GL_FALSE, &model[0][0]);
        m_CachedModel = model;
    }
}

void Shader::SetInstanced(bool instanced)
{
    if (m_LocInstanced >= 0 && m_CachedInstanced != instanced)
    {
        glUniform1i(m_LocInstanced, instanced ? 1 : 0);
        m_CachedInstanced = instanced;
    }
}

void Shader::SetSkinMatrices(const std::vector<glm::mat4>& matrices)
{
    if (m_ProgramID == 0)
        return;

    const int count = std::clamp(static_cast<int>(matrices.size()), 0, MAX_SKIN_JOINTS);
    if (m_LocSkinningEnabled >= 0)
        glUniform1i(m_LocSkinningEnabled, count > 0 ? 1 : 0);
    if (count > 0 && m_LocSkinMatrices >= 0)
        glUniformMatrix4fv(m_LocSkinMatrices, count, GL_FALSE, glm::value_ptr(matrices.front()));
}

void Shader::SetViewMatrix(const glm::mat4& view)
{
    if (m_LocView >= 0 && std::memcmp(&m_CachedView, &view, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocView, 1, GL_FALSE, &view[0][0]);
        m_CachedView = view;
    }
}

void Shader::SetProjectionMatrix(const glm::mat4& projection)
{
    if (m_LocProjection >= 0 && std::memcmp(&m_CachedProjection, &projection, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocProjection, 1, GL_FALSE, &projection[0][0]);
        m_CachedProjection = projection;
    }
}

void Shader::SetLightSpaceMatrix(const glm::mat4& matrix)
{
    if (m_LocLightSpaceMatrix >= 0 && std::memcmp(&m_CachedLightSpace, &matrix, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocLightSpaceMatrix, 1, GL_FALSE, &matrix[0][0]);
        m_CachedLightSpace = matrix;
    }
}

void Shader::SetShadowCascadeMatrix(int cascade, const glm::mat4& matrix)
{
    if (cascade < 0 || cascade >= MAX_SHADOW_CASCADES)
        return;
    if (m_LocShadowCascadeMatrices[cascade] >= 0 &&
        std::memcmp(&m_CachedShadowCascadeMatrices[cascade], &matrix, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(
            m_LocShadowCascadeMatrices[cascade], 1, GL_FALSE, &matrix[0][0]);
        m_CachedShadowCascadeMatrices[cascade] = matrix;
    }
}

void Shader::SetShadowOpacityArray(int textureUnit)
{
    if (m_LocShadowOpacityArray >= 0)
        glUniform1i(m_LocShadowOpacityArray, textureUnit);
}

void Shader::SetShadowCascadeFarPlanes(const float* farPlanes, int count)
{
    if (!farPlanes || m_LocShadowCascadeFarPlanes < 0)
        return;
    const int clampedCount = std::clamp(count, 1, MAX_SHADOW_CASCADES);
    bool changed = false;
    for (int i = 0; i < clampedCount; ++i)
    {
        if (m_CachedCascadeFarPlanes[i] != farPlanes[i])
        {
            changed = true;
            break;
        }
    }
    if (changed)
    {
        glUniform1fv(m_LocShadowCascadeFarPlanes, clampedCount, farPlanes);
        for (int i = 0; i < clampedCount; ++i)
            m_CachedCascadeFarPlanes[i] = farPlanes[i];
    }
    if (m_LocShadowCascadeCount >= 0)
        glUniform1i(m_LocShadowCascadeCount, clampedCount);
}

void Shader::SetShadowCascadeDepthRanges(const float* depthRanges, int count)
{
    if (!depthRanges || m_LocShadowCascadeDepthRanges < 0)
        return;
    const int clampedCount = std::clamp(count, 1, MAX_SHADOW_CASCADES);
    bool changed = false;
    for (int i = 0; i < clampedCount; ++i)
    {
        if (m_CachedCascadeDepthRanges[i] != depthRanges[i])
        {
            changed = true;
            break;
        }
    }
    if (changed)
    {
        glUniform1fv(m_LocShadowCascadeDepthRanges, clampedCount, depthRanges);
        for (int i = 0; i < clampedCount; ++i)
            m_CachedCascadeDepthRanges[i] = depthRanges[i];
    }
}

void Shader::SetShadowCascadeWorldTexelSizes(const glm::vec2* sizes, int count)
{
    if (!sizes || m_LocShadowCascadeWorldTexelSizes < 0)
        return;
    const int clampedCount = std::clamp(count, 1, MAX_SHADOW_CASCADES);
    bool changed = false;
    for (int i = 0; i < clampedCount; ++i)
    {
        if (std::memcmp(&m_CachedCascadeWorldTexelSizes[i], &sizes[i], sizeof(glm::vec2)) != 0)
        {
            changed = true;
            break;
        }
    }
    if (changed)
    {
        glUniform2fv(m_LocShadowCascadeWorldTexelSizes, clampedCount, &sizes[0].x);
        for (int i = 0; i < clampedCount; ++i)
            m_CachedCascadeWorldTexelSizes[i] = sizes[i];
    }
}

void Shader::SetDirectionalSourceAngularRadius(float radians)
{
    const float clamped = std::clamp(radians, glm::radians(0.005f), glm::radians(2.5f));
    if (m_LocDirectionalSourceAngularRadius >= 0 && m_CachedDirectionalSourceAngularRadius != clamped)
    {
        glUniform1f(m_LocDirectionalSourceAngularRadius, clamped);
        m_CachedDirectionalSourceAngularRadius = clamped;
    }
}

void Shader::SetPointShadowAngularTexelSize(float angularTexelSize)
{
    const float clamped = std::clamp(angularTexelSize, 0.0001f, 0.1f);
    if (m_LocPointShadowAngularTexelSize >= 0 && m_CachedPointShadowAngularTexelSize != clamped)
    {
        glUniform1f(m_LocPointShadowAngularTexelSize, clamped);
        m_CachedPointShadowAngularTexelSize = clamped;
    }
}

void Shader::SetUseShadows(bool use)
{
    if (m_LocUseShadows >= 0 && m_CachedUseShadows != use)
    {
        glUniform1i(m_LocUseShadows, use ? 1 : 0);
        m_CachedUseShadows = use;
    }
}

void Shader::SetDirectionalShadowsEnabled(bool enabled)
{
    if (m_LocDirectionalShadowsEnabled >= 0 && m_CachedDirShadowsEnabled != enabled)
    {
        glUniform1i(m_LocDirectionalShadowsEnabled, enabled ? 1 : 0);
        m_CachedDirShadowsEnabled = enabled;
    }
}

void Shader::SetDirectionalShadowDistanceSoftening(bool enabled)
{
    if (m_LocDirectionalShadowDistanceSoftening >= 0 && m_CachedDirShadowDistSoftening != enabled)
    {
        glUniform1i(m_LocDirectionalShadowDistanceSoftening, enabled ? 1 : 0);
        m_CachedDirShadowDistSoftening = enabled;
    }
}

void Shader::SetDirectionalShadowSubTexelFilter(bool enabled)
{
    if (m_LocDirectionalShadowSubTexelFilter >= 0 && m_CachedDirShadowSubTexelFilter != enabled)
    {
        glUniform1i(m_LocDirectionalShadowSubTexelFilter, enabled ? 1 : 0);
        m_CachedDirShadowSubTexelFilter = enabled;
    }
}

void Shader::SetGlobalShadowStrength(float strength)
{
    if (m_LocGlobalShadowStrength >= 0 && m_CachedGlobalShadowStrength != strength)
    {
        glUniform1f(m_LocGlobalShadowStrength, strength);
        m_CachedGlobalShadowStrength = strength;
    }
}

void Shader::SetCameraPosition(float x, float y, float z)
{
    if (m_LocCameraPosition >= 0 &&
        (m_CachedCameraPos.x != x || m_CachedCameraPos.y != y || m_CachedCameraPos.z != z))
    {
        glUniform3f(m_LocCameraPosition, x, y, z);
        m_CachedCameraPos = glm::vec3(x, y, z);
    }
}

void Shader::SetColor(float r, float g, float b)
{
    if (m_LocColor >= 0 &&
        (m_CachedColor.r != r || m_CachedColor.g != g || m_CachedColor.b != b))
    {
        glUniform3f(m_LocColor, r, g, b);
        m_CachedColor = glm::vec3(r, g, b);
    }
}

void Shader::SetOpacity(float opacity)
{
    const float clamped = std::clamp(opacity, 0.0f, 1.0f);
    if (m_LocOpacity >= 0 && m_CachedOpacity != clamped)
    {
        glUniform1f(m_LocOpacity, clamped);
        m_CachedOpacity = clamped;
    }
}

unsigned int Shader::GetProgramID() const
{
    return m_ProgramID;
}

void Shader::SetAmbientLight(float r, float g, float b)
{
    int location = glGetUniformLocation(m_ProgramID, "u_AmbientLight");
    if (location >= 0 &&
        (m_CachedAmbientLightRGB.r != r || m_CachedAmbientLightRGB.g != g || m_CachedAmbientLightRGB.b != b))
    {
        glUniform3f(location, r, g, b);
        m_CachedAmbientLightRGB = glm::vec3(r, g, b);
    }
}

void Shader::SetLightDirection(float x, float y, float z)
{
    if (m_LocLightDirection >= 0 &&
        (m_CachedLightDirection.x != x || m_CachedLightDirection.y != y || m_CachedLightDirection.z != z))
    {
        glUniform3f(m_LocLightDirection, x, y, z);
        m_CachedLightDirection = glm::vec3(x, y, z);
    }
}

void Shader::SetLightColor(float r, float g, float b)
{
    if (m_LocLightColor >= 0 &&
        (m_CachedLightColor.r != r || m_CachedLightColor.g != g || m_CachedLightColor.b != b))
    {
        glUniform3f(m_LocLightColor, r, g, b);
        m_CachedLightColor = glm::vec3(r, g, b);
    }
}

void Shader::SetLightIntensity(float intensity)
{
    if (m_LocLightIntensity >= 0 && m_CachedLightIntensity != intensity)
    {
        glUniform1f(m_LocLightIntensity, intensity);
        m_CachedLightIntensity = intensity;
    }
}

void Shader::SetShadowIntensity(float intensity)
{
    if (m_LocShadowIntensity >= 0 && m_CachedShadowIntensity != intensity)
    {
        glUniform1f(m_LocShadowIntensity, intensity);
        m_CachedShadowIntensity = intensity;
    }
}

void Shader::SetAmbientLight(float intensity)
{
    if (m_LocAmbientLight >= 0 && m_CachedAmbientLightIntensity != intensity)
    {
        glUniform1f(m_LocAmbientLight, intensity);
        m_CachedAmbientLightIntensity = intensity;
    }
}

void Shader::SetGlobalLightFilter(
    bool enabled,
    float brightness,
    float contrast,
    float saturation,
    float exposure,
    float tintR,
    float tintG,
    float tintB)
{
    if (m_LocGlobalEnabled >= 0) glUniform1i(m_LocGlobalEnabled, enabled ? 1 : 0);
    if (m_LocGlobalBrightness >= 0) glUniform1f(m_LocGlobalBrightness, brightness);
    if (m_LocGlobalContrast >= 0) glUniform1f(m_LocGlobalContrast, contrast);
    if (m_LocGlobalSaturation >= 0) glUniform1f(m_LocGlobalSaturation, saturation);
    if (m_LocGlobalExposure >= 0) glUniform1f(m_LocGlobalExposure, exposure);
    if (m_LocGlobalTint >= 0) glUniform3f(m_LocGlobalTint, tintR, tintG, tintB);
}

void Shader::SetGlobalLightAtmosphere(
    bool fogEnabled,
    float fogR,
    float fogG,
    float fogB,
    float fogDensity,
    float fogStart,
    float fogEnd,
    float vignetteStrength,
    float vignetteRadius,
    float gamma,
    float viewportWidth,
    float viewportHeight)
{
    if (m_LocGlobalFogEnabled >= 0) glUniform1i(m_LocGlobalFogEnabled, fogEnabled ? 1 : 0);
    if (m_LocGlobalFogColor >= 0) glUniform3f(m_LocGlobalFogColor, fogR, fogG, fogB);
    if (m_LocGlobalFogDensity >= 0) glUniform1f(m_LocGlobalFogDensity, fogDensity);
    if (m_LocGlobalFogStart >= 0) glUniform1f(m_LocGlobalFogStart, fogStart);
    if (m_LocGlobalFogEnd >= 0) glUniform1f(m_LocGlobalFogEnd, fogEnd);
    if (m_LocGlobalVignetteStrength >= 0) glUniform1f(m_LocGlobalVignetteStrength, vignetteStrength);
    if (m_LocGlobalVignetteRadius >= 0) glUniform1f(m_LocGlobalVignetteRadius, vignetteRadius);
    if (m_LocGlobalGamma >= 0) glUniform1f(m_LocGlobalGamma, gamma);
    if (m_LocViewportSize >= 0) glUniform2f(m_LocViewportSize, viewportWidth, viewportHeight);
}

void Shader::SetPostProcessing(
    int toneMapping, float temperature, float tint,
    bool filmGrainEnabled, float filmGrainStrength, float filmGrainSize, float filmGrainSpeed,
    bool chromaticAberrationEnabled, float chromaticAberrationStrength,
    float bloomStrength, float sharpenStrength)
{
    if (m_LocToneMapping >= 0) glUniform1i(m_LocToneMapping, toneMapping);
    if (m_LocTemperature >= 0) glUniform1f(m_LocTemperature, temperature);
    if (m_LocTint >= 0) glUniform1f(m_LocTint, tint);
    if (m_LocFilmGrainEnabled >= 0) glUniform1i(m_LocFilmGrainEnabled, filmGrainEnabled ? 1 : 0);
    if (m_LocFilmGrainStrength >= 0) glUniform1f(m_LocFilmGrainStrength, filmGrainStrength);
    if (m_LocFilmGrainSize >= 0) glUniform1f(m_LocFilmGrainSize, filmGrainSize);
    if (m_LocFilmGrainSpeed >= 0) glUniform1f(m_LocFilmGrainSpeed, filmGrainSpeed);
    if (m_LocChromaticAberrationEnabled >= 0) glUniform1i(m_LocChromaticAberrationEnabled, chromaticAberrationEnabled ? 1 : 0);
    if (m_LocChromaticAberrationStrength >= 0) glUniform1f(m_LocChromaticAberrationStrength, chromaticAberrationStrength);
    if (m_LocBloomStrength >= 0) glUniform1f(m_LocBloomStrength, bloomStrength);
    if (m_LocSharpenStrength >= 0) glUniform1f(m_LocSharpenStrength, sharpenStrength);
}

void Shader::SetGlobalLightingParams(
    bool enabled,
    float globalIntensity,
    float ambientIntensity,
    float skyLightIntensity,
    float sceneExposure,
    const glm::vec3& ambientColor,
    bool advancedLightingEnabled,
    float indirectIntensity,
    float contactShadowStrength,
    float contactShadowDistance)
{
    Use();
    if (m_LocGlobalLightEnabledNew >= 0 && m_CachedGlobalLightEnabled != enabled)
    {
        glUniform1i(m_LocGlobalLightEnabledNew, enabled ? 1 : 0);
        m_CachedGlobalLightEnabled = enabled;
    }
    if (m_LocGlobalIntensity >= 0 && m_CachedGlobalIntensity != globalIntensity)
    {
        glUniform1f(m_LocGlobalIntensity, globalIntensity);
        m_CachedGlobalIntensity = globalIntensity;
    }
    if (m_LocAmbientIntensity >= 0 && m_CachedAmbientIntensity != ambientIntensity)
    {
        glUniform1f(m_LocAmbientIntensity, ambientIntensity);
        m_CachedAmbientIntensity = ambientIntensity;
    }
    if (m_LocSkyLightIntensity >= 0 && m_CachedSkyLightIntensity != skyLightIntensity)
    {
        glUniform1f(m_LocSkyLightIntensity, skyLightIntensity);
        m_CachedSkyLightIntensity = skyLightIntensity;
    }
    if (m_LocSceneExposure >= 0 && m_CachedSceneExposure != sceneExposure)
    {
        glUniform1f(m_LocSceneExposure, sceneExposure);
        m_CachedSceneExposure = sceneExposure;
    }
    if (m_LocAmbientColorNew >= 0 && std::memcmp(&m_CachedAmbientColorNew, &ambientColor, sizeof(glm::vec3)) != 0)
    {
        glUniform3fv(m_LocAmbientColorNew, 1, glm::value_ptr(ambientColor));
        m_CachedAmbientColorNew = ambientColor;
    }
    if (m_LocAdvancedLightingEnabled >= 0 && m_CachedAdvancedLightingEnabled != advancedLightingEnabled)
    {
        glUniform1i(m_LocAdvancedLightingEnabled, advancedLightingEnabled ? 1 : 0);
        m_CachedAdvancedLightingEnabled = advancedLightingEnabled;
    }
    const float clampedIndirect = std::clamp(indirectIntensity, 0.0f, 2.0f);
    if (m_LocIndirectIntensity >= 0 && m_CachedIndirectIntensity != clampedIndirect)
    {
        glUniform1f(m_LocIndirectIntensity, clampedIndirect);
        m_CachedIndirectIntensity = clampedIndirect;
    }
    const float clampedContactStrength = std::clamp(contactShadowStrength, 0.0f, 1.0f);
    if (m_LocContactShadowStrength >= 0 && m_CachedContactShadowStrength != clampedContactStrength)
    {
        glUniform1f(m_LocContactShadowStrength, clampedContactStrength);
        m_CachedContactShadowStrength = clampedContactStrength;
    }
    const float clampedContactDist = std::max(0.01f, contactShadowDistance);
    if (m_LocContactShadowDistance >= 0 && m_CachedContactShadowDistance != clampedContactDist)
    {
        glUniform1f(m_LocContactShadowDistance, clampedContactDist);
        m_CachedContactShadowDistance = clampedContactDist;
    }
}

void Shader::SetAdvancedLightingEnabled(bool enabled)
{
    if (m_LocAdvancedLightingEnabled >= 0 && m_CachedAdvancedLightingEnabled != enabled)
    {
        glUniform1i(m_LocAdvancedLightingEnabled, enabled ? 1 : 0);
        m_CachedAdvancedLightingEnabled = enabled;
    }
}

void Shader::SetMaterialTextures(
    int normalTextureUnit,
    bool hasNormalMap,
    float normalStrength,
    int emissionTextureUnit,
    bool hasEmissionMap)
{
    if (m_LocNormalMap >= 0 && m_CachedNormalTextureUnit != normalTextureUnit)
    {
        glUniform1i(m_LocNormalMap, normalTextureUnit);
        m_CachedNormalTextureUnit = normalTextureUnit;
    }
    if (m_LocHasNormalMap >= 0 && m_CachedHasNormalMap != hasNormalMap)
    {
        glUniform1i(m_LocHasNormalMap, hasNormalMap ? 1 : 0);
        m_CachedHasNormalMap = hasNormalMap;
    }
    const float clampedNormal = std::clamp(normalStrength, 0.0f, 2.0f);
    if (m_LocNormalStrength >= 0 && m_CachedNormalStrength != clampedNormal)
    {
        glUniform1f(m_LocNormalStrength, clampedNormal);
        m_CachedNormalStrength = clampedNormal;
    }
    if (m_LocEmissionMap >= 0 && m_CachedEmissionTextureUnit != emissionTextureUnit)
    {
        glUniform1i(m_LocEmissionMap, emissionTextureUnit);
        m_CachedEmissionTextureUnit = emissionTextureUnit;
    }
    if (m_LocHasEmissionMap >= 0 && m_CachedHasEmissionMap != hasEmissionMap)
    {
        glUniform1i(m_LocHasEmissionMap, hasEmissionMap ? 1 : 0);
        m_CachedHasEmissionMap = hasEmissionMap;
    }
}

void Shader::SetEmission(float r, float g, float b)
{
    if (m_LocEmission >= 0 &&
        (m_CachedEmission.r != r || m_CachedEmission.g != g || m_CachedEmission.b != b))
    {
        glUniform3f(m_LocEmission, r, g, b);
        m_CachedEmission = glm::vec3(r, g, b);
    }
}

void Shader::UsePointShadowShader()
{
    if (m_PointShadowProgramID != 0)
        glUseProgram(m_PointShadowProgramID);
}

void Shader::SetPointShadowModelMatrix(const glm::mat4& model)
{
    if (m_LocPointShadowModel >= 0 && std::memcmp(&m_CachedPointShadowModel, &model, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocPointShadowModel, 1, GL_FALSE, &model[0][0]);
        m_CachedPointShadowModel = model;
    }
}

void Shader::SetPointShadowLightSpaceMatrix(const glm::mat4& matrix)
{
    if (m_LocPointShadowLightSpace >= 0 && std::memcmp(&m_CachedPointShadowLightSpace, &matrix, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocPointShadowLightSpace, 1, GL_FALSE, &matrix[0][0]);
        m_CachedPointShadowLightSpace = matrix;
    }
}

void Shader::SetPointShadowLightPosition(float x, float y, float z)
{
    if (m_LocPointShadowLightPosition >= 0 &&
        (m_CachedPointShadowLightPos.x != x || m_CachedPointShadowLightPos.y != y || m_CachedPointShadowLightPos.z != z))
    {
        glUniform3f(m_LocPointShadowLightPosition, x, y, z);
        m_CachedPointShadowLightPos = glm::vec3(x, y, z);
    }
}

void Shader::SetPointShadowFarPlane(float farPlane)
{
    if (m_LocPointShadowFarPlane >= 0 && m_CachedPointShadowFarPlane != farPlane)
    {
        glUniform1f(m_LocPointShadowFarPlane, farPlane);
        m_CachedPointShadowFarPlane = farPlane;
    }
}

void Shader::SetPointShadowOpacity(float opacity)
{
    const float clamped = std::clamp(opacity, 0.0f, 1.0f);
    if (m_LocPointShadowOpacity >= 0 && m_CachedPointShadowOpacity != clamped)
    {
        glUniform1f(m_LocPointShadowOpacity, clamped);
        m_CachedPointShadowOpacity = clamped;
    }
}

void Shader::SetMaterialProperties(
    float metallic,
    float roughness,
    float specular,
    float emissionStrength
)
{
    if (m_LocMetallic >= 0 && m_CachedMetallic != metallic)
    {
        glUniform1f(m_LocMetallic, metallic);
        m_CachedMetallic = metallic;
    }
    if (m_LocRoughness >= 0 && m_CachedRoughness != roughness)
    {
        glUniform1f(m_LocRoughness, roughness);
        m_CachedRoughness = roughness;
    }
    if (m_LocSpecular >= 0 && m_CachedSpecular != specular)
    {
        glUniform1f(m_LocSpecular, specular);
        m_CachedSpecular = specular;
    }
    if (m_LocEmissionStrength >= 0 && m_CachedEmissionStrength != emissionStrength)
    {
        glUniform1f(m_LocEmissionStrength, emissionStrength);
        m_CachedEmissionStrength = emissionStrength;
    }
}

void Shader::SetContactBoxes(const ContactBox* boxes, int count)
{
    count = std::clamp(count, 0, MAX_CONTACT_BOXES);
    if (m_LocContactCount >= 0 && m_CachedContactCount != count)
    {
        glUniform1i(m_LocContactCount, count);
        m_CachedContactCount = count;
    }
    for (int i = 0; i < count; ++i)
    {
        if (m_LocContactMatrices[i] >= 0)
            glUniformMatrix4fv(m_LocContactMatrices[i], 1, GL_FALSE, &boxes[i].WorldToBox[0][0]);
        if (m_LocContactInfo[i] >= 0)
            glUniform4fv(m_LocContactInfo[i], 1, &boxes[i].ToleranceAndPriority[0]);
    }
}

void Shader::SetGlassVolumes(const std::vector<GlassVolume>& volumes)
{
    const int count = std::min(static_cast<int>(volumes.size()), MAX_GLASS_VOLUMES);
    if (m_LocGlassVolumeCount >= 0) glUniform1i(m_LocGlassVolumeCount, count);
    for (int i = 0; i < count; ++i)
    {
        const auto& volume = volumes[i];
        const auto& loc = m_LocGlassVolumes[i];
        if (loc.InverseModel >= 0) glUniformMatrix4fv(loc.InverseModel, 1, GL_FALSE, &volume.InverseModel[0][0]);
        if (loc.Center >= 0) glUniform3fv(loc.Center, 1, &volume.Center[0]);
        if (loc.HalfExtent >= 0) glUniform3fv(loc.HalfExtent, 1, &volume.HalfExtent[0]);
        if (loc.Transmission >= 0) glUniform3fv(loc.Transmission, 1, &volume.Transmission[0]);
    }
}

void Shader::SetMaterialAppearance(int materialType, bool hasDiffuseTexture)
{
    if (m_LocMaterialType >= 0 && m_CachedMaterialType != materialType)
    {
        glUniform1i(m_LocMaterialType, materialType);
        m_CachedMaterialType = materialType;
    }
    if (m_LocHasDiffuseTexture >= 0 && m_CachedHasDiffuseTexture != hasDiffuseTexture)
    {
        glUniform1i(m_LocHasDiffuseTexture, hasDiffuseTexture ? 1 : 0);
        m_CachedHasDiffuseTexture = hasDiffuseTexture;
    }
}

void Shader::SetLocalLightEnabled(bool enabled)
{
    if (m_LocLocalLightEnabled >= 0 && m_CachedLocalLightEnabled != enabled)
    {
        glUniform1i(m_LocLocalLightEnabled, enabled ? 1 : 0);
        m_CachedLocalLightEnabled = enabled;
    }
}

void Shader::SetLocalLightInfluence(
    float sunInfluence,
    float artificialInfluence,
    float ambientInfluence
)
{
    if (m_LocSunLightInfluence >= 0 && m_CachedSunInfluence != sunInfluence)
    {
        glUniform1f(m_LocSunLightInfluence, sunInfluence);
        m_CachedSunInfluence = sunInfluence;
    }
    if (m_LocArtificialLightInfluence >= 0 && m_CachedArtificialInfluence != artificialInfluence)
    {
        glUniform1f(m_LocArtificialLightInfluence, artificialInfluence);
        m_CachedArtificialInfluence = artificialInfluence;
    }
    if (m_LocAmbientLightInfluence >= 0 && m_CachedAmbientInfluence != ambientInfluence)
    {
        glUniform1f(m_LocAmbientLightInfluence, ambientInfluence);
        m_CachedAmbientInfluence = ambientInfluence;
    }
}

void Shader::SetLocalLightShadow(
    bool receiveShadows,
    float shadowStrength,
    float shadowBias
)
{
    if (m_LocReceiveShadows >= 0 && m_CachedReceiveShadows != receiveShadows)
    {
        glUniform1i(m_LocReceiveShadows, receiveShadows ? 1 : 0);
        m_CachedReceiveShadows = receiveShadows;
    }
    if (m_LocShadowStrength >= 0 && m_CachedShadowStrength != shadowStrength)
    {
        glUniform1f(m_LocShadowStrength, shadowStrength);
        m_CachedShadowStrength = shadowStrength;
    }
    if (m_LocShadowBias >= 0 && m_CachedShadowBias != shadowBias)
    {
        glUniform1f(m_LocShadowBias, shadowBias);
        m_CachedShadowBias = shadowBias;
    }
}

void Shader::SetLocalLightReflection(
    bool enableReflections,
    float reflectionStrength
)
{
    if (m_LocEnableReflections >= 0 && m_CachedEnableReflections != enableReflections)
    {
        glUniform1i(m_LocEnableReflections, enableReflections ? 1 : 0);
        m_CachedEnableReflections = enableReflections;
    }
    if (m_LocReflectionStrength >= 0 && m_CachedReflectionStrength != reflectionStrength)
    {
        glUniform1f(m_LocReflectionStrength, reflectionStrength);
        m_CachedReflectionStrength = reflectionStrength;
    }
}

void Shader::SetLocalLightAO(
    bool enableAO,
    float aoStrength
)
{
    if (m_LocEnableAO >= 0 && m_CachedEnableAO != enableAO)
    {
        glUniform1i(m_LocEnableAO, enableAO ? 1 : 0);
        m_CachedEnableAO = enableAO;
    }
    if (m_LocAOStrength >= 0 && m_CachedAOStrength != aoStrength)
    {
        glUniform1f(m_LocAOStrength, aoStrength);
        m_CachedAOStrength = aoStrength;
    }
}

void Shader::SetUVMode(
    int mode,
    float worldScale,
    const glm::vec3& objectScale,
    const glm::vec2& atlasGrid,
    const glm::vec4& bgColor,
    const glm::vec4& extraParams
)
{
    if (m_LocUVMode >= 0 && m_CachedUVMode != mode)
    {
        glUniform1i(m_LocUVMode, mode);
        m_CachedUVMode = mode;
    }
    if (m_LocUVWorldScale >= 0 && m_CachedUVWorldScale != worldScale)
    {
        glUniform1f(m_LocUVWorldScale, worldScale);
        m_CachedUVWorldScale = worldScale;
    }
    if (m_LocObjectScale >= 0 && std::memcmp(&m_CachedObjectScale, &objectScale, sizeof(glm::vec3)) != 0)
    {
        glUniform3f(m_LocObjectScale, objectScale.x, objectScale.y, objectScale.z);
        m_CachedObjectScale = objectScale;
    }
    if (m_LocUVAtlasGrid >= 0 && std::memcmp(&m_CachedUVAtlasGrid, &atlasGrid, sizeof(glm::vec2)) != 0)
    {
        glUniform2f(m_LocUVAtlasGrid, atlasGrid.x, atlasGrid.y);
        m_CachedUVAtlasGrid = atlasGrid;
    }
    if (m_LocCanvasBgColor >= 0 && std::memcmp(&m_CachedCanvasBgColor, &bgColor, sizeof(glm::vec4)) != 0)
    {
        glUniform4f(m_LocCanvasBgColor, bgColor.r, bgColor.g, bgColor.b, bgColor.a);
        m_CachedCanvasBgColor = bgColor;
    }
    if (m_LocUVExtraParams >= 0 && std::memcmp(&m_CachedUVExtraParams, &extraParams, sizeof(glm::vec4)) != 0)
    {
        glUniform4f(m_LocUVExtraParams, extraParams.x, extraParams.y, extraParams.z, extraParams.w);
        m_CachedUVExtraParams = extraParams;
    }
}

void Shader::SetMirrorReflection(bool enabled, int reflectionTextureUnit,
                                   float intensity, float blur)
{
    if (m_LocMirrorEnabled >= 0 && m_CachedMirrorEnabled != enabled)
    {
        glUniform1i(m_LocMirrorEnabled, enabled ? 1 : 0);
        m_CachedMirrorEnabled = enabled;
    }
    if (enabled && m_LocMirrorTexture >= 0 && m_CachedMirrorTextureUnit != reflectionTextureUnit)
    {
        glUniform1i(m_LocMirrorTexture, reflectionTextureUnit);
        m_CachedMirrorTextureUnit = reflectionTextureUnit;
    }
    if (m_LocMirrorIntensity >= 0 && m_CachedMirrorIntensity != intensity)
    {
        glUniform1f(m_LocMirrorIntensity, intensity);
        m_CachedMirrorIntensity = intensity;
    }
    if (m_LocMirrorBlur >= 0 && m_CachedMirrorBlur != blur)
    {
        glUniform1f(m_LocMirrorBlur, blur);
        m_CachedMirrorBlur = blur;
    }
}

void Shader::SetMirrorCubeReflection(bool enabled, int reflectionTextureUnit)
{
    if (m_LocMirrorCubeEnabled >= 0)
        glUniform1i(m_LocMirrorCubeEnabled, enabled ? 1 : 0);
    if (enabled && m_LocMirrorCubeTexture >= 0)
        glUniform1i(m_LocMirrorCubeTexture, reflectionTextureUnit);
}

void Shader::SetEnvironmentProbe(bool active, int irradianceUnit, int specularUnit)
{
    if (m_LocIBLActive >= 0)
        glUniform1i(m_LocIBLActive, active ? 1 : 0);
    if (active && m_LocEnvIrradiance >= 0)
        glUniform1i(m_LocEnvIrradiance, irradianceUnit);
    if (active && m_LocEnvSpecular >= 0)
        glUniform1i(m_LocEnvSpecular, specularUnit);
}

void Shader::SetMirrorMode(int mode)
{
    if (m_LocMirrorMode >= 0 && m_CachedMirrorMode != mode)
    {
        glUniform1i(m_LocMirrorMode, mode);
        m_CachedMirrorMode = mode;
    }
}

void Shader::SetMirrorViewProjection(const glm::mat4& viewProjection)
{
    if (m_LocMirrorViewProjection >= 0 &&
        std::memcmp(&m_CachedMirrorViewProj, &viewProjection, sizeof(glm::mat4)) != 0)
    {
        glUniformMatrix4fv(m_LocMirrorViewProjection, 1, GL_FALSE, &viewProjection[0][0]);
        m_CachedMirrorViewProj = viewProjection;
    }
}

void Shader::SetReflectionClipPlane(bool enabled, const glm::vec4& plane)
{
    if (m_LocReflectionClipEnabled >= 0 && m_CachedReflectionClipEnabled != enabled)
    {
        glUniform1i(m_LocReflectionClipEnabled, enabled ? 1 : 0);
        m_CachedReflectionClipEnabled = enabled;
    }
    if (m_LocReflectionClipPlane >= 0 && std::memcmp(&m_CachedReflectionClipPlane, &plane, sizeof(glm::vec4)) != 0)
    {
        glUniform4fv(m_LocReflectionClipPlane, 1, &plane[0]);
        m_CachedReflectionClipPlane = plane;
    }
}

void Shader::SetReflectionDoubleSided(bool enabled)
{
    if (m_LocReflectionDoubleSided >= 0 && m_CachedReflectionDoubleSided != enabled)
    {
        glUniform1i(m_LocReflectionDoubleSided, enabled ? 1 : 0);
        m_CachedReflectionDoubleSided = enabled;
    }
}

void Shader::SetPointLightCount(int count)
{
    const int clamped = std::clamp(count, 0, MAX_POINT_LIGHTS);
    if (m_LocPointLightCount >= 0 && m_CachedPointLightCount != clamped)
    {
        glUniform1i(m_LocPointLightCount, clamped);
        m_CachedPointLightCount = clamped;
    }
}

void Shader::SetPointLight(int index, float px, float py, float pz,
                            float cr, float cg, float cb,
                            float intensity, float radius,
                            int shadowIndex,
                            float sourceRadius,
                            float shadowSoftness,
                            float shadowStrength,
                            bool indirectContribution,
                            bool distanceSoftening)
{
    if (index < 0 || index >= MAX_POINT_LIGHTS) return;

    const float clampedSourceRadius = std::max(0.025f, sourceRadius);
    const float clampedSoftness = std::clamp(shadowSoftness, 0.0f, 1.0f);
    const float clampedStrength = std::clamp(shadowStrength, 0.0f, 1.0f);
    const int distanceSofteningFlag = distanceSoftening ? 1 : 0;
    const int indirectFlag = indirectContribution ? 1 : 0;

    const auto& locs = m_LocPointLights[index];
    PointLightUniformCache& cache = m_CachedPointLightUniforms[index];
    const bool fresh = !cache.valid;

    if (fresh || cache.position.x != px || cache.position.y != py || cache.position.z != pz)
    {
        if (locs.pos >= 0) glUniform3f(locs.pos, px, py, pz);
        cache.position = glm::vec3(px, py, pz);
    }
    if (fresh || cache.color.r != cr || cache.color.g != cg || cache.color.b != cb)
    {
        if (locs.color >= 0) glUniform3f(locs.color, cr, cg, cb);
        cache.color = glm::vec3(cr, cg, cb);
    }
    if (fresh || cache.intensity != intensity)
    {
        if (locs.intensity >= 0) glUniform1f(locs.intensity, intensity);
        cache.intensity = intensity;
    }
    if (fresh || cache.radius != radius)
    {
        if (locs.radius >= 0) glUniform1f(locs.radius, radius);
        cache.radius = radius;
    }
    if (fresh || cache.sourceRadius != clampedSourceRadius)
    {
        if (locs.sourceRadius >= 0) glUniform1f(locs.sourceRadius, clampedSourceRadius);
        cache.sourceRadius = clampedSourceRadius;
    }
    if (fresh || cache.shadowSoftness != clampedSoftness)
    {
        if (locs.shadowSoftness >= 0) glUniform1f(locs.shadowSoftness, clampedSoftness);
        cache.shadowSoftness = clampedSoftness;
    }
    if (fresh || cache.shadowStrength != clampedStrength)
    {
        if (locs.shadowStrength >= 0) glUniform1f(locs.shadowStrength, clampedStrength);
        cache.shadowStrength = clampedStrength;
    }
    if (fresh || cache.distanceSoftening != distanceSofteningFlag)
    {
        if (locs.distanceSoftening >= 0) glUniform1i(locs.distanceSoftening, distanceSofteningFlag);
        cache.distanceSoftening = distanceSofteningFlag;
    }
    if (fresh || cache.indirectContribution != indirectFlag)
    {
        if (locs.indirectContribution >= 0) glUniform1i(locs.indirectContribution, indirectFlag);
        cache.indirectContribution = indirectFlag;
    }
    if (fresh || cache.shadowIndex != shadowIndex)
    {
        if (locs.shadowIndex >= 0) glUniform1i(locs.shadowIndex, shadowIndex);
        cache.shadowIndex = shadowIndex;
    }
    cache.valid = true;
}

void Shader::SetSpotLightCount(int count)
{
    const int clamped = std::clamp(count, 0, MAX_SPOT_LIGHTS);
    if (m_LocSpotLightCount >= 0 && m_CachedSpotLightCount != clamped)
    {
        glUniform1i(m_LocSpotLightCount, clamped);
        m_CachedSpotLightCount = clamped;
    }
}

void Shader::SetSpotLight(int index,
                           float px, float py, float pz,
                           float dx, float dy, float dz,
                           float cr, float cg, float cb,
                           float intensity, float range,
                           float innerCos, float outerCos,
                           int shadowIndex,
                           float sourceRadius,
                           float shadowSoftness,
                           float shadowStrength,
                           bool indirectContribution,
                           bool distanceSoftening)
{
    if (index < 0 || index >= MAX_SPOT_LIGHTS) return;

    // Check if shader is properly initialized
    if (m_ProgramID == 0) return;

    const float clampedSourceRadius = std::max(0.025f, sourceRadius);
    const float clampedSoftness = std::clamp(shadowSoftness, 0.0f, 1.0f);
    const float clampedStrength = std::clamp(shadowStrength, 0.0f, 1.0f);
    const int distanceSofteningFlag = distanceSoftening ? 1 : 0;
    const int indirectFlag = indirectContribution ? 1 : 0;

    const auto& locs = m_LocSpotLights[index];
    SpotLightUniformCache& cache = m_CachedSpotLightUniforms[index];
    const bool fresh = !cache.valid;

    if (fresh || cache.position.x != px || cache.position.y != py || cache.position.z != pz)
    {
        if (locs.pos >= 0) glUniform3f(locs.pos, px, py, pz);
        cache.position = glm::vec3(px, py, pz);
    }
    if (fresh || cache.direction.x != dx || cache.direction.y != dy || cache.direction.z != dz)
    {
        if (locs.dir >= 0) glUniform3f(locs.dir, dx, dy, dz);
        cache.direction = glm::vec3(dx, dy, dz);
    }
    if (fresh || cache.color.r != cr || cache.color.g != cg || cache.color.b != cb)
    {
        if (locs.color >= 0) glUniform3f(locs.color, cr, cg, cb);
        cache.color = glm::vec3(cr, cg, cb);
    }
    if (fresh || cache.intensity != intensity)
    {
        if (locs.intensity >= 0) glUniform1f(locs.intensity, intensity);
        cache.intensity = intensity;
    }
    if (fresh || cache.range != range)
    {
        if (locs.range >= 0) glUniform1f(locs.range, range);
        cache.range = range;
    }
    if (fresh || cache.innerCos != innerCos)
    {
        if (locs.innerCos >= 0) glUniform1f(locs.innerCos, innerCos);
        cache.innerCos = innerCos;
    }
    if (fresh || cache.outerCos != outerCos)
    {
        if (locs.outerCos >= 0) glUniform1f(locs.outerCos, outerCos);
        cache.outerCos = outerCos;
    }
    if (fresh || cache.sourceRadius != clampedSourceRadius)
    {
        if (locs.sourceRadius >= 0) glUniform1f(locs.sourceRadius, clampedSourceRadius);
        cache.sourceRadius = clampedSourceRadius;
    }
    if (fresh || cache.shadowSoftness != clampedSoftness)
    {
        if (locs.shadowSoftness >= 0) glUniform1f(locs.shadowSoftness, clampedSoftness);
        cache.shadowSoftness = clampedSoftness;
    }
    if (fresh || cache.shadowStrength != clampedStrength)
    {
        if (locs.shadowStrength >= 0) glUniform1f(locs.shadowStrength, clampedStrength);
        cache.shadowStrength = clampedStrength;
    }
    if (fresh || cache.distanceSoftening != distanceSofteningFlag)
    {
        if (locs.distanceSoftening >= 0) glUniform1i(locs.distanceSoftening, distanceSofteningFlag);
        cache.distanceSoftening = distanceSofteningFlag;
    }
    if (fresh || cache.indirectContribution != indirectFlag)
    {
        if (locs.indirectContribution >= 0) glUniform1i(locs.indirectContribution, indirectFlag);
        cache.indirectContribution = indirectFlag;
    }
    if (fresh || cache.shadowIndex != shadowIndex)
    {
        if (locs.shadowIndex >= 0) glUniform1i(locs.shadowIndex, shadowIndex);
        cache.shadowIndex = shadowIndex;
    }
    cache.valid = true;
}

void Shader::SetPointShadowMap(int index, int textureUnit)
{
    if (index < 0 || index >= MAX_LOCAL_SHADOWS)
        return;
    if (m_LocPointShadowMaps[index] >= 0)
        glUniform1i(m_LocPointShadowMaps[index], textureUnit);
}

void Shader::SetPointShadowEnabled(int index, bool enabled)
{
    if (index < 0 || index >= MAX_LOCAL_SHADOWS)
        return;
    if (m_LocPointShadowEnabled[index] >= 0)
        glUniform1i(m_LocPointShadowEnabled[index], enabled ? 1 : 0);
}

void Shader::SetPointShadowFarPlane(int index, float farPlane)
{
    if (index < 0 || index >= MAX_LOCAL_SHADOWS)
        return;
    if (m_LocPointShadowFarPlanes[index] >= 0)
        glUniform1f(m_LocPointShadowFarPlanes[index], farPlane);
}

