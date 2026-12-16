#pragma once
// ---------------------------------------------------------------------------
// FormulaGame — modo Fórmula 1 embutido (Marae Formula One).
//
// Ativado automaticamente quando a cena contém uma entidade "F1Car". Antes da
// corrida um menu (ImGui) permite escolher quantas voltas, o clima (sol/chuva)
// e a câmera. Ao iniciar, o jogo gera por código a pista, o carro de F1 do
// jogador (hierarquia de primitivas), os carros de IA e a chuva, assume o
// controle do veículo e das câmeras e desenha o HUD.
//
// Usa somente recursos reais da Marae: primitivas da MeshFactory/MeshCache,
// hierarquia de entidades (Scene::SetParent), Material/Color,
// ParticleSystemComponent (chuva) e GlobalLightComponent (céu/nuvens/fog).
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "../Renderer/PostProcessing/CommonStructs.h"

class Scene;
class Entity;
struct DemoGameContext;

class FormulaGame
{
public:
    enum class Phase
    {
        Menu = 0,      // menu pré-corrida (voltas/clima/câmera)
        Racing = 1,
        Finished = 2
    };

    bool IsActive() const { return m_Active; }

    // Limpa o estado e restaura o clima original do editor.
    void Reset();

    // Varre a cena atrás da entidade "F1Car" e ativa o modo se existir.
    void ActivateFromScene(Scene& scene);

    // Gera pista, carro do jogador, carros de IA e emissores de chuva.
    // Chamado depois do snapshot de Play para que tudo seja temporário.
    void GenerateWorld(const DemoGameContext& ctx);

    void Update(const DemoGameContext& ctx, float deltaTime);
    void DrawHUD(const DemoGameContext& ctx);

    // Chamado na saída do Play: devolve o clima original ao editor e limpa a
    // hierarquia dos carros gerada em tempo de execução.
    void OnExitPlay(const DemoGameContext& ctx);

private:
    void StartRace(const DemoGameContext& ctx);
    void ApplyWeather(const DemoGameContext& ctx);
    void UpdateCamera(const DemoGameContext& ctx, float deltaTime);
    void DrawMenu(const DemoGameContext& ctx);

    // Localiza a Global Light da cena; cria uma temporaria se nao existir.
    Entity* EnsureGlobalLight(Scene& scene);
    // Devolve ao editor o clima original capturado em ApplyWeather.
    void RestoreLighting(Scene& scene);

    bool m_Active = false;
    bool m_WorldGenerated = false;
    Phase m_Phase = Phase::Menu;

    uint64_t m_PlayerID = 0;
    std::vector<uint64_t> m_AICarIDs;
    std::vector<uint64_t> m_RainEmitterIDs;

    int m_TotalLaps = 3;
    int m_Weather = 0;      // 0 = sol, 1 = chuva
    int m_CameraMode = 0;   // 0 = 3ª pessoa, 1 = 1ª pessoa, 2 = sobre o halo

    float m_Elapsed = 0.0f;
    float m_DisplaySpeed = 0.0f;
    int m_Lap = 1;
    int m_NextCheckpoint = 0;
    bool m_Finished = false;

    // Detecção de borda para teclas de alternância.
    bool m_CameraKeyWasDown = false;
    bool m_RestartWasDown = false;

    // Clima original do editor, restaurado ao sair do Play.
    uint64_t m_GlobalLightID = 0;
    bool m_CreatedGlobalLight = false;
    bool m_HasCachedLighting = false;
    GlobalLightingSettings m_CachedLighting;
};
