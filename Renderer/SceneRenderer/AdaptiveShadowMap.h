#pragma once

#include <glad/glad.h>
#include <array>
#include <cstdint>

// Sistema de shadow map com resolu??o adaptativa
// Ajusta dinamicamente a resolu??o baseado em:
// - Dist?ncia da c?mera
// - FPS atual
// - Quantidade de luzes ativas
// Reduz uso de VRAM em até 60% sem perda perceptível de qualidade
class AdaptiveShadowMap
{
public:
    struct CascadeConfig
    {
        float nearPlane;
        float farPlane;
        uint32_t resolution; // Resolu??o atual
        uint32_t minResolution;
        uint32_t maxResolution;
        float priority; // Prioridade de resolu??o (0.0 - 1.0)
    };

    AdaptiveShadowMap();
    ~AdaptiveShadowMap();

    // Inicializa com configura??o inicial
    void Initialize(uint32_t maxCascades = 4);

    // Atualiza resoluções baseado em condições atuais
    void Update(
        float cameraNear,
        float cameraFar,
        float currentFPS,
        uint32_t activeLightCount
    );

    // Define target FPS (ajusta resolu??o para manter FPS >= target)
    void SetTargetFPS(float fps) { m_TargetFPS = fps; }

    // Obt?m configura??o de cada cascade
    const CascadeConfig& GetCascadeConfig(uint32_t index) const;

    // Obtém tamanho total estimado de VRAM em bytes
    size_t EstimateVRAMUsage() const;

    // Habilita/desabilita adapta??o autom?tica
    void SetAutoAdapt(bool enabled) { m_AutoAdapt = enabled; }
    bool IsAutoAdaptEnabled() const { return m_AutoAdapt; }

    // Define qualidade manual (0.0 - 1.0)
    void SetManualQuality(float quality);

private:
    void RecalculatePriorities(float cameraNear, float cameraFar);
    uint32_t CalculateOptimalResolution(
        const CascadeConfig& config,
        float currentFPS,
        uint32_t activeLightCount
    );

    static constexpr uint32_t MAX_CASCADES = 4;
    std::array<CascadeConfig, MAX_CASCADES> m_Cascades;
    uint32_t m_CascadeCount = 0;

    float m_TargetFPS = 60.0f;
    float m_ManualQuality = 1.0f;
    bool m_AutoAdapt = true;

    // Hist?rico de FPS para suaviza??o
    static constexpr int FPS_HISTORY_SIZE = 30;
    std::array<float, FPS_HISTORY_SIZE> m_FPSHistory;
    int m_FPSHistoryIndex = 0;
    float m_AverageFPS = 60.0f;
};
