#pragma once

#include "../../Scene/Scene/Scene.h"
#include "../Shader/Shader.h"
#include "../Mesh/Mesh.h"
#include "../TransformRenderer/TransformRenderer.h"
#include "../InstancedMesh/InstancedRenderer.h"
#include "../Culling/OcclusionCuller.h"
#include <glad/glad.h>
#include <glm/glm.hpp>
#include <cstddef>
#include <array>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "../../Engine/Lighting/LightingManager.h"
#include "../GridRenderer/GridRenderer.h"
#include "../../Hub/ProjectManager.h"
#include "../../Engine/Renderer/PostProcessing/CommonStructs.h"

class Material;

class SceneRenderer
{
public:
    struct RenderStats
    {
        unsigned int DrawCalls = 0;
        unsigned int Triangles = 0;
        unsigned int VisibleEntities = 0;
        unsigned int FrustumCulledEntities = 0;
        unsigned int OcclusionCulledEntities = 0;
        unsigned int ShadowDrawCalls = 0;
        unsigned int ShadowTriangles = 0;
        double RenderTimeMs = 0.0;
        double ShadowTimeMs = 0.0;
        double ShadowPreparationTimeMs = 0.0;
        double DirectionalShadowTimeMs = 0.0;
        double LocalShadowTimeMs = 0.0;
        unsigned int DirectionalShadowDrawCalls = 0;
        unsigned int DirectionalShadowTriangles = 0;
        unsigned int LocalShadowDrawCalls = 0;
        unsigned int LocalShadowTriangles = 0;
        bool DirectionalShadowPassExecuted = false;
        bool LocalShadowPassExecuted = false;
        double GpuTimeMs = 0.0;
        bool GpuTimeAvailable = false;
    };
    SceneRenderer();
    static int RunFrustumCullingRegressionTests();

    ~SceneRenderer();

    void SetQuality(GraphicsQuality quality);

    // ── Reflexo Planar (Mirror) ───────────────────────────────────────────
    // Chamado pelo Renderer antes de Render() quando há entidades Mirror na
    // cena. Produz a textura de reflexo no m_ReflectionFBO.
    void RenderReflection(
        Scene& scene,
        Shader& shader,
        LightingManager& lighting,
        const glm::mat4& mirrorModelMatrix,    // transform da entidade espelho
        const glm::vec3& mirrorNormalWorld,    // normal do espelho em world space
        const glm::mat4& cameraView,
        const glm::mat4& projection,
        int  reflectionResolution,             // pixels (ex: 256, 512, 1024)
        float clipOffset = 0.05f,
        class SkyRenderer* skyRenderer = nullptr,
        const LightingSettings* skyLightingSettings = nullptr,
        unsigned int whiteTextureID = 0,
        uint64_t mirrorEntityID = 0
    );

    // Captura omnidirecional para cubos espelhados: cada face amostra a
    // direção correta do cubemap em vez de reutilizar uma única projeção plana.
    void RenderCubeReflection(
        Scene& scene,
        Shader& shader,
        LightingManager& lighting,
        const glm::vec3& capturePosition,
        const glm::mat4& cameraView,
        int reflectionResolution,
        class SkyRenderer* skyRenderer = nullptr,
        const LightingSettings* skyLightingSettings = nullptr,
        unsigned int whiteTextureID = 0,
        uint64_t mirrorEntityID = 0
    );

    // Textura GPU gerada pelo último RenderReflection()
    unsigned int GetReflectionTextureID() const;
    unsigned int GetCubeReflectionTextureID() const { return m_CubeReflectionTexture; }
    uint64_t GetCubeReflectionEntityID() const { return m_CubeReflectionEntityID; }
    const glm::mat4& GetReflectionViewProjection() const { return m_ReflectionViewProjection; }
    void InvalidateReflection(uint64_t entityID) { if (m_ReflectionEntityID == entityID) m_ReflectionEntityID = 0; }
    void InvalidateCubeReflection(uint64_t entityID) { if (m_CubeReflectionEntityID == entityID) m_CubeReflectionEntityID = 0; }

    // IBL: mapas de irradiancia/specular do probe de ambiente (IBLProbe).
    // As texturas sao bindadas nas unidades 17 e 18 durante o passe da cena.
    void SetEnvironmentProbe(GLuint irradianceMap, GLuint specularMap, bool active)
    {
        m_EnvIrradianceMap = irradianceMap;
        m_EnvSpecularMap = specularMap;
        m_IBLActive = active;
    }

    void Render(
        Scene& scene,
        Shader& shader,
        LightingManager& lighting,
        int selectedEntity,
        const std::vector<int>& multiSelectedEntities,
        GLuint whiteTextureID,
        const glm::mat4& view,
        const glm::mat4& projection,
        bool showAxis = true,
        bool showGrid = true,
        float gridRenderDistance = 500.0f,
        bool editor2DMode = false,
        // Modo Modelador isolado (M-054): somente a entidade em edição é
        // desenhada; as demais entidades da cena são ignoradas.
        bool modelingIsolation = false
    );

    const RenderStats& GetLastStats() const { return m_LastStats; }

    // Editor guides are composited after scene effects and never enter lighting.
    void RenderEditorGuides(const glm::mat4& view, const glm::mat4& projection,
        bool showAxis, bool showGrid, float distance, GLuint sceneDepth)
    {
        if (!showAxis && !showGrid) return;
        const glm::vec3 cameraPosition = glm::vec3(glm::inverse(view)[3]);
        m_GridRenderer.Render(view, projection, cameraPosition, showAxis, showGrid, distance, sceneDepth);
    }

    // ── Informações de sombra (usadas pelo Profiler da Cena) ──────────────
    unsigned int GetShadowMapSize() const { return m_ShadowMapSize; }
    unsigned int GetPointShadowMapSize() const { return m_PointShadowMapSize; }
    int GetPointShadowMapCount() const { return m_PointShadowMapCount; }
    int GetActiveCascadeCount() const { return m_ActiveCascadeCount; }
    int GetVolumeShadowCount() const { return m_VolumeShadowCount; }
    const glm::vec3& GetEffectiveVolumeSunDirection() const { return m_EffectiveVolumeSunDirection; }
    const glm::vec3& GetEffectiveVolumeSunRadiance() const { return m_EffectiveVolumeSunRadiance; }
    const GLuint* GetVolumeShadowMaps() const { return m_ShadowMap; }
    const auto& GetVolumeShadowMatrices() const { return m_CachedCascadeMatrices; }
    const auto& GetVolumeShadowFarPlanes() const { return m_VolumeShadowFarPlanes; }
    const std::array<VolumetricLocalLight, kMaxVolumetricLocalLights>& GetVolumetricLocalLights() const { return m_VolumetricLocalLights; }
    int GetVolumetricLocalLightCount() const { return m_VolumetricLocalLightCount; }
    const GLuint* GetLocalShadowMaps() const { return m_PointShadowMaps; }
    int GetActiveLocalShadowCount() const { return m_ActiveLocalShadowCount; }
    bool AreShadowsEnabled() const { return m_UseShadows; }

    // Instanced rendering control
    void SetInstancedRenderingEnabled(bool enabled) { m_InstancedRenderingEnabled = enabled; }
    bool IsInstancedRenderingEnabled() const { return m_InstancedRenderingEnabled; }
    InstancedRenderer& GetInstancedRenderer() { return m_InstancedRenderer; }

private:
    bool InitShadowMap(int cascadeCount);
    void InitPointShadowMaps(int requiredMapCount);
    bool EnsureShadowEdgeResources(unsigned int fullSize);
    void DestroyShadowEdgeResources();
    // Desenha o miolo do shadow map em metade da resolução. O destino continua
    // no tamanho escolhido; a borda é refinada depois, via stencil.
    bool BeginShadowInteriorPass(unsigned int fullSize, bool stencilReady);
    void UpscaleShadowInteriorAndMaskEdges(GLuint destinationFBO, unsigned int fullSize);
    void EndShadowEdgeRefine();

    TransformRenderer m_TransformRenderer;
    std::array<Mesh, 6> m_ParticleShapeMeshes;
    std::unordered_map<std::string, std::shared_ptr<class Texture>> m_ParticleTextures;
    GLuint m_ShadowFBO[Shader::MAX_SHADOW_CASCADES] = { 0, 0, 0, 0 };
    GLuint m_ShadowMap[Shader::MAX_SHADOW_CASCADES] = { 0, 0, 0, 0 };
    GLuint m_ShadowOpacityMap[Shader::MAX_SHADOW_CASCADES] = { 0, 0, 0, 0 };
    GLuint m_ShadowStencilRBO[Shader::MAX_SHADOW_CASCADES] = { 0, 0, 0, 0 };
    GLuint m_PointShadowFBO = 0;
    GLuint m_PointShadowStencilRBO = 0;
    GLuint m_ShadowHalfFBO = 0;
    GLuint m_ShadowHalfDepth = 0;
    GLuint m_ShadowHalfOpacity = 0;
    GLuint m_ShadowEdgeProgram = 0;
    GLuint m_ShadowEdgeVAO = 0;
    GLint m_ShadowEdgeDepthLoc = -1;
    GLint m_ShadowEdgeThresholdLoc = -1;
    unsigned int m_ShadowHalfSize = 0;
    bool m_DirectionalStencilReady = false;
    bool m_PointStencilReady = false;
    GLuint m_PointShadowMaps[Shader::MAX_LOCAL_SHADOWS] = { 0, 0, 0, 0 };
    GLuint m_PointShadowOpacityMaps[Shader::MAX_LOCAL_SHADOWS] = { 0, 0, 0, 0 };
    unsigned int m_ShadowMapSize = 2048;
    unsigned int m_MaxShadowTextureSize = 0;
    unsigned int m_DirectionalShadowAllocationLimit = 4096;
    unsigned int m_RequestedShadowMapSize = 2048;
    unsigned int m_EffectiveShadowMapSize = 2048;
    int m_ActiveCascadeCount = Shader::MAX_SHADOW_CASCADES;
    int m_AllocatedCascadeCount = 0;
    unsigned int m_PointShadowMapSize = 0;
    int m_PointShadowMapCount = 0;
    unsigned int m_RequestedPointShadowMapSize = 1024;
    unsigned int m_EffectivePointShadowMapSize = 1024;
    std::array<std::size_t, Shader::MAX_LOCAL_SHADOWS> m_LocalShadowSourceSignatures{};
    std::array<bool, Shader::MAX_LOCAL_SHADOWS> m_LocalShadowSourceCacheValid{};
    // Assinatura por cascata: como a pegada do frustum de cada cascata muda
    // independentemente das outras sob movimento da camera, guardar a
    // assinatura individual permite redesenhar so a cascata que mudou em vez
    // de reconstruir todas quando uma so se desloca por um texel.
    std::array<std::size_t, Shader::MAX_SHADOW_CASCADES> m_DirectionalShadowCascadeSignatures{};
    std::array<bool, Shader::MAX_SHADOW_CASCADES> m_DirectionalShadowCascadeCacheValid{};
    bool m_LocalShadowCacheValid = false;
    bool m_DirectionalShadowCacheValid = false;
    std::array<glm::mat4, Shader::MAX_SHADOW_CASCADES> m_CachedCascadeMatrices{};
    std::array<float, Shader::MAX_SHADOW_CASCADES> m_VolumeShadowFarPlanes{};
    int m_VolumeShadowCount = 0;
    glm::vec3 m_EffectiveVolumeSunDirection{ 0.0f, -1.0f, 0.0f };
    glm::vec3 m_EffectiveVolumeSunRadiance{ 0.0f };
    std::array<VolumetricLocalLight, kMaxVolumetricLocalLights> m_VolumetricLocalLights{};
    int m_VolumetricLocalLightCount = 0;
    int m_ActiveLocalShadowCount = 0;
    // Alcance em unidades de mundo do depth ortográfico de cada cascata
    // (farPlane - nearPlane). O shader usa para converter o vão
    // oclusor→receptor em penumbra física.
    std::array<float, Shader::MAX_SHADOW_CASCADES> m_CachedCascadeDepthRanges{};
    bool m_UseShadows = true;
    GraphicsQuality m_Quality = GraphicsQuality::Balanced;
    GridRenderer m_GridRenderer;
    InstancedRenderer m_InstancedRenderer;
    // Occlusion culling por software (buffer de profundidade reduzido em CPU).
    // Reutilizado a cada frame; ver Renderer\Culling\OcclusionCuller.
    // Software occlusion culling can misclassify objects at low internal
    // resolution while the camera moves. Disabled by default in the renderer;
    // frustum culling remains enabled.
    OcclusionCuller m_OcclusionCuller;
    bool m_InstancedRenderingEnabled = true;
    RenderStats m_LastStats{};

    // Buffers scratch reused per frame to avoid sorting/selection/tile heap
    // allocations for every viewport render.
    std::vector<int> m_DrawOrderScratch;
    std::vector<int> m_TransparentDrawOrderScratch;
    std::vector<unsigned char> m_TransparentFlagsScratch;
    std::vector<unsigned char> m_MultiSelectionFlagsScratch;
    std::vector<glm::mat4> m_TileModelsScratch;
    std::vector<glm::mat4> m_EntityModelsScratch;
    std::vector<std::size_t> m_EntityFirstChildScratch;
    std::vector<std::size_t> m_EntityNextSiblingScratch;
    std::vector<float> m_EntityShadowOpacityScratch;
    struct ContactCube
    {
        std::size_t EntityIndex = 0;
        uint64_t ID = 0;
        glm::mat4 WorldToBox{1.0f};
        glm::vec3 Min{0.0f}, Max{0.0f}, Tolerance{0.0f};
        float WorldTolerance = 0.0f;
    };
    struct ContactNeighbors
    {
        std::array<std::size_t, 8> Indices{};
        int Count = 0;
    };
    std::vector<ContactCube> m_ContactCubesScratch;
    std::vector<ContactNeighbors> m_ContactNeighborsScratch;
    std::unordered_map<uint64_t, std::size_t> m_EntityIndexByIDScratch;
    std::vector<unsigned char> m_ActiveHierarchyStateScratch;
    std::vector<std::size_t> m_HierarchyChainScratch;
    std::array<std::vector<std::size_t>, Shader::MAX_LOCAL_SHADOWS> m_LocalShadowCasterScratch;

    // Agrupamento do passe de sombra: casters idênticos (mesma malha e
    // opacidade) viram uma única chamada instanciada por cascata. Promovido a
    // membro para não realocar a lista de lotes a cada quadro.
    struct ShadowBatch
    {
        Mesh* MeshData = nullptr;
        float Opacity = 0.0f;
        std::vector<glm::mat4> Models;
    };
    // Agrupamento do passe de cena: objetos idênticos (mesma malha, material,
    // cor/opacidade, modo de UV e escala) viram uma única chamada instanciada.
    struct SceneInstanceBatch
    {
        Mesh* MeshData = nullptr;
        Material* Mat = nullptr;
        glm::vec3 Color{ 0.0f };
        float Opacity = 1.0f;
        int UVMode = 0;
        glm::vec4 UVExtra{ 0.0f };
        glm::vec2 AtlasGrid{ 1.0f };
        glm::vec3 Scale{ 1.0f };
        glm::vec4 BgColor{ 1.0f };
        std::vector<glm::mat4> Models;
    };
    std::vector<ShadowBatch> m_ShadowBatchScratch;
    std::vector<SceneInstanceBatch> m_SceneBatchScratch;
    // Conjunto e pilha de entidades da família da luminária (impede que o
    // corpo da luz faça sombra sobre si mesma). Reutilizados por luz em vez de
    // realocados a cada quadro.
    std::unordered_set<uint64_t> m_LightRigEntitiesScratch;
    std::vector<uint64_t> m_RigStackScratch;
    // Local do uniform u_EditorSelectionUnlit, resolvido uma vez por programa.
    GLuint m_EditorSelectionUnlitProgram = 0;
    GLint m_EditorSelectionUnlitLocation = -1;

    // ── Reflexo Planar ────────────────────────────────────────────────────
    GLuint m_ReflectionFBO       = 0;
    GLuint m_ReflectionTexture   = 0;
    GLuint m_ReflectionDepthRBO  = 0;
    int    m_ReflectionRes       = 0;
    bool   m_IsRenderingReflection = false;
    uint64_t m_ActiveMirrorEntityID  = 0;
    uint64_t m_ReflectionEntityID = 0;
    glm::mat4 m_ReflectionViewProjection{1.0f};

    GLuint m_CubeReflectionFBO = 0;
    GLuint m_CubeReflectionTexture = 0;
    GLuint m_CubeReflectionDepthRBO = 0;
    int m_CubeReflectionRes = 0;
    uint64_t m_CubeReflectionEntityID = 0;

    GLuint m_EnvIrradianceMap = 0;
    GLuint m_EnvSpecularMap = 0;
    bool m_IBLActive = false;

    void InitReflectionFBO(int resolution);
    void DestroyReflectionFBO();
    void InitCubeReflectionFBO(int resolution);
    void DestroyCubeReflectionFBO();

    GLuint m_GpuTimerQuery = 0;
    bool m_GpuQueryInFlight = false;
};
