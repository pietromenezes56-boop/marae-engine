#pragma once

#include <glad/glad.h>
#include <glm/glm.hpp>

class SkyRenderer;
class LightingManager;
struct LightingSettings;

// Image-Based Lighting probe extraido da shaderlib da Doriax
// (probe_filter.frag + ibl.glsl). Captura o ceu procedural num cubemap
// RGB16F e gera duas saidas filtradas:
//   - irradiancia coseno-convoluida (diffuse IBL)
//   - radiancia GGX pre-filtrada por rugosidade (specular IBL)
// Funciona em OpenGL 3.3+ (sem compute shaders): toda a filtragem e feita
// com passes de fullscreen triangle + glGenerateMipmap.
class IBLProbe
{
public:
    IBLProbe();
    ~IBLProbe();

    bool Init();
    void Shutdown();

    // Re-renderiza o ambiente quando o conteudo muda. Atualizacao continua:
    // a cada 5 frames para evitar degradar o framerate. Chame com force=true
    // quando o ciclo dia/noite ou a cor do ceu mudar significativamente.
    void Update(SkyRenderer* skyRenderer,
                const LightingManager& lighting,
                const LightingSettings* settings,
                bool force = false);

    GLuint GetIrradianceMap() const { return m_IrradianceMap; }
    GLuint GetSpecularMap() const { return m_SpecularMap; }
    bool IsReady() const { return m_Ready; }

    // Marca o probe como sujo para re-capturar no proximo Update (chame quando
    // o SkyRenderer mudar de configuracao: cor, nuvens, ciclo dia/noite).
    void MarkDirty() { m_Dirty = true; }

private:
    bool EnsureTargets();
    void DestroyTargets();
    void CaptureSky(SkyRenderer* skyRenderer,
                    const LightingManager& lighting,
                    const LightingSettings* settings);
    void FilterIrradiance();
    void FilterSpecular();
    void DrawFilterPass(GLuint targetFbo, GLenum attachment,
                        int face, int mip, int size,
                        float roughness, int samples, int mode);

    static constexpr int kSourceSize = 128;
    static constexpr int kIrradianceSize = 64;
    static constexpr int kSpecularSize = 128;
    static constexpr int kSpecularMips = 8; // roughness = lod / (kSpecularMips - 1)
    static constexpr int kUpdateIntervalFrames = 5;

    GLuint m_SourceMap = 0;
    GLuint m_IrradianceMap = 0;
    GLuint m_SpecularMap = 0;
    GLuint m_CaptureFbo = 0;
    GLuint m_FilterFbo = 0;
    GLuint m_FilterProgram = 0;
    GLuint m_FilterVAO = 0;
    int m_FilterUParams = -1;
    int m_FilterUSource = -1;

    bool m_Ready = false;
    int m_FrameCounter = 0;
    bool m_Dirty = true;
};
