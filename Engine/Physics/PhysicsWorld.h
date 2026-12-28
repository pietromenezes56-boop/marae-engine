#pragma once

// PhysicsWorld - simulação de física 2D/3D da engine.
//
// Dono do estado do solver (acumulador de timestep fixo e pares de contato
// para eventos Enter/Stay/Exit) e das etapas de integração, broadphase,
// resolução de contatos e impulsos. O Application apenas alimenta a cena e
// o modo do mundo; eventos de colisão e o callback de FixedUpdate são
// injetados para que este módulo não dependa do runtime de scripting.

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <glm/gtc/quaternion.hpp>
#include "../../Math/Vector3.h"

class Scene;
class Entity;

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

    // Um passo fixo de simulação. Em world2D delega para Step2D.
    void Step(Scene& scene, bool world2D, float fixedDeltaTime);
    void Step2D(Scene& scene, float fixedDeltaTime);

    // Consulta os colliders da cena atual, respeitando PhysicsLayer, máscara
    // da consulta e o modo trigger selecionado.
    static bool Raycast(Scene& scene, const Vector3& origin, const Vector3& direction,
                        float maxDistance, uint32_t layerMask, bool includeTriggers,
                        RaycastHit& hit, uint64_t ignoredEntityID = 0,
                        int queryPhysicsLayer = -1);

    static int RunRegressionTests();

private:
    struct SleepPose
    {
        uint64_t ID = 0;
        Vector3 Position, Scale;
        glm::quat Rotation{1, 0, 0, 0};
        int Collider = 0, Layer = 0;
        uint32_t Mask = 0;
        uint64_t MeshRevision = 0;
        const void* MeshIdentity = nullptr;
        float Mass = 0, Friction = 0, Restitution = 0;
        bool Active = false, ColliderEnabled = false, PhysicsEnabled = false;
        bool Static = false, Trigger = false, Gravity = false, Frozen = false;
    };
    struct SleepState
    {
        float QuietTime = 0;
        bool Sleeping = false;
        SleepPose Pose;
        std::vector<SleepPose> Supports;
    };
    struct RestingContact
    {
        SleepPose A, B;
        Vector3 Normal, Point;
        float Penetration = 0;
    };
    static SleepPose CaptureSleepPose(const Entity& entity);
    static bool SameSleepPose(const SleepPose& a, const SleepPose& b);
    void BeginSleepStep(Scene& scene, bool world2D);
    void EndSleepStep(Scene& scene, float dt);
    bool IsSleeping(uint64_t id) const;
    void WakeBody(uint64_t id);
    void UpdateSleepingContact(Entity& a, Entity& b, const Vector3& normal, float penetration);
    bool GetRestingContact(const Entity& a, const Entity& b, uint64_t key,
                           Vector3& normal, Vector3& point, float& penetration) const;
    void CacheRestingContact(const Entity& a, const Entity& b, uint64_t key,
                             const Vector3& normal, const Vector3& point, float penetration);
    std::unordered_map<uint64_t, SleepState> m_SleepStates;
    std::unordered_set<uint64_t> m_SupportedBodies;
    std::unordered_map<uint64_t, RestingContact> m_RestingContacts;
    bool m_SleepWorld2D = false;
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
