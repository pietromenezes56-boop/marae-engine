#pragma once

// PhysicsWorld - simula??o de f?sica 2D/3D da engine.
//
// Dono do estado do solver (acumulador de timestep fixo e pares de contato
// para eventos Enter/Stay/Exit) e das etapas de integra??o, broadphase,
// resolu??o de contatos e impulsos. O Application apenas alimenta a cena e
// o modo do mundo; eventos de colisão e o callback de FixedUpdate são
// injetados para que este m?dulo não dependa do runtime de scripting.

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include "../../Math/Vector3.h"

class Scene;

class PhysicsWorld
{
public:
    struct RaycastHit
    {
        uint64_t EntityID = 0;
        Vector3 Point;
        Vector3 Normal;
        float Distance = 0.0f;
        bool IsTrigger = false;
    };

    // Mesmo contrato de ScriptingRuntime::FireCollisionEvent, para que o
    // orquestrador possa repassar os eventos sem acoplar a física ao
    // runtime C#.
    using CollisionEventHandler = std::function<void(
        uint64_t entityA, uint64_t entityB, int eventType,
        float contactX, float contactY, float contactZ,
        float normalX, float normalY, float normalZ,
        float impulse)>;

    void SetCollisionEventHandler(CollisionEventHandler handler);
    void SetFixedUpdateHandler(std::function<void(float fixedDeltaTime)> handler);

    // Limpa acumulador e pares de contato (transições de Play/Stop, troca
    // de cena).
    void Reset();

    // Despacho por frame: acumula deltaTime e executa substeps fixos com
    // microsteps adaptativos para corpos em ContinuousCollision.
    void Update(Scene& scene, bool world2D, float deltaTime);

    // Um passo fixo de simula??o. Em world2D delega para Step2D.
    void Step(Scene& scene, bool world2D, float fixedDeltaTime);
    void Step2D(Scene& scene, float fixedDeltaTime);

    // Consulta os colliders da cena atual, respeitando PhysicsLayer, máscara
    // da consulta e o modo trigger selecionado.
    static bool Raycast(Scene& scene, const Vector3& origin, const Vector3& direction,
                        float maxDistance, uint32_t layerMask, bool includeTriggers,
                        RaycastHit& hit);

    static int RunRegressionTests();

private:
    void EmitCollisionEvent(uint64_t entityA, uint64_t entityB, int eventType,
                            float cx = 0.0f, float cy = 0.0f, float cz = 0.0f,
                            float nx = 0.0f, float ny = 0.0f, float nz = 0.0f,
                            float impulse = 0.0f);

    float m_Accumulator = 0.0f;
    // Pares em contato no último passo, usados para emitir Enter/Stay/Exit
    // de forma estável para os scripts de gameplay 2D e 3D.
    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> m_ContactPairs;
    CollisionEventHandler m_CollisionEventHandler;
    std::function<void(float)> m_FixedUpdateHandler;
};
