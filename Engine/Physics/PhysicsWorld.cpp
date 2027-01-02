#include "PhysicsWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>

#include "../../Scene/Scene/Scene.h"
#include "../../Math/Vector3.h"
#include <iostream>
#include <memory>
#include "../../Renderer/Mesh/Mesh.h"
#include "../../Renderer/MeshFactory/MeshFactory.h"
#include "../../Renderer/GraphicsAPI.h"


namespace
{
    struct PhysicsMeshVertexCacheEntry
    {
        std::weak_ptr<Mesh> MeshRef;
        uint64_t Revision = 0;
        std::vector<glm::vec3> Vertices;
    };

    static const std::vector<glm::vec3>& PhysicsUniqueMeshVertices(
        const std::shared_ptr<Mesh>& mesh)
    {
        static std::unordered_map<const Mesh*, PhysicsMeshVertexCacheEntry> cache;
        static const std::vector<glm::vec3> empty;
        if (!mesh || !mesh->HasCpuGeometry()) return empty;

        auto& entry = cache[mesh.get()];
        if (entry.MeshRef.lock() != mesh || entry.Revision != mesh->GetRevision())
        {
            entry.MeshRef = mesh;
            entry.Revision = mesh->GetRevision();
            entry.Vertices.clear();
            std::unordered_set<std::string> seen;
            const auto& source = mesh->GetVertices();
            entry.Vertices.reserve(source.size());
            seen.reserve(source.size());
            for (const Vertex& vertex : source)
            {
                // Quantize only for deduplication. Retain the original vertex
                // position for support so faceting and silhouette stay exact.
                const int64_t x = static_cast<int64_t>(std::llround(vertex.X * 100000.0));
                const int64_t y = static_cast<int64_t>(std::llround(vertex.Y * 100000.0));
                const int64_t z = static_cast<int64_t>(std::llround(vertex.Z * 100000.0));
                const std::string key = std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z);
                if (seen.insert(key).second)
                    entry.Vertices.emplace_back(vertex.X, vertex.Y, vertex.Z);
            }
        }

        // Mesh instances are normally few and stable. Prune expired entries
        // periodically so imported/replaced geometry does not grow this cache.
        if (cache.size() > 256)
            for (auto it = cache.begin(); it != cache.end(); )
                if (it->second.MeshRef.expired()) it = cache.erase(it);
                else ++it;
        return entry.Vertices;
    }

    static Vector3 PhysicsBoxHalfExtents(const Entity& entity);
    static Vector3 PhysicsSubtract(const Vector3& a, const Vector3& b);
    static float PhysicsLengthSquared(const Vector3& value);
    // A física lê e escreve o transform local das entidades, mas o render usa
    // a matriz de mundo. Entidades filhas de um Modelo herdam a transformação
    // do pai, então seus colliders ficariam deslocados em relação à geometria
    // visível (a colisão "desaparece"). Para manter física e render
    // consistentes, achatamos o transform de mundo para o local antes dos
    // passos e devolvemos o resultado ao espaço do pai depois.
    struct PhysicsFlattenedTransform
    {
        uint64_t EntityID = 0;
        glm::mat4 ParentWorldInverse{ 1.0f };
        Vector3 OriginalPosition;
        glm::quat OriginalRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
        Vector3 OriginalScale{ 1.0f, 1.0f, 1.0f };
        Vector3 OriginalEuler;
        Vector3 FlattenedPosition;
        glm::quat FlattenedRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    };

    bool PhysicsDecomposeTRS(const glm::mat4& matrix, Vector3& position,
                             glm::quat& rotation, Vector3& scale)
    {
        glm::vec3 translation(0.0f), decomposedScale(1.0f), skew(0.0f);
        glm::vec4 perspective(0.0f);
        glm::quat decomposedRotation(1.0f, 0.0f, 0.0f, 0.0f);
        if (!glm::decompose(matrix, decomposedScale, decomposedRotation,
                            translation, skew, perspective))
            return false;
        position = Vector3(translation.x, translation.y, translation.z);
        rotation = glm::normalize(decomposedRotation);
        scale = Vector3(decomposedScale.x, decomposedScale.y, decomposedScale.z);
        return true;
    }

    void PhysicsFlattenSceneTransforms(Scene& scene,
                                       std::vector<PhysicsFlattenedTransform>& flattened)
    {
        flattened.clear();
        scene.UpdateTransforms();
        for (Entity& entity : scene.GetEntities())
        {
            // Raiz já tem transform local igual ao de mundo; contêineres não
            // participam da física.
            if (entity.GetParentID() == 0)
                continue;
            if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel || !entity.Active)
                continue;

            Transform& transform = entity.GetTransform();
            const glm::mat4 worldMatrix = transform.WorldMatrix;
            const glm::mat4 parentWorld = worldMatrix * glm::inverse(transform.LocalMatrix);

            Vector3 worldPosition;
            glm::quat worldRotation;
            Vector3 worldScale;
            if (!PhysicsDecomposeTRS(worldMatrix, worldPosition, worldRotation, worldScale))
                continue;

            PhysicsFlattenedTransform record;
            record.EntityID = entity.GetID();
            record.ParentWorldInverse = glm::inverse(parentWorld);
            record.OriginalPosition = transform.Position;
            record.OriginalRotation = transform.Rotation;
            record.OriginalScale = transform.Scale;
            record.OriginalEuler = transform.EulerRotation;
            record.FlattenedPosition = worldPosition;
            record.FlattenedRotation = worldRotation;

            transform.Position = worldPosition;
            transform.Rotation = worldRotation;
            transform.Scale = worldScale;
            const glm::vec3 euler = glm::degrees(glm::eulerAngles(worldRotation));
            transform.EulerRotation = Vector3(euler.x, euler.y, euler.z);
            transform.UpdateLocalMatrix();

            flattened.push_back(record);
        }
    }

    void PhysicsRestoreSceneTransforms(Scene& scene,
                                       std::vector<PhysicsFlattenedTransform>& flattened)
    {
        for (PhysicsFlattenedTransform& record : flattened)
        {
            Entity* entity = scene.FindEntityByID(record.EntityID);
            if (!entity)
                continue;
            Transform& transform = entity->GetTransform();
            // Reconstroi a matriz a partir dos campos atuais (que estão em
            // espaço de mundo após o achatamento e a simulação).
            transform.UpdateLocalMatrix();

            const bool moved =
                transform.Position.X != record.FlattenedPosition.X ||
                transform.Position.Y != record.FlattenedPosition.Y ||
                transform.Position.Z != record.FlattenedPosition.Z ||
                transform.Rotation != record.FlattenedRotation;
            if (!moved)
            {
                // Corpo intocado pelo solver: restaura o local original sem
                // decompor, evitando qualquer deriva numérica acumulada.
                transform.Position = record.OriginalPosition;
                transform.Rotation = record.OriginalRotation;
                transform.Scale = record.OriginalScale;
                transform.EulerRotation = record.OriginalEuler;
                transform.UpdateLocalMatrix();
                continue;
            }

            const glm::mat4 localMatrix =
                record.ParentWorldInverse * transform.LocalMatrix;
            Vector3 localPosition;
            glm::quat localRotation;
            Vector3 localScale;
            if (!PhysicsDecomposeTRS(localMatrix, localPosition, localRotation, localScale))
                continue;
            transform.Position = localPosition;
            transform.Rotation = localRotation;
            transform.Scale = localScale;
            const glm::vec3 euler = glm::degrees(glm::eulerAngles(localRotation));
            transform.EulerRotation = Vector3(euler.x, euler.y, euler.z);
            transform.UpdateLocalMatrix();
        }
        flattened.clear();
    }
}

void PhysicsWorld::SetCollisionEventHandler(CollisionEventHandler handler)
{
    m_CollisionEventHandler = std::move(handler);
}

void PhysicsWorld::SetFixedUpdateHandler(std::function<void(float fixedDeltaTime)> handler)
{
    m_FixedUpdateHandler = std::move(handler);
}

void PhysicsWorld::Reset()
{
    m_Accumulator = 0.0f;
    m_ContactPairs.clear();
    m_SleepStates.clear();
    m_SupportedBodies.clear();
    m_RestingContacts.clear();
}

PhysicsWorld::SleepPose PhysicsWorld::CaptureSleepPose(const Entity& entity)
{
    const Transform& t = const_cast<Entity&>(entity).GetTransform();
    SleepPose p;
    p.ID = entity.GetID();
    p.Position = t.Position; p.Scale = t.Scale; p.Rotation = t.Rotation;
    p.Collider = static_cast<int>(entity.Collider); p.Layer = entity.PhysicsLayer;
    p.Mask = entity.PhysicsCollisionMask;
    p.Mass = entity.Mass; p.Friction = entity.Friction; p.Restitution = entity.Restitution;
    p.Active = entity.Active; p.ColliderEnabled = entity.ColliderEnabled;
    p.PhysicsEnabled = entity.PhysicsEnabled; p.Static = entity.IsStatic;
    p.Trigger = entity.IsTrigger; p.Gravity = entity.UseGravity; p.Frozen = entity.FreezeRotation;
    const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
    p.MeshIdentity = mesh.get();
    p.MeshRevision = mesh ? mesh->GetRevision() : 0;
    return p;
}

bool PhysicsWorld::SameSleepPose(const SleepPose& a, const SleepPose& b)
{
    const glm::quat difference = a.Rotation - b.Rotation;
    const glm::quat opposite = a.Rotation + b.Rotation;
    return a.ID == b.ID &&
        PhysicsLengthSquared(PhysicsSubtract(a.Position, b.Position)) < 1e-8f &&
        PhysicsLengthSquared(PhysicsSubtract(a.Scale, b.Scale)) < 1e-8f &&
        std::min(glm::dot(difference, difference), glm::dot(opposite, opposite)) < 1e-8f &&
        a.Collider == b.Collider && a.Layer == b.Layer && a.Mask == b.Mask &&
        a.MeshIdentity == b.MeshIdentity && a.MeshRevision == b.MeshRevision &&
        a.Mass == b.Mass && a.Friction == b.Friction && a.Restitution == b.Restitution &&
        a.Active == b.Active && a.ColliderEnabled == b.ColliderEnabled &&
        a.PhysicsEnabled == b.PhysicsEnabled && a.Static == b.Static &&
        a.Trigger == b.Trigger && a.Gravity == b.Gravity && a.Frozen == b.Frozen;
}

bool PhysicsWorld::IsSleeping(uint64_t id) const
{
    const auto it = m_SleepStates.find(id);
    return it != m_SleepStates.end() && it->second.Sleeping;
}

void PhysicsWorld::WakeBody(uint64_t id)
{
    auto it = m_SleepStates.find(id);
    if (it == m_SleepStates.end()) return;
    it->second.Sleeping = false;
    it->second.QuietTime = 0;
    it->second.Supports.clear();
}

void PhysicsWorld::BeginSleepStep(Scene& scene, bool world2D)
{
    if (world2D != m_SleepWorld2D)
    {
        m_SleepStates.clear();
        m_SleepWorld2D = world2D;
    }
    m_SupportedBodies.clear();
    if (m_SleepStates.empty()) return;
    std::unordered_map<uint64_t, const Entity*> live;
    live.reserve(scene.GetEntities().size());
    for (const Entity& e : scene.GetEntities()) live.emplace(e.GetID(), &e);
    for (auto it = m_SleepStates.begin(); it != m_SleepStates.end(); )
    {
        const auto found = live.find(it->first);
        if (found == live.end() || !found->second->Active || !found->second->PhysicsEnabled ||
            found->second->IsStatic || found->second->IsEditorOnly())
        { it = m_SleepStates.erase(it); continue; }
        SleepState& state = it->second;
        const Entity& body = *found->second;
        if (state.Sleeping)
        {
            bool wake = !SameSleepPose(state.Pose, CaptureSleepPose(body)) ||
                PhysicsLengthSquared(body.Velocity) > 1e-8f ||
                PhysicsLengthSquared(body.AngularVelocity) > 1e-8f;
            for (const SleepPose& support : state.Supports)
            {
                const auto s = live.find(support.ID);
                if (s == live.end() || !SameSleepPose(support, CaptureSleepPose(*s->second)) ||
                    (s->second->PhysicsEnabled && !s->second->IsStatic && !IsSleeping(support.ID)))
                { wake = true; break; }
            }
            if (wake) WakeBody(it->first);
        }
        ++it;
    }
}

void PhysicsWorld::UpdateSleepingContact(Entity& a, Entity& b, const Vector3& normal, float penetration)
{
    if (a.IsTrigger || b.IsTrigger) return;
    if (normal.Y < -0.4f) m_SupportedBodies.insert(a.GetID());
    if (normal.Y > 0.4f) m_SupportedBodies.insert(b.GetID());
    const bool sa = IsSleeping(a.GetID()), sb = IsSleeping(b.GetID());
    if (!sa && !sb) return;
    const Vector3 relative = PhysicsSubtract(b.Velocity, a.Velocity);
    const float speed = std::sqrt(PhysicsLengthSquared(relative)) +
        std::sqrt(PhysicsLengthSquared(a.AngularVelocity)) +
        std::sqrt(PhysicsLengthSquared(b.AngularVelocity));
    if (speed > 0.2f || penetration > 0.01f)
    {
        if (sa && !sb && (penetration > 0.01f || (b.PhysicsEnabled && !b.IsStatic)))
            WakeBody(a.GetID());
        if (sb && !sa && (penetration > 0.01f || (a.PhysicsEnabled && !a.IsStatic)))
            WakeBody(b.GetID());
    }
}

bool PhysicsWorld::GetRestingContact(const Entity& a, const Entity& b, uint64_t key,
                                     Vector3& normal, Vector3& point, float& penetration) const
{
    const auto it = m_RestingContacts.find(key);
    if (it == m_RestingContacts.end()) return false;
    const RestingContact& cached = it->second;
    const bool reversed = cached.A.ID != a.GetID();
    const SleepPose& pa = reversed ? cached.B : cached.A;
    const SleepPose& pb = reversed ? cached.A : cached.B;
    if (!SameSleepPose(pa, CaptureSleepPose(a)) || !SameSleepPose(pb, CaptureSleepPose(b))) return false;
    const bool immA = a.IsStatic || !a.PhysicsEnabled || IsSleeping(a.GetID());
    const bool immB = b.IsStatic || !b.PhysicsEnabled || IsSleeping(b.GetID());
    if (!immA || !immB || (!IsSleeping(a.GetID()) && !IsSleeping(b.GetID()))) return false;
    normal = reversed ? Vector3(-cached.Normal.X, -cached.Normal.Y, -cached.Normal.Z) : cached.Normal;
    point = cached.Point;
    penetration = cached.Penetration;
    return true;
}

void PhysicsWorld::CacheRestingContact(const Entity& a, const Entity& b, uint64_t key,
                                      const Vector3& normal, const Vector3& point, float penetration)
{
    const bool sa = IsSleeping(a.GetID()), sb = IsSleeping(b.GetID());
    if ((!sa && !sb) || !(sa || a.IsStatic || !a.PhysicsEnabled) ||
        !(sb || b.IsStatic || !b.PhysicsEnabled)) return;
    m_RestingContacts[key] = {CaptureSleepPose(a), CaptureSleepPose(b), normal, point, penetration};
}

void PhysicsWorld::EndSleepStep(Scene& scene, float dt)
{
    for (auto it = m_RestingContacts.begin(); it != m_RestingContacts.end(); )
        if (m_ContactPairs.count(it->first) == 0) it = m_RestingContacts.erase(it);
        else ++it;
    constexpr float linearThreshold = 0.05f;
    constexpr float angularThreshold = 0.08f;
    constexpr float quietDuration = 0.75f;
    std::vector<Entity*> ready;
    for (Entity& body : scene.GetEntities())
    {
        if (!body.Active || body.IsEditorOnly() || body.IsFolder || body.IsModel ||
            !body.PhysicsEnabled || body.IsStatic) continue;
        auto it = m_SleepStates.find(body.GetID());
        if (it != m_SleepStates.end() && it->second.Sleeping) continue;
        const bool quiet = PhysicsLengthSquared(body.Velocity) < linearThreshold * linearThreshold &&
            PhysicsLengthSquared(body.AngularVelocity) < angularThreshold * angularThreshold &&
            (!body.UseGravity || m_SupportedBodies.count(body.GetID()) != 0);
        if (!quiet)
        {
            if (it != m_SleepStates.end()) m_SleepStates.erase(it);
            continue;
        }
        SleepState& state = m_SleepStates[body.GetID()];
        state.QuietTime += dt;
        if (state.QuietTime >= quietDuration) ready.push_back(&body);
    }
    if (ready.empty()) return;

    // Build contact adjacency only when a body is actually ready to sleep.
    std::unordered_map<uint64_t, const Entity*> live;
    for (const Entity& e : scene.GetEntities()) live.emplace(e.GetID(), &e);
    std::unordered_map<uint64_t, std::vector<uint64_t>> neighbours;
    for (const auto& [key, pair] : m_ContactPairs)
    {
        (void)key;
        neighbours[pair.first].push_back(pair.second);
        neighbours[pair.second].push_back(pair.first);
    }
    for (Entity* body : ready)
    {
        SleepState& state = m_SleepStates[body->GetID()];
        std::vector<SleepPose> supports;
        bool stable = true;
        const auto adjacent = neighbours.find(body->GetID());
        if (adjacent != neighbours.end())
            for (uint64_t id : adjacent->second)
            {
                const auto found = live.find(id);
                if (found == live.end() || found->second->IsTrigger) continue;
                const Entity& other = *found->second;
                if (other.PhysicsEnabled && !other.IsStatic && !IsSleeping(id))
                { stable = false; break; }
                supports.push_back(CaptureSleepPose(other));
            }
        if (!stable || (body->UseGravity && supports.empty()))
        { state.QuietTime = 0; continue; }
        body->Velocity = Vector3(0, 0, 0);
        body->AngularVelocity = Vector3(0, 0, 0);
        state.Pose = CaptureSleepPose(*body);
        state.Supports = std::move(supports);
        state.Sleeping = true;
    }
}

void PhysicsWorld::EmitCollisionEvent(uint64_t entityA, uint64_t entityB, int eventType,
                                      float cx, float cy, float cz,
                                      float nx, float ny, float nz, float impulse)
{
    if (!m_CollisionEventHandler)
        return;
    m_CollisionEventHandler(entityA, entityB, eventType,
                            cx, cy, cz, nx, ny, nz, impulse);
}

void PhysicsWorld::Update(Scene& scene, bool world2D, float deltaTime)
{
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f || scene.GetEntities().empty())
    {
        return;
    }

    constexpr float fixedTimeStep = 1.0f / 60.0f;
    constexpr float maximumAccumulatedTime = 0.25f;
    m_Accumulator = std::min(
        maximumAccumulatedTime,
        m_Accumulator + deltaTime
    );
    if (m_Accumulator < fixedTimeStep)
        return;

    int stepCount = 0;
    constexpr int maximumStepsPerFrame = 8;

    // Física opera em espaço de mundo: entidades filhas de um Modelo têm o
    // transform achatado antes dos passos e convertido de volta ao final.
    std::vector<PhysicsFlattenedTransform> flattenedTransforms;
    PhysicsFlattenSceneTransforms(scene, flattenedTransforms);

    while (m_Accumulator >= fixedTimeStep && stepCount < maximumStepsPerFrame)
    {
        // Substeps adaptativos reduzem tunneling em corpos rápidos sem
        // obrigar todas as cenas a pagar o custo máximo de CCD.
        int microSteps = 1;
        for (const Entity& entity : scene.GetEntities())
        {
            if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel ||
                !entity.Active || !entity.PhysicsEnabled ||
                entity.IsStatic || !entity.ContinuousCollision)
                continue;
            const Vector3& velocity = entity.Velocity;
            const Vector3 half = PhysicsBoxHalfExtents(entity);
            const float speed = world2D
                ? std::sqrt(velocity.X * velocity.X + velocity.Y * velocity.Y)
                : std::sqrt(velocity.X * velocity.X + velocity.Y * velocity.Y + velocity.Z * velocity.Z);
            const float smallestExtent = std::max(0.005f, world2D
                ? std::min(half.X, half.Y) : std::min({half.X, half.Y, half.Z}));
            const float angularSpeed = world2D ? std::abs(entity.AngularVelocity.Z) : std::sqrt(
                entity.AngularVelocity.X * entity.AngularVelocity.X +
                entity.AngularVelocity.Y * entity.AngularVelocity.Y +
                entity.AngularVelocity.Z * entity.AngularVelocity.Z);
            const float largestExtent = std::sqrt(half.X * half.X + half.Y * half.Y +
                (world2D ? 0.0f : half.Z * half.Z));
            const float sweptDistance =
                (speed + angularSpeed * largestExtent +
                 (entity.UseGravity ? 9.81f * fixedTimeStep : 0.0f)) * fixedTimeStep;
            const float needed = std::clamp(sweptDistance / smallestExtent, 1.0f, 32.0f);
            microSteps = std::max(microSteps, static_cast<int>(std::ceil(needed)));
        }
        const float microTimeStep = fixedTimeStep / static_cast<float>(microSteps);
        if (m_FixedUpdateHandler)
        {
            m_FixedUpdateHandler(fixedTimeStep);
        }
        for (int microStep = 0; microStep < microSteps; ++microStep)
            Step(scene, world2D, microTimeStep);
        m_Accumulator -= fixedTimeStep;
        ++stepCount;
    }

    // Devolve o transform dos filhos de Modelo ao espaço do pai, convertendo o
    // resultado de mundo produzido pelo solver de volta para o local.
    PhysicsRestoreSceneTransforms(scene, flattenedTransforms);

    // Avoid a burst of simulation after the application was suspended.
    if (stepCount == maximumStepsPerFrame && m_Accumulator >= fixedTimeStep)
    {
        m_Accumulator = 0.0f;
    }
}

namespace
{
    struct PhysicsContact
    {
        Vector3 Normal = Vector3(0.0f, 1.0f, 0.0f); // points from A to B
        float Penetration = 0.0f;
        Vector3 Point = Vector3(0.0f, 0.0f, 0.0f);
    };

    // Bound the total position-only correction applied to one body in a
    // substep. Large initial overlaps or a bad contact must not launch a body
    // across the scene. Velocity impulses remain independent of this limit.
    static float PhysicsLimitPositionCorrection(const Entity& entity, float requested,
                                                float& used, bool world2D)
    {
        if (!std::isfinite(requested) || requested <= 0.0f) return 0.0f;
        const Vector3 half = PhysicsBoxHalfExtents(entity);
        const float extent = world2D ? std::min(half.X, half.Y)
                                     : std::min({half.X, half.Y, half.Z});
        const float budget = std::max(0.002f, std::min(0.25f, extent * 0.35f));
        const float allowed = std::min(requested, std::max(0.0f, budget - used));
        used += allowed;
        return allowed;
    }

    struct PhysicsBroadphaseBody
    {
        size_t EntityIndex = 0;
        glm::vec3 Center{ 0.0f };
        float Radius = 0.0f;
        float MinX = 0.0f;
        float MaxX = 0.0f;
        bool IsStatic = false;
    };

    struct PhysicsCandidatePair
    {
        size_t A = 0;
        size_t B = 0;
    };

    static float PhysicsDot(const Vector3& a, const Vector3& b)
    {
        return a.X * b.X + a.Y * b.Y + a.Z * b.Z;
    }

    static Vector3 PhysicsAddScaled(
        const Vector3& value,
        const Vector3& direction,
        float scale)
    {
        return Vector3(
            value.X + direction.X * scale,
            value.Y + direction.Y * scale,
            value.Z + direction.Z * scale
        );
    }

    static Vector3 PhysicsSubtract(const Vector3& a, const Vector3& b)
    {
        return Vector3(a.X - b.X, a.Y - b.Y, a.Z - b.Z);
    }

    static float PhysicsLengthSquared(const Vector3& value)
    {
        return PhysicsDot(value, value);
    }

    static uint64_t PhysicsPairKey(uint64_t first, uint64_t second)
    {
        if (first > second)
            std::swap(first, second);
        return first ^ (second + 0x9e3779b97f4a7c15ULL +
                        (first << 6) + (first >> 2));
    }

    static bool PhysicsLayersAllowCollision(const Entity& a, const Entity& b)
    {
        const uint32_t layerA = 1u << static_cast<uint32_t>(std::clamp(a.PhysicsLayer, 0, 31));
        const uint32_t layerB = 1u << static_cast<uint32_t>(std::clamp(b.PhysicsLayer, 0, 31));
        return (a.PhysicsCollisionMask & layerB) != 0u &&
               (b.PhysicsCollisionMask & layerA) != 0u;
    }

    static Vector3 PhysicsNormalizeOr(
        const Vector3& value,
        const Vector3& fallback)
    {
        const float lengthSquared = PhysicsLengthSquared(value);
        if (lengthSquared <= 0.000001f)
        {
            return fallback;
        }

        const float inverseLength = 1.0f / std::sqrt(lengthSquared);
        return Vector3(
            value.X * inverseLength,
            value.Y * inverseLength,
            value.Z * inverseLength
        );
    }

    static Vector3 PhysicsCross(const Vector3& a, const Vector3& b)
    {
        return Vector3(
            a.Y * b.Z - a.Z * b.Y,
            a.Z * b.X - a.X * b.Z,
            a.X * b.Y - a.Y * b.X);
    }

    static glm::vec3 PhysicsToGlm(const Vector3& value)
    {
        return glm::vec3(value.X, value.Y, value.Z);
    }

    static Vector3 PhysicsFromGlm(const glm::vec3& value)
    {
        return Vector3(value.x, value.y, value.z);
    }

    static Vector3 PhysicsAbsoluteScale(const Entity& entity)
    {
        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        return Vector3(
            std::abs(transform.Scale.X),
            std::abs(transform.Scale.Y),
            std::abs(transform.Scale.Z)
        );
    }

    static glm::vec3 PhysicsColliderLocalHalfExtents(const Entity& entity)
    {
        if (entity.Collider == Entity::ColliderShape::Mesh ||
            entity.Collider == Entity::ColliderShape::ConvexMesh ||
            entity.Collider == Entity::ColliderShape::SmartMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry())
                return mesh->GetBoundingHalfExtents();
        }

        // Dimensões locais compatíveis com MeshFactory: esfera/cilindro/cone
        // têm diâmetro 1; a cápsula tem raio .5 e centros das tampas em +/- .5.
        switch (entity.Collider)
        {
        case Entity::ColliderShape::Capsule: return glm::vec3(0.5f, 1.0f, 0.5f);
        case Entity::ColliderShape::Sphere:
        case Entity::ColliderShape::Cylinder:
        case Entity::ColliderShape::Cone:
        case Entity::ColliderShape::Box:
        case Entity::ColliderShape::Mesh:
        default: return glm::vec3(0.5f);
        }
    }

    static Vector3 PhysicsBoxHalfExtents(const Entity& entity)
    {
        const Vector3 scale = PhysicsAbsoluteScale(entity);
        const glm::vec3 localHalf = PhysicsColliderLocalHalfExtents(entity);
        return Vector3(
            std::max(0.005f, scale.X * localHalf.x),
            std::max(0.005f, scale.Y * localHalf.y),
            std::max(0.005f, scale.Z * localHalf.z));
    }

    static Vector3 PhysicsShapeCenterWorld(const Entity& entity)
    {
        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        glm::vec3 localCenter(0.0f);
        if (entity.Collider == Entity::ColliderShape::Mesh ||
            entity.Collider == Entity::ColliderShape::ConvexMesh ||
            entity.Collider == Entity::ColliderShape::SmartMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry())
                localCenter = mesh->GetBoundingCenter();
        }
        const glm::vec3 signedScale(
            transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
        return PhysicsFromGlm(
            PhysicsToGlm(transform.Position) +
            glm::normalize(transform.Rotation) * (localCenter * signedScale));
    }

    // Uniform-density mass center. Meshes use their bounds center until a
    // volume-integrated mass property is available.
    static Vector3 PhysicsMassCenterWorld(const Entity& entity)
    {
        Vector3 center = PhysicsShapeCenterWorld(entity);
        if (entity.Collider == Entity::ColliderShape::Cone)
        {
            const Transform& transform = const_cast<Entity&>(entity).GetTransform();
            const Vector3 half = PhysicsBoxHalfExtents(entity);
            const glm::vec3 offset = glm::normalize(transform.Rotation) *
                glm::vec3(0.0f, -half.Y * 0.5f, 0.0f);
            center = PhysicsAddScaled(center, PhysicsFromGlm(offset), 1.0f);
        }
        return center;
    }

    // Sweep a translating box against static boxes using the separating
    // axes of both oriented boxes. This catches crossings between samples.
    // Rotation is held at the end-of-step orientation during the sweep.
    static void PhysicsSweepStaticBoxes(std::vector<Entity>& entities, float dt, bool world2D)
    {
        for (Entity& body : entities)
        {
            if (!body.Active || body.IsEditorOnly() || body.IsFolder || body.IsModel ||
                !body.PhysicsEnabled || body.IsStatic || !body.ColliderEnabled ||
                !body.ContinuousCollision || body.IsTrigger ||
                body.Collider != Entity::ColliderShape::Box) continue;
            const glm::vec3 motion(body.Velocity.X * dt, body.Velocity.Y * dt,
                                   world2D ? 0.0f : body.Velocity.Z * dt);
            const float travel = glm::length(motion);
            const Vector3 bh = PhysicsBoxHalfExtents(body);
            const float smallest = world2D ? std::min(bh.X, bh.Y) :
                                             std::min({bh.X, bh.Y, bh.Z});
            if (!std::isfinite(travel) || travel <= smallest * 0.5f) continue;
            const glm::vec3 end = PhysicsToGlm(PhysicsShapeCenterWorld(body));
            const glm::vec3 start = end - motion;
            const glm::mat3 bodyAxes = glm::mat3_cast(glm::normalize(body.GetTransform().Rotation));
            const glm::vec3 bodyHalf(bh.X, bh.Y, bh.Z);
            float earliest = 1.0f;
            for (const Entity& wall : entities)
            {
                if (&wall == &body || !wall.Active || wall.IsEditorOnly() || wall.IsFolder ||
                    wall.IsModel || !wall.ColliderEnabled || wall.IsTrigger ||
                    (!wall.IsStatic && wall.PhysicsEnabled) ||
                    wall.Collider != Entity::ColliderShape::Box ||
                    !PhysicsLayersAllowCollision(body, wall)) continue;
                const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(wall));
                const glm::mat3 wallAxes = glm::mat3_cast(glm::normalize(
                    const_cast<Entity&>(wall).GetTransform().Rotation));
                const Vector3 wh = PhysicsBoxHalfExtents(wall);
                const glm::vec3 wallHalf(wh.X, wh.Y, wh.Z);
                float enter = 0.0f, leave = 1.0f;
                bool initiallyInside = true;
                auto axisTest = [&](glm::vec3 axis)
                {
                    const float len2 = glm::dot(axis, axis);
                    if (len2 < 1e-8f) return true;
                    axis /= std::sqrt(len2);
                    float radius = 0.0f;
                    for (int i = 0; i < (world2D ? 2 : 3); ++i)
                        radius += bodyHalf[i] * std::abs(glm::dot(bodyAxes[i], axis)) +
                                  wallHalf[i] * std::abs(glm::dot(wallAxes[i], axis));
                    const float p = glm::dot(start - center, axis);
                    const float v = glm::dot(motion, axis);
                    if (std::abs(p) >= radius) initiallyInside = false;
                    if (std::abs(v) < 1e-8f) return std::abs(p) < radius;
                    float t0 = (-radius - p) / v, t1 = (radius - p) / v;
                    if (t0 > t1) std::swap(t0, t1);
                    enter = std::max(enter, t0);
                    leave = std::min(leave, t1);
                    return enter <= leave;
                };
                bool hit = true;
                const int axes = world2D ? 2 : 3;
                for (int i = 0; i < axes && hit; ++i)
                    hit = axisTest(bodyAxes[i]) && axisTest(wallAxes[i]);
                if (!world2D)
                    for (int i = 0; i < 3 && hit; ++i)
                        for (int j = 0; j < 3 && hit; ++j)
                            hit = axisTest(glm::cross(bodyAxes[i], wallAxes[j]));
                if (hit && !initiallyInside && enter > 0.0f && enter < earliest && leave >= enter)
                    earliest = enter;
            }
            if (earliest < 1.0f)
            {
                // Leave a tiny overlap so the ordinary contact solver can
                // apply restitution and friction at the impact.
                const float t = std::min(1.0f, earliest + std::min(0.0005f / travel, 0.001f));
                body.GetTransform().Position = PhysicsAddScaled(
                    body.GetTransform().Position, PhysicsFromGlm(motion), t - 1.0f);
            }
        }
    }

    static float PhysicsSphereRadius(const Entity& entity)
    {
        // Raio de bounding sphere para broadphase, calculado pela geometria do
        // collider (PickingRadius é de seleção/editor, não escala física).
        const Vector3 half = PhysicsBoxHalfExtents(entity);
        return std::max(0.005f, std::sqrt(
            half.X * half.X + half.Y * half.Y + half.Z * half.Z));
    }

    static bool PhysicsUsesBoxProxy(const Entity& entity)
    {
        return entity.Collider == Entity::ColliderShape::Box ||
               entity.Collider == Entity::ColliderShape::Mesh;
    }

    static glm::vec3 PhysicsColliderSupportLocal(
        const Entity& entity,
        const glm::vec3& direction)
    {
        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        const glm::vec3 scale(
            std::abs(transform.Scale.X),
            std::abs(transform.Scale.Y),
            std::abs(transform.Scale.Z));
        if (entity.Collider == Entity::ColliderShape::ConvexMesh ||
            entity.Collider == Entity::ColliderShape::SmartMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            const auto& collisionVertices = PhysicsUniqueMeshVertices(mesh);
            if (!collisionVertices.empty())
            {
                const glm::vec3 signedScale(
                    transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
                const glm::vec3 d = glm::dot(direction, direction) > 0.0000001f
                    ? glm::normalize(direction) : glm::vec3(1.0f, 0.0f, 0.0f);
                glm::vec3 bestPoint(0.0f);
                float bestProjection = -std::numeric_limits<float>::max();
                for (const glm::vec3& vertex : collisionVertices)
                {
                    const glm::vec3 point = vertex * signedScale;
                    const float projection = glm::dot(point, d);
                    if (projection > bestProjection)
                    {
                        bestProjection = projection;
                        bestPoint = point;
                    }
                }
                return bestPoint;
            }
        }
        const glm::vec3 localHalf = PhysicsColliderLocalHalfExtents(entity);
        const glm::vec3 half = glm::max(localHalf * scale, glm::vec3(0.005f));
        const float directionLength = glm::length(direction);
        const glm::vec3 d = directionLength > 0.000001f
            ? direction / directionLength : glm::vec3(1.0f, 0.0f, 0.0f);

        if (entity.Collider == Entity::ColliderShape::Sphere)
        {
            // Ellipsoide de suporte exato para escala não uniforme; a esfera
            // padrão continua tendo raio local .5, igual à malha visível.
            const glm::vec3 radii = half;
            const glm::vec3 weighted = radii * radii * d;
            const float denominator = std::sqrt(std::max(
                0.0000001f, glm::dot(weighted, d)));
            return weighted / denominator;
        }

        if (entity.Collider == Entity::ColliderShape::Capsule)
        {
            const float capRadiusLocal = std::min(localHalf.x, localHalf.z);
            const float segmentHalf = std::max(
                0.0f, (localHalf.y - capRadiusLocal) * scale.y);
            const glm::vec3 radii(
                std::max(0.005f, localHalf.x * scale.x),
                std::max(0.005f, capRadiusLocal * scale.y),
                std::max(0.005f, localHalf.z * scale.z));
            const glm::vec3 weighted = radii * radii * d;
            const float denominator = std::sqrt(std::max(
                0.0000001f, glm::dot(weighted, d)));
            glm::vec3 point = weighted / denominator;
            point.y += d.y >= 0.0f ? segmentHalf : -segmentHalf;
            return point;
        }

        if (entity.Collider == Entity::ColliderShape::Cylinder)
        {
            const float radiusX = half.x;
            const float radiusZ = half.z;
            const float denominator = std::sqrt(
                radiusX * radiusX * d.x * d.x +
                radiusZ * radiusZ * d.z * d.z);
            return glm::vec3(
                denominator > 0.000001f ? radiusX * radiusX * d.x / denominator : 0.0f,
                d.y >= 0.0f ? half.y : -half.y,
                denominator > 0.000001f ? radiusZ * radiusZ * d.z / denominator : 0.0f);
        }

        if (entity.Collider == Entity::ColliderShape::Cone)
        {
            const float baseSupport = std::sqrt(
                half.x * half.x * d.x * d.x + half.z * half.z * d.z * d.z) -
                half.y * d.y;
            const float apexSupport = half.y * d.y;
            if (apexSupport >= baseSupport)
                return glm::vec3(0.0f, half.y, 0.0f);
            const float radialLength = std::sqrt(
                half.x * half.x * d.x * d.x + half.z * half.z * d.z * d.z);
            return glm::vec3(
                radialLength > 0.000001f ? half.x * half.x * d.x / radialLength : 0.0f,
                -half.y,
                radialLength > 0.000001f ? half.z * half.z * d.z / radialLength : 0.0f);
        }

        // Box e Mesh usam proxy AABB orientado: o Mesh mantém dimensões e
        // centro local da geometria, mas ainda não é uma malha triangular.
        return glm::vec3(
            d.x >= 0.0f ? half.x : -half.x,
            d.y >= 0.0f ? half.y : -half.y,
            d.z >= 0.0f ? half.z : -half.z);
    }

    static Vector3 PhysicsColliderSupport(
        const Entity& entity,
        const Vector3& direction)
    {
        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        const glm::quat rotation = glm::normalize(transform.Rotation);
        const glm::vec3 worldDirection = PhysicsToGlm(direction);
        const glm::vec3 localDirection = glm::inverse(rotation) * worldDirection;
        glm::vec3 localPoint = PhysicsColliderSupportLocal(entity, localDirection);
        if (entity.Collider == Entity::ColliderShape::Mesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry())
                localPoint += mesh->GetBoundingCenter() * glm::vec3(
                    transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
        }
        localPoint = rotation * localPoint;
        return PhysicsFromGlm(PhysicsToGlm(transform.Position) + localPoint);
    }

    // Retorna o centro do recurso de suporte (face/aresta) de colliders
    // poliedrais. Um único vértice extremo cria torque artificial em choques
    // frontais simétricos; para primitivas curvas, o suporte continua pontual.
    static Vector3 PhysicsColliderSupportFeatureCenter(
        const Entity& entity,
        const Vector3& direction)
    {
        if (entity.Collider != Entity::ColliderShape::Box &&
            entity.Collider != Entity::ColliderShape::Mesh &&
            entity.Collider != Entity::ColliderShape::ConvexMesh &&
            entity.Collider != Entity::ColliderShape::SmartMesh)
            return PhysicsColliderSupport(entity, direction);

        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        const glm::quat rotation = glm::normalize(transform.Rotation);
        const glm::vec3 signedScale(
            transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
        const glm::vec3 localDirection = glm::inverse(rotation) *
            PhysicsToGlm(direction);
        const glm::vec3 scaledDirection = localDirection * signedScale;
        glm::vec3 localPoint(0.0f);

        if (entity.Collider == Entity::ColliderShape::ConvexMesh ||
            entity.Collider == Entity::ColliderShape::SmartMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            const auto& collisionVertices = PhysicsUniqueMeshVertices(mesh);
            if (collisionVertices.empty())
                return PhysicsColliderSupport(entity, direction);

            float maximumProjection = -std::numeric_limits<float>::max();
            for (const glm::vec3& vertex : collisionVertices)
                maximumProjection = std::max(maximumProjection, glm::dot(vertex, scaledDirection));

            const float tolerance = 0.0001f * std::max(1.0f, std::abs(maximumProjection));
            glm::vec3 featureCenter(0.0f);
            size_t featureCount = 0;
            for (const glm::vec3& vertex : collisionVertices)
            {
                if (maximumProjection - glm::dot(vertex, scaledDirection) <= tolerance)
                {
                    featureCenter += vertex * signedScale;
                    ++featureCount;
                }
            }
            if (featureCount == 0)
                return PhysicsColliderSupport(entity, direction);
            localPoint = featureCenter / static_cast<float>(featureCount);
        }
        else
        {
            const glm::vec3 half = PhysicsColliderLocalHalfExtents(entity);
            for (int axis = 0; axis < 3; ++axis)
                localPoint[axis] = std::abs(scaledDirection[axis]) < 0.00001f
                    ? 0.0f
                    : (scaledDirection[axis] > 0.0f ? half[axis] : -half[axis]) *
                        signedScale[axis];
            if (entity.Collider == Entity::ColliderShape::Mesh)
            {
                const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
                if (mesh && mesh->HasCpuGeometry())
                    localPoint += mesh->GetBoundingCenter() * signedScale;
            }
        }

        return PhysicsFromGlm(PhysicsToGlm(transform.Position) + rotation * localPoint);
    }

    struct PhysicsMinkowskiPoint
    {
        glm::vec3 Point{ 0.0f };
        glm::vec3 PointA{ 0.0f };
        glm::vec3 PointB{ 0.0f };
    };

    static PhysicsMinkowskiPoint PhysicsMinkowskiSupport(
        const Entity& a,
        const Entity& b,
        const glm::vec3& direction)
    {
        const Vector3 supportA = PhysicsColliderSupport(a, PhysicsFromGlm(direction));
        const Vector3 supportB = PhysicsColliderSupport(b, PhysicsFromGlm(-direction));
        const glm::vec3 pointA = PhysicsToGlm(supportA);
        const glm::vec3 pointB = PhysicsToGlm(supportB);
        return { pointA - pointB, pointA, pointB };
    }

    static glm::vec3 PhysicsTripleCross(
        const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
    {
        return glm::cross(glm::cross(a, b), c);
    }

    static bool PhysicsUpdateSimplex(
        std::vector<PhysicsMinkowskiPoint>& simplex,
        glm::vec3& direction)
    {
        const glm::vec3 origin(0.0f);
        const PhysicsMinkowskiPoint pointA = simplex.back();
        const glm::vec3 a = pointA.Point;
        const glm::vec3 ao = origin - a;

        if (simplex.size() == 2)
        {
            const PhysicsMinkowskiPoint pointB = simplex[0];
            const glm::vec3 ab = pointB.Point - a;
            if (glm::dot(ab, ao) > 0.0f)
            {
                direction = PhysicsTripleCross(ab, ao, ab);
                if (glm::dot(direction, direction) < 0.0000001f)
                    direction = glm::cross(ab, glm::vec3(1.0f, 0.0f, 0.0f));
                if (glm::dot(direction, direction) < 0.0000001f)
                    direction = glm::cross(ab, glm::vec3(0.0f, 1.0f, 0.0f));
            }
            else
            {
                simplex = { pointA };
                direction = ao;
            }
            return false;
        }

        if (simplex.size() == 3)
        {
            const PhysicsMinkowskiPoint pointB = simplex[1];
            const PhysicsMinkowskiPoint pointC = simplex[0];
            const glm::vec3 ab = pointB.Point - a;
            const glm::vec3 ac = pointC.Point - a;
            const glm::vec3 abc = glm::cross(ab, ac);

            const glm::vec3 outsideAB = glm::cross(abc, ab);
            if (glm::dot(outsideAB, ao) > 0.0f)
            {
                if (glm::dot(ab, ao) > 0.0f)
                {
                    simplex = { pointB, pointA };
                    direction = PhysicsTripleCross(ab, ao, ab);
                }
                else
                {
                    simplex = { pointA };
                    direction = ao;
                }
                return false;
            }

            const glm::vec3 outsideAC = glm::cross(ac, abc);
            if (glm::dot(outsideAC, ao) > 0.0f)
            {
                if (glm::dot(ac, ao) > 0.0f)
                {
                    simplex = { pointC, pointA };
                    direction = PhysicsTripleCross(ac, ao, ac);
                }
                else
                {
                    simplex = { pointA };
                    direction = ao;
                }
                return false;
            }

            if (glm::dot(abc, ao) > 0.0f)
                direction = abc;
            else
            {
                simplex = { pointB, pointC, pointA };
                direction = -abc;
            }
            return false;
        }

        if (simplex.size() >= 4)
        {
            const PhysicsMinkowskiPoint pointB = simplex[2];
            const PhysicsMinkowskiPoint pointC = simplex[1];
            const PhysicsMinkowskiPoint pointD = simplex[0];
            const glm::vec3 ab = pointB.Point - a;
            const glm::vec3 ac = pointC.Point - a;
            const glm::vec3 ad = pointD.Point - a;

            glm::vec3 abc = glm::cross(ab, ac);
            if (glm::dot(abc, ad) > 0.0f) abc = -abc;
            if (glm::dot(abc, ao) > 0.000001f)
            {
                simplex = { pointC, pointB, pointA };
                direction = abc;
                return false;
            }

            glm::vec3 acd = glm::cross(ac, ad);
            if (glm::dot(acd, ab) > 0.0f) acd = -acd;
            if (glm::dot(acd, ao) > 0.000001f)
            {
                simplex = { pointD, pointC, pointA };
                direction = acd;
                return false;
            }

            glm::vec3 adb = glm::cross(ad, ab);
            if (glm::dot(adb, ac) > 0.0f) adb = -adb;
            if (glm::dot(adb, ao) > 0.000001f)
            {
                simplex = { pointB, pointD, pointA };
                direction = adb;
                return false;
            }
            return true;
        }

        direction = ao;
        return false;
    }

    struct PhysicsEpaFace
    {
        int A = 0;
        int B = 0;
        int C = 0;
        glm::vec3 Normal{ 0.0f, 1.0f, 0.0f };
        float Distance = 0.0f;
    };

    static bool PhysicsMakeEpaFace(
        const std::vector<PhysicsMinkowskiPoint>& vertices,
        int a, int b, int c,
        PhysicsEpaFace& face)
    {
        glm::vec3 normal = glm::cross(
            vertices[b].Point - vertices[a].Point,
            vertices[c].Point - vertices[a].Point);
        const float lengthSquared = glm::dot(normal, normal);
        if (lengthSquared < 0.0000001f)
            return false;
        normal /= std::sqrt(lengthSquared);
        float distance = glm::dot(normal, vertices[a].Point);
        if (distance < 0.0f)
        {
            std::swap(b, c);
            normal = -normal;
            distance = -distance;
        }
        face = { a, b, c, normal, distance };
        return true;
    }

    template <typename SupportFunction>
    static bool PhysicsEpaContact(
        SupportFunction&& supportFunction,
        const glm::vec3& centerDelta,
        std::vector<PhysicsMinkowskiPoint> vertices,
        PhysicsContact& contact)
    {
        if (vertices.size() != 4)
            return false;

        std::vector<PhysicsEpaFace> faces;
        faces.reserve(64);
        PhysicsEpaFace face;
        const int initialFaces[4][3] = {
            { 0, 1, 2 }, { 0, 3, 1 }, { 0, 2, 3 }, { 1, 3, 2 }
        };
        for (const auto& indices : initialFaces)
            if (PhysicsMakeEpaFace(vertices, indices[0], indices[1], indices[2], face))
                faces.push_back(face);

        auto finishFace = [&](const PhysicsEpaFace& nearest)
        {
            glm::vec3 normal = nearest.Normal;
            if (glm::dot(normal, centerDelta) < 0.0f)
                normal = -normal;
            contact.Normal = PhysicsFromGlm(normal);
            contact.Penetration = std::max(0.0f, nearest.Distance);

            const glm::vec3 target = nearest.Normal * nearest.Distance;
            const glm::vec3 p0 = vertices[nearest.A].Point;
            const glm::vec3 e0 = vertices[nearest.B].Point - p0;
            const glm::vec3 e1 = vertices[nearest.C].Point - p0;
            const glm::vec3 v = target - p0;
            const float d00 = glm::dot(e0, e0);
            const float d01 = glm::dot(e0, e1);
            const float d11 = glm::dot(e1, e1);
            const float d20 = glm::dot(v, e0);
            const float d21 = glm::dot(v, e1);
            const float denom = d00 * d11 - d01 * d01;
            float wb = 1.0f / 3.0f;
            float wc = 1.0f / 3.0f;
            if (std::abs(denom) > 0.0000001f)
            {
                wb = (d11 * d20 - d01 * d21) / denom;
                wc = (d00 * d21 - d01 * d20) / denom;
            }
            float wa = 1.0f - wb - wc;
            wa = std::max(0.0f, wa);
            wb = std::max(0.0f, wb);
            wc = std::max(0.0f, wc);
            const float weightSum = std::max(0.000001f, wa + wb + wc);
            wa /= weightSum; wb /= weightSum; wc /= weightSum;
            const glm::vec3 pointA = vertices[nearest.A].PointA * wa +
                vertices[nearest.B].PointA * wb + vertices[nearest.C].PointA * wc;
            const glm::vec3 pointB = vertices[nearest.A].PointB * wa +
                vertices[nearest.B].PointB * wb + vertices[nearest.C].PointB * wc;
            contact.Point = PhysicsFromGlm((pointA + pointB) * 0.5f);
        };

        if (faces.empty())
            return false;

        for (int iteration = 0; iteration < 48; ++iteration)
        {
            const auto nearestIt = std::min_element(faces.begin(), faces.end(),
                [](const PhysicsEpaFace& left, const PhysicsEpaFace& right)
                { return left.Distance < right.Distance; });
            const PhysicsEpaFace nearest = *nearestIt;
            const PhysicsMinkowskiPoint support = supportFunction(nearest.Normal);
            const float supportDistance = glm::dot(support.Point, nearest.Normal);
            if (supportDistance - nearest.Distance < 0.0005f || vertices.size() >= 96)
            {
                finishFace(nearest);
                return true;
            }

            const int newIndex = static_cast<int>(vertices.size());
            vertices.push_back(support);
            struct Edge { int A; int B; };
            std::vector<Edge> boundary;
            auto addBoundaryEdge = [&](int edgeA, int edgeB)
            {
                const auto reverse = std::find_if(boundary.begin(), boundary.end(),
                    [&](const Edge& edge) { return edge.A == edgeB && edge.B == edgeA; });
                if (reverse != boundary.end())
                    boundary.erase(reverse);
                else
                    boundary.push_back({ edgeA, edgeB });
            };

            faces.erase(std::remove_if(faces.begin(), faces.end(), [&](const PhysicsEpaFace& current)
            {
                if (glm::dot(current.Normal,
                        support.Point - vertices[current.A].Point) <= 0.00001f)
                    return false;
                addBoundaryEdge(current.A, current.B);
                addBoundaryEdge(current.B, current.C);
                addBoundaryEdge(current.C, current.A);
                return true;
            }), faces.end());

            for (const Edge& edge : boundary)
                if (PhysicsMakeEpaFace(vertices, edge.A, edge.B, newIndex, face))
                    faces.push_back(face);
            if (faces.empty())
                break;
        }

        if (!faces.empty())
        {
            const PhysicsEpaFace nearest = *std::min_element(faces.begin(), faces.end(),
                [](const PhysicsEpaFace& left, const PhysicsEpaFace& right)
                { return left.Distance < right.Distance; });
            finishFace(nearest);
            return true;
        }
        return false;
    }

    static bool PhysicsBoxBox(
        const Entity& a,
        const Entity& b,
        PhysicsContact& contact);

    static bool PhysicsSupportAxisFallback(
        const Entity& a, const Entity& b, PhysicsContact& contact)
    {
        std::vector<glm::vec3> axes;
        axes.reserve(128);
        auto addAxis = [&](glm::vec3 axis)
        {
            const float length2 = glm::dot(axis, axis);
            if (length2 < 1e-9f) return;
            axis /= std::sqrt(length2);
            for (const glm::vec3& existing : axes)
                if (std::abs(glm::dot(existing, axis)) > 0.9998f)
                    return;
            axes.push_back(axis);
        };
        const glm::vec3 centerDelta = PhysicsToGlm(PhysicsShapeCenterWorld(b)) -
                                      PhysicsToGlm(PhysicsShapeCenterWorld(a));
        addAxis(centerDelta);

        auto addShapeAxes = [&](const Entity& entity)
        {
            const Transform& transform = const_cast<Entity&>(entity).GetTransform();
            const glm::mat3 rotation = glm::mat3_cast(glm::normalize(transform.Rotation));
            for (int i = 0; i < 3; ++i) addAxis(rotation[i]);
            if (entity.Collider != Entity::ColliderShape::ConvexMesh &&
                entity.Collider != Entity::ColliderShape::SmartMesh)
                return;
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (!mesh || !mesh->HasCpuGeometry() || mesh->GetPrimitiveType() != GL_TRIANGLES)
                return;
            const auto& vertices = mesh->GetVertices();
            const size_t count = std::min<size_t>(mesh->GetVertexCount(), vertices.size());
            const glm::vec3 scale(transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
            for (size_t i = 0; i + 2 < count; i += 3)
            {
                const glm::vec3 p0 = glm::vec3(vertices[i].X, vertices[i].Y, vertices[i].Z) * scale;
                const glm::vec3 p1 = glm::vec3(vertices[i + 1].X, vertices[i + 1].Y, vertices[i + 1].Z) * scale;
                const glm::vec3 p2 = glm::vec3(vertices[i + 2].X, vertices[i + 2].Y, vertices[i + 2].Z) * scale;
                addAxis(rotation * glm::cross(p1 - p0, p2 - p0));
                // Box/mesh edge cross axes keep the fallback aligned with the
                // actual mesh silhouette instead of its enclosing AABB.
                addAxis(rotation * (p1 - p0));
                addAxis(rotation * (p2 - p1));
                addAxis(rotation * (p0 - p2));
            }
        };
        addShapeAxes(a);
        const size_t axesFromA = axes.size();
        addShapeAxes(b);
        const size_t axesFromB = axes.size();
        for (size_t i = 0; i < axesFromA; ++i)
            for (size_t j = axesFromA; j < axesFromB; ++j)
                addAxis(glm::cross(axes[i], axes[j]));

        bool found = false;
        float minimumOverlap = std::numeric_limits<float>::max();
        glm::vec3 bestNormal(0.0f, 1.0f, 0.0f);
        for (glm::vec3 axis : axes)
        {
            const float minA = glm::dot(PhysicsToGlm(PhysicsColliderSupport(a, PhysicsFromGlm(-axis))), axis);
            const float maxA = glm::dot(PhysicsToGlm(PhysicsColliderSupport(a, PhysicsFromGlm(axis))), axis);
            const float minB = glm::dot(PhysicsToGlm(PhysicsColliderSupport(b, PhysicsFromGlm(-axis))), axis);
            const float maxB = glm::dot(PhysicsToGlm(PhysicsColliderSupport(b, PhysicsFromGlm(axis))), axis);
            const float overlap = std::min(maxA, maxB) - std::max(minA, minB);
            if (!std::isfinite(overlap) || overlap <= 0.00001f)
                return false;
            if (overlap < minimumOverlap)
            {
                minimumOverlap = overlap;
                bestNormal = glm::dot(axis, centerDelta) >= 0.0f ? axis : -axis;
                found = true;
            }
        }
        if (!found) return false;
        contact.Normal = PhysicsFromGlm(bestNormal);
        contact.Penetration = minimumOverlap;
        const Vector3 featureA = PhysicsColliderSupportFeatureCenter(a, contact.Normal);
        const Vector3 featureB = PhysicsColliderSupportFeatureCenter(
            b, PhysicsFromGlm(-bestNormal));
        contact.Point = PhysicsFromGlm(
            (PhysicsToGlm(featureA) + PhysicsToGlm(featureB)) * 0.5f);
        return true;
    }

    template <typename SupportFunction>
    static bool PhysicsGjkEpaContact(
        SupportFunction&& supportFunction,
        const glm::vec3& centerDelta,
        PhysicsContact& contact,
        bool* intersectionConfirmedOut = nullptr)
    {
        glm::vec3 direction = centerDelta;
        if (glm::dot(direction, direction) < 0.000001f)
            direction = glm::vec3(1.0f, 0.0f, 0.0f);

        bool intersectionConfirmed = false;
        std::vector<PhysicsMinkowskiPoint> simplex;
        simplex.reserve(4);
        simplex.push_back(supportFunction(direction));
        direction = -simplex.back().Point;
        for (int iteration = 0; iteration < 40; ++iteration)
        {
            const float directionLengthSquared = glm::dot(direction, direction);
            if (directionLengthSquared < 0.0000001f)
                direction = glm::vec3(0.0f, 1.0f, 0.0f);
            else
                direction /= std::sqrt(directionLengthSquared);
            const PhysicsMinkowskiPoint point = supportFunction(direction);
            if (glm::dot(point.Point, direction) < -0.00001f)
                return false;
            simplex.push_back(point);
            if (PhysicsUpdateSimplex(simplex, direction))
            {
                intersectionConfirmed = true;
                if (intersectionConfirmedOut) *intersectionConfirmedOut = true;
                if (PhysicsEpaContact(supportFunction, centerDelta, simplex, contact))
                    return true;
                // GJK confirmou interseção, mas o EPA pode degenerar em
                // contatos coplanares; cai no SAT de contingência abaixo.
                break;
            }
        }

        // A bounding-box overlap alone cannot prove a convex collision.
        // Leave unresolved pairs to the caller's narrow-phase fallback.
        return false;
    }

    static bool PhysicsConvexContact(
        const Entity& a,
        const Entity& b,
        PhysicsContact& contact)
    {
        const glm::vec3 centerDelta = PhysicsToGlm(PhysicsShapeCenterWorld(b)) -
                                      PhysicsToGlm(PhysicsShapeCenterWorld(a));
        auto support = [&](const glm::vec3& direction)
        {
            return PhysicsMinkowskiSupport(a, b, direction);
        };
        bool intersectionConfirmed = false;
        if (PhysicsGjkEpaContact(support, centerDelta, contact, &intersectionConfirmed)) return true;
        // GJK can fail before closing a simplex for mixed smooth/polyhedral
        // pairs. Test projections of the actual support shapes over candidate
        // separating axes; never infer a contact from enclosing bounds alone.
        (void)intersectionConfirmed;
        return PhysicsSupportAxisFallback(a, b, contact);
    }

    static bool PhysicsBoxBox(
        const Entity& a,
        const Entity& b,
        PhysicsContact& contact)
    {
        struct OBB
        {
            glm::vec3 Center{ 0.0f };
            glm::vec3 Axis[3] = {
                glm::vec3(1.0f, 0.0f, 0.0f),
                glm::vec3(0.0f, 1.0f, 0.0f),
                glm::vec3(0.0f, 0.0f, 1.0f)
            };
            glm::vec3 Extents{ 0.5f };
        };

        auto makeOBB = [](const Entity& entity)
        {
            OBB result;
            const Transform& transform = const_cast<Entity&>(entity).GetTransform();
            result.Center = PhysicsToGlm(PhysicsShapeCenterWorld(entity));
            const glm::mat3 rotation = glm::mat3_cast(transform.Rotation);
            for (int axis = 0; axis < 3; ++axis)
                result.Axis[axis] = glm::normalize(rotation[axis]);
            const Vector3 extents = PhysicsBoxHalfExtents(entity);
            result.Extents = glm::vec3(extents.X, extents.Y, extents.Z);
            return result;
        };

        const OBB boxA = makeOBB(a);
        const OBB boxB = makeOBB(b);
        const glm::vec3 between = boxB.Center - boxA.Center;
        float minimumOverlap = std::numeric_limits<float>::max();
        glm::vec3 bestAxis(0.0f, 1.0f, 0.0f);

        auto testAxis = [&](const glm::vec3& candidate) -> bool
        {
            const float lengthSquared = glm::dot(candidate, candidate);
            if (lengthSquared < 0.000001f)
                return true;
            const glm::vec3 axis = candidate / std::sqrt(lengthSquared);
            float radiusA = 0.0f;
            float radiusB = 0.0f;
            for (int i = 0; i < 3; ++i)
            {
                radiusA += boxA.Extents[i] * std::abs(glm::dot(axis, boxA.Axis[i]));
                radiusB += boxB.Extents[i] * std::abs(glm::dot(axis, boxB.Axis[i]));
            }
            const float overlap = radiusA + radiusB - std::abs(glm::dot(between, axis));
            if (overlap <= 0.0f)
                return false;
            if (overlap < minimumOverlap)
            {
                minimumOverlap = overlap;
                bestAxis = glm::dot(between, axis) >= 0.0f ? axis : -axis;
            }
            return true;
        };

        for (int i = 0; i < 3; ++i)
            if (!testAxis(boxA.Axis[i])) return false;
        for (int i = 0; i < 3; ++i)
            if (!testAxis(boxB.Axis[i])) return false;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
            {
                const glm::vec3 crossAxis = glm::cross(boxA.Axis[i], boxB.Axis[j]);
                if (glm::dot(crossAxis, crossAxis) > 0.0001f)
                {
                    if (!testAxis(crossAxis)) return false;
                }
            }

        contact.Penetration = minimumOverlap;
        contact.Normal = Vector3(bestAxis.x, bestAxis.y, bestAxis.z);
        // Usa o centro da face/aresta de apoio em vez de um único vértice
        // extremo. Em impactos sobre rampas, um vértice arbitrário desloca o
        // braço do impulso e injeta torque que faz o corpo saltar/tombar sem
        // correspondência com a área real de contato.
        const Vector3 supportA = PhysicsColliderSupportFeatureCenter(a, contact.Normal);
        const Vector3 inverseNormal(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
        const Vector3 supportB = PhysicsColliderSupportFeatureCenter(b, inverseNormal);
        contact.Point = Vector3(
            (supportA.X + supportB.X) * 0.5f,
            (supportA.Y + supportB.Y) * 0.5f,
            (supportA.Z + supportB.Z) * 0.5f);
        return true;
    }

    static bool PhysicsTerrainContact(
        const Entity& terrainEntity,
        const Entity& body,
        Vector3& terrainToBodyNormal,
        PhysicsContact& contact)
    {
        if (!terrainEntity.IsStatic || body.IsStatic ||
            !terrainEntity.HasComponent<TerrainComponent>())
            return false;
        const TerrainComponent& terrain =
            const_cast<Entity&>(terrainEntity).GetTerrainComponent();
        if (!terrain.IsValid() || terrain.Size <= 0.001f)
            return false;

        const Transform& transform = const_cast<Entity&>(terrainEntity).GetTransform();
        const glm::quat rotation = glm::normalize(transform.Rotation);
        const glm::quat inverseRotation = glm::inverse(rotation);
        const glm::vec3 position = PhysicsToGlm(transform.Position);
        const glm::vec3 scale(
            transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
        if (std::abs(scale.x) < 0.0001f || std::abs(scale.y) < 0.0001f ||
            std::abs(scale.z) < 0.0001f)
            return false;

        auto sample = [&](float scaledX, float scaledZ, float& scaledHeight,
                          glm::vec3& normalWorld, glm::vec3& pointWorld) -> bool
        {
            const float localX = scaledX / scale.x;
            const float localZ = scaledZ / scale.z;
            const float gridX = (localX + terrain.Size * 0.5f) /
                terrain.Size * static_cast<float>(terrain.Resolution - 1);
            const float gridZ = (localZ + terrain.Size * 0.5f) /
                terrain.Size * static_cast<float>(terrain.Resolution - 1);
            if (gridX < 0.0f || gridZ < 0.0f ||
                gridX > static_cast<float>(terrain.Resolution - 1) ||
                gridZ > static_cast<float>(terrain.Resolution - 1))
                return false;

            const float clampedX = std::min(gridX,
                static_cast<float>(terrain.Resolution - 1) - 0.00001f);
            const float clampedZ = std::min(gridZ,
                static_cast<float>(terrain.Resolution - 1) - 0.00001f);
            const int cellX = std::clamp(static_cast<int>(std::floor(clampedX)),
                                         0, terrain.Resolution - 2);
            const int cellZ = std::clamp(static_cast<int>(std::floor(clampedZ)),
                                         0, terrain.Resolution - 2);
            const float u = clampedX - static_cast<float>(cellX);
            const float v = clampedZ - static_cast<float>(cellZ);
            const float h00 = terrain.At(cellX, cellZ) * terrain.HeightScale;
            const float h10 = terrain.At(cellX + 1, cellZ) * terrain.HeightScale;
            const float h11 = terrain.At(cellX + 1, cellZ + 1) * terrain.HeightScale;
            const float h01 = terrain.At(cellX, cellZ + 1) * terrain.HeightScale;
            const float cellSize = terrain.Size / static_cast<float>(terrain.Resolution - 1);
            float derivativeX = 0.0f;
            float derivativeZ = 0.0f;
            float height = 0.0f;

            // Mesma diagonal e triangulação que TerrainComponent::BuildVertices.
            if (u >= v)
            {
                height = h00 + u * (h10 - h00) + v * (h11 - h10);
                derivativeX = (h10 - h00) / cellSize;
                derivativeZ = (h11 - h10) / cellSize;
            }
            else
            {
                height = h00 + v * (h01 - h00) + u * (h11 - h01);
                derivativeX = (h11 - h01) / cellSize;
                derivativeZ = (h01 - h00) / cellSize;
            }

            const float gridStep = terrain.Size /
                static_cast<float>(terrain.Resolution - 1);
            const float pointX = -terrain.Size * 0.5f + gridX * gridStep;
            const float pointZ = -terrain.Size * 0.5f + gridZ * gridStep;
            const glm::vec3 localSurface(pointX * scale.x,
                                         height * scale.y,
                                         pointZ * scale.z);
            pointWorld = position + rotation * localSurface;

            // Normal via inversa-transposta para respeitar escala não uniforme.
            glm::vec3 localNormal(
                -derivativeX / scale.x,
                1.0f / scale.y,
                -derivativeZ / scale.z);
            if (glm::dot(localNormal, localNormal) < 0.000001f)
                localNormal = glm::vec3(0.0f, 1.0f, 0.0f);
            normalWorld = glm::normalize(rotation * glm::normalize(localNormal));
            scaledHeight = height * scale.y;
            return true;
        };

        const glm::vec3 terrainUp = glm::normalize(
            rotation * glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::vec3 bodyCenter = PhysicsToGlm(PhysicsShapeCenterWorld(body));
        const glm::vec3 localBodyCenter = inverseRotation * (bodyCenter - position);
        glm::vec3 normalWorld = terrainUp;
        glm::vec3 supportWorld = PhysicsToGlm(PhysicsColliderSupport(
            body, PhysicsFromGlm(-terrainUp)));
        glm::vec3 surfacePoint(0.0f);
        float surfaceHeight = 0.0f;
        if (!sample(localBodyCenter.x, localBodyCenter.z,
                    surfaceHeight, normalWorld, surfacePoint))
        {
            // Perto da borda, o centro pode estar fora do heightfield embora
            // a base do collider ainda alcance a superfície.
            const glm::vec3 localSupport = inverseRotation * (supportWorld - position);
            if (!sample(localSupport.x, localSupport.z,
                        surfaceHeight, normalWorld, surfacePoint))
                return false;
        }
        // Heightfields representam sempre a superfície superior. Inverter a
        // normal quando o corpo atravessa o terreno agravaria o tunneling.
        if (glm::dot(normalWorld, terrainUp) < 0.0f)
            normalWorld = -normalWorld;
        supportWorld = PhysicsToGlm(PhysicsColliderSupport(
            body, PhysicsFromGlm(-normalWorld)));
        const float penetration = glm::dot(surfacePoint - supportWorld, normalWorld);
        if (penetration <= 0.00001f)
            return false;

        terrainToBodyNormal = PhysicsFromGlm(normalWorld);
        contact.Normal = terrainToBodyNormal;
        contact.Penetration = penetration;
        contact.Point = PhysicsFromGlm(surfacePoint);
        return true;
    }


    static glm::vec3 PhysicsClosestTrianglePoint(
        const glm::vec3& p, const glm::vec3& a,
        const glm::vec3& b, const glm::vec3& c)
    {
        const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
        const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return a;
        const glm::vec3 bp = p - b;
        const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return b;
        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
        const glm::vec3 cp = p - c;
        const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return c;
        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
        const float va = d3 * d6 - d5 * d4;
        if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0)
            return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
        const float inv = 1.0f / (va + vb + vc);
        return a + ab * (vb * inv) + ac * (vc * inv);
    }

    // Static triangle meshes retain holes and concave surfaces. Test each
    // triangle against the oriented box in box-local space (triangle/OBB SAT).
    static bool PhysicsBoxMeshContact(const Entity& box, const Entity& meshEntity,
                                      PhysicsContact& contact)
    {
        const auto& mesh = const_cast<Entity&>(meshEntity).GetMeshComponent().MeshData;
        if (!mesh || !mesh->HasCpuGeometry() || mesh->GetPrimitiveType() != GL_TRIANGLES)
            return false;
        const Transform& bt = const_cast<Entity&>(box).GetTransform();
        const Transform& mt = const_cast<Entity&>(meshEntity).GetTransform();
        const glm::quat br = glm::normalize(bt.Rotation), mr = glm::normalize(mt.Rotation);
        const glm::quat inv = glm::inverse(br);
        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(box));
        const glm::vec3 mp = PhysicsToGlm(mt.Position);
        const glm::vec3 ms(mt.Scale.X, mt.Scale.Y, mt.Scale.Z);
        const Vector3 h = PhysicsBoxHalfExtents(box);
        const glm::vec3 half(h.X, h.Y, h.Z);
        auto local = [&](const Vertex& v)
        {
            return inv * (mp + mr * (glm::vec3(v.X, v.Y, v.Z) * ms) - center);
        };
        const auto& vertices = mesh->GetVertices();
        const size_t count = std::min<size_t>(mesh->GetVertexCount(), vertices.size());
        bool found = false;
        float deepest = 0.0f;
        glm::vec3 bestNormal(0.0f), bestPoint(0.0f);
        const glm::vec3 axes[3] = {{1,0,0}, {0,1,0}, {0,0,1}};
        for (size_t i = 0; i + 2 < count; i += 3)
        {
            const glm::vec3 p[3] = {local(vertices[i]), local(vertices[i+1]), local(vertices[i+2])};
            bool outside = false;
            for (int axis = 0; axis < 3; ++axis)
                if (std::min({p[0][axis], p[1][axis], p[2][axis]}) > half[axis] ||
                    std::max({p[0][axis], p[1][axis], p[2][axis]}) < -half[axis])
                { outside = true; break; }
            if (outside) continue;
            const glm::vec3 edges[3] = {p[1]-p[0], p[2]-p[1], p[0]-p[2]};
            const glm::vec3 face = glm::cross(edges[0], edges[1]);
            if (glm::dot(face, face) < 1e-12f) continue;
            float minimum = std::numeric_limits<float>::max();
            glm::vec3 normal(0.0f);
            auto axisTest = [&](glm::vec3 axis)
            {
                const float len2 = glm::dot(axis, axis);
                if (len2 < 1e-10f) return true;
                axis /= std::sqrt(len2);
                const float radius = glm::dot(half, glm::abs(axis));
                const float x = glm::dot(p[0], axis), y = glm::dot(p[1], axis), z = glm::dot(p[2], axis);
                const float lo = std::min({x,y,z}), hi = std::max({x,y,z});
                const float positive = radius + hi, negative = radius - lo;
                if (positive <= 0.0f || negative <= 0.0f) return false;
                const float depth = std::min(positive, negative);
                if (depth < minimum)
                {
                    minimum = depth;
                    normal = negative < positive ? axis : -axis;
                }
                return true;
            };
            bool overlap = true;
            for (const auto& axis : axes) if (!axisTest(axis)) { overlap = false; break; }
            if (!overlap || !axisTest(face)) continue;
            for (const auto& edge : edges)
            {
                for (const auto& axis : axes)
                    if (!axisTest(glm::cross(edge, axis))) { overlap = false; break; }
                if (!overlap) break;
            }
            if (!overlap || minimum <= deepest) continue;
            glm::vec3 support(0.0f);
            for (int j = 0; j < 3; ++j)
                if (std::abs(normal[j]) > 1e-5f)
                    support[j] = normal[j] > 0 ? half[j] : -half[j];
            bestPoint = PhysicsClosestTrianglePoint(support, p[0], p[1], p[2]);
            bestNormal = normal;
            deepest = minimum;
            found = true;
        }
        if (!found) return false;
        contact.Normal = PhysicsFromGlm(br * bestNormal);
        contact.Point = PhysicsFromGlm(center + br * bestPoint);
        contact.Penetration = deepest;
        return true;
    }

    static bool PhysicsSphereMeshContact(const Entity& sphere, const Entity& meshEntity,
                                         PhysicsContact& contact)
    {
        const auto& mesh = const_cast<Entity&>(meshEntity).GetMeshComponent().MeshData;
        if (!mesh || !mesh->HasCpuGeometry() || mesh->GetPrimitiveType() != GL_TRIANGLES)
            return false;
        const Transform& st = const_cast<Entity&>(sphere).GetTransform();
        const Transform& mt = const_cast<Entity&>(meshEntity).GetTransform();
        const glm::quat sr = glm::normalize(st.Rotation), mr = glm::normalize(mt.Rotation);
        const glm::quat inverse = glm::inverse(sr);
        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(sphere));
        const Vector3 h = PhysicsBoxHalfExtents(sphere);
        const glm::vec3 radii(h.X, h.Y, h.Z);
        const glm::vec3 mp = PhysicsToGlm(mt.Position), ms(mt.Scale.X, mt.Scale.Y, mt.Scale.Z);
        auto local = [&](const Vertex& v)
        {
            return (inverse * (mp + mr * (glm::vec3(v.X, v.Y, v.Z) * ms) - center)) / radii;
        };
        const auto& vertices = mesh->GetVertices();
        const size_t count = std::min<size_t>(mesh->GetVertexCount(), vertices.size());
        float bestDepth = 0.0f;
        for (size_t i = 0; i + 2 < count; i += 3)
        {
            const glm::vec3 a = local(vertices[i]), b = local(vertices[i+1]), c = local(vertices[i+2]);
            glm::vec3 face = glm::cross(b - a, c - a);
            if (glm::dot(face, face) < 1e-12f) continue;
            const glm::vec3 closest = PhysicsClosestTrianglePoint(glm::vec3(0), a, b, c);
            const float distance = glm::length(closest);
            if (distance >= 1.0f) continue;
            const glm::vec3 unit = distance > 1e-6f ? closest / distance : glm::normalize(face);
            // Transform the ellipsoid-space normal by the inverse transpose.
            const glm::vec3 gradient = unit / radii;
            const float gradientLength = glm::length(gradient);
            const float depth = (1.0f - distance) / gradientLength;
            if (depth <= bestDepth) continue;
            bestDepth = depth;
            contact.Normal = PhysicsFromGlm(sr * (gradient / gradientLength));
            contact.Point = PhysicsFromGlm(center + sr * (closest * radii));
            contact.Penetration = depth;
        }
        return bestDepth > 0.0f;
    }

    static bool PhysicsBoxSphereContact(const Entity& box, const Entity& sphere,
                                        PhysicsContact& contact)
    {
        const Vector3 sh = PhysicsBoxHalfExtents(sphere);
        const Transform& bt = const_cast<Entity&>(box).GetTransform();
        const glm::quat rotation = glm::normalize(bt.Rotation);
        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(box));
        const glm::vec3 sphereCenter = PhysicsToGlm(PhysicsShapeCenterWorld(sphere));
        const glm::vec3 local = glm::inverse(rotation) * (sphereCenter - center);
        const Vector3 bh = PhysicsBoxHalfExtents(box);
        const glm::vec3 half(bh.X, bh.Y, bh.Z);
        glm::vec3 closest = glm::clamp(local, -half, half);
        glm::vec3 delta = local - closest;
        float distance = glm::length(delta);
        if (distance > sh.X) return false;
        glm::vec3 normal;
        if (distance > 1e-6f)
            normal = delta / distance;
        else
        {
            const glm::vec3 remaining = half - glm::abs(local);
            int axis = remaining.x < remaining.y ? 0 : 1;
            if (remaining.z < remaining[axis]) axis = 2;
            normal = glm::vec3(0.0f);
            normal[axis] = local[axis] >= 0 ? 1.0f : -1.0f;
            closest = local + normal * remaining[axis];
            distance = -remaining[axis];
        }
        contact.Normal = PhysicsFromGlm(rotation * normal);
        contact.Point = PhysicsFromGlm(center + rotation * closest);
        contact.Penetration = std::max(0.0f, sh.X - distance);
        return true;
    }

    // Cylinder/box contacts do not depend on GJK finding a nondegenerate
    // tetrahedron. In particular, a cylinder resting on its cap has a
    // coplanar support feature that can stall GJK.
    static bool PhysicsCylinderMeshContact(const Entity& cylinder, const Entity& meshEntity,
                                            PhysicsContact& contact)
    {
        const auto& mesh = const_cast<Entity&>(meshEntity).GetMeshComponent().MeshData;
        if (!mesh || !mesh->HasCpuGeometry() || mesh->GetPrimitiveType() != GL_TRIANGLES)
            return false;
        const Transform& ct = const_cast<Entity&>(cylinder).GetTransform();
        const Transform& mt = const_cast<Entity&>(meshEntity).GetTransform();
        const glm::quat cr = glm::normalize(ct.Rotation), mr = glm::normalize(mt.Rotation);
        const glm::quat inverse = glm::inverse(cr);
        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(cylinder));
        const Vector3 h = PhysicsBoxHalfExtents(cylinder);
        const glm::vec3 half(h.X, h.Y, h.Z);
        const glm::vec3 mp = PhysicsToGlm(mt.Position), ms(mt.Scale.X, mt.Scale.Y, mt.Scale.Z);
        auto local = [&](const Vertex& v)
        {
            return inverse * (mp + mr * (glm::vec3(v.X, v.Y, v.Z) * ms) - center);
        };
        const auto& vertices = mesh->GetVertices();
        const size_t count = std::min<size_t>(mesh->GetVertexCount(), vertices.size());
        float deepest = 0.0f;
        glm::vec3 bestNormal(0), bestPoint(0);
        for (size_t i = 0; i + 2 < count; i += 3)
        {
            const glm::vec3 p[3] = {local(vertices[i]), local(vertices[i+1]), local(vertices[i+2])};
            bool outside = false;
            for (int j = 0; j < 3; ++j)
                if (std::min({p[0][j], p[1][j], p[2][j]}) > half[j] ||
                    std::max({p[0][j], p[1][j], p[2][j]}) < -half[j])
                { outside = true; break; }
            if (outside) continue;
            const glm::vec3 edges[3] = {p[1]-p[0], p[2]-p[1], p[0]-p[2]};
            const glm::vec3 face = glm::cross(edges[0], edges[1]);
            if (glm::dot(face, face) < 1e-12f) continue;
            float depth = std::numeric_limits<float>::max();
            glm::vec3 normal(0, 1, 0);
            auto test = [&](glm::vec3 axis)
            {
                const float len2 = glm::dot(axis, axis);
                if (len2 < 1e-10f) return true;
                axis /= std::sqrt(len2);
                const float x = half.x * axis.x, z = half.z * axis.z;
                const float r = std::sqrt(x*x + z*z) + half.y * std::abs(axis.y);
                const float a = glm::dot(p[0], axis), b = glm::dot(p[1], axis), c = glm::dot(p[2], axis);
                const float forward = r - std::min({a,b,c}), backward = r + std::max({a,b,c});
                if (forward <= 0 || backward <= 0) return false;
                const float overlap = std::min(forward, backward);
                if (overlap < depth)
                { depth = overlap; normal = forward < backward ? axis : -axis; }
                return true;
            };
            bool hit = test(face) && test(glm::vec3(0, 1, 0));
            for (const auto& edge : edges)
                if (hit && !test(glm::cross(edge, glm::vec3(0, 1, 0)))) hit = false;
            constexpr float twoPi = 6.28318530718f;
            for (int j = 0; j < 32 && hit; ++j)
            {
                const float angle = twoPi * static_cast<float>(j) / 32.0f;
                const float x = std::cos(angle), z = std::sin(angle);
                const glm::vec3 tangent(-half.x*z, 0, half.z*x);
                if (!test(glm::vec3(x / half.x, 0, z / half.z))) { hit = false; break; }
                for (const auto& edge : edges)
                    if (!test(glm::cross(edge, tangent))) { hit = false; break; }
            }
            if (!hit || depth <= deepest) continue;
            const float radial = std::sqrt(half.x*half.x*normal.x*normal.x +
                                           half.z*half.z*normal.z*normal.z);
            glm::vec3 support(0);
            if (radial > 1e-5f)
            {
                support.x = half.x*half.x*normal.x / radial;
                support.z = half.z*half.z*normal.z / radial;
            }
            if (std::abs(normal.y) > 1e-4f) support.y = normal.y > 0 ? half.y : -half.y;
            bestPoint = PhysicsClosestTrianglePoint(support, p[0], p[1], p[2]);
            bestNormal = normal;
            deepest = depth;
        }
        if (deepest <= 0) return false;
        contact.Normal = PhysicsFromGlm(cr * bestNormal);
        contact.Point = PhysicsFromGlm(center + cr * bestPoint);
        contact.Penetration = deepest;
        return true;
    }

    static bool PhysicsBoxCylinderContact(const Entity& box, const Entity& cylinder,
                                          PhysicsContact& contact)
    {
        const Transform& bt = const_cast<Entity&>(box).GetTransform();
        const Transform& ct = const_cast<Entity&>(cylinder).GetTransform();
        const glm::quat br = glm::normalize(bt.Rotation), cr = glm::normalize(ct.Rotation);
        const glm::mat3 ba = glm::mat3_cast(br), ca = glm::mat3_cast(cr);
        const glm::vec3 bc = PhysicsToGlm(PhysicsShapeCenterWorld(box));
        const glm::vec3 cc = PhysicsToGlm(PhysicsShapeCenterWorld(cylinder));
        const Vector3 bh = PhysicsBoxHalfExtents(box), ch = PhysicsBoxHalfExtents(cylinder);
        const glm::vec3 half(bh.X, bh.Y, bh.Z), delta = cc - bc;
        float depth = std::numeric_limits<float>::max();
        glm::vec3 normal(0, 1, 0);
        auto test = [&](glm::vec3 axis)
        {
            const float len2 = glm::dot(axis, axis);
            if (len2 < 1e-10f) return true;
            axis /= std::sqrt(len2);
            float boxRadius = 0.0f;
            for (int i = 0; i < 3; ++i) boxRadius += half[i] * std::abs(glm::dot(ba[i], axis));
            const float x = ch.X * glm::dot(ca[0], axis);
            const float z = ch.Z * glm::dot(ca[2], axis);
            const float cylinderRadius = std::sqrt(x*x + z*z) + ch.Y * std::abs(glm::dot(ca[1], axis));
            const float projection = glm::dot(delta, axis);
            const float overlap = boxRadius + cylinderRadius - std::abs(projection);
            if (overlap <= 0.0f) return false;
            if (overlap < depth)
            {
                depth = overlap;
                normal = projection >= 0.0f ? axis : -axis;
            }
            return true;
        };
        for (int i = 0; i < 3; ++i)
            if (!test(ba[i])) return false;
        if (!test(ca[1])) return false;
        for (int i = 0; i < 3; ++i)
            if (!test(glm::cross(ba[i], ca[1]))) return false;
        // Side and rim axes approximate the curved surface. Projection on
        // every axis still uses the exact elliptical cylinder support.
        constexpr int rimSamples = 32;
        constexpr float twoPi = 6.28318530718f;
        for (int i = 0; i < rimSamples; ++i)
        {
            const float angle = twoPi * static_cast<float>(i) / rimSamples;
            const float x = std::cos(angle), z = std::sin(angle);
            const glm::vec3 side = ca * glm::vec3(x / ch.X, 0, z / ch.Z);
            const glm::vec3 tangent = ca * glm::vec3(-ch.X*z, 0, ch.Z*x);
            if (!test(side)) return false;
            for (int j = 0; j < 3; ++j)
                if (!test(glm::cross(ba[j], tangent))) return false;
        }
        // Use the center of a flat cap or side when the support is a face
        // or line, avoiding an arbitrary rim point and spurious torque.
        const glm::vec3 toward = glm::transpose(ca) * -normal;
        const float radial = std::sqrt(ch.X*ch.X*toward.x*toward.x +
                                       ch.Z*ch.Z*toward.z*toward.z);
        glm::vec3 local(0.0f);
        if (radial > 1e-5f)
        {
            local.x = ch.X*ch.X*toward.x / radial;
            local.z = ch.Z*ch.Z*toward.z / radial;
        }
        if (std::abs(toward.y) > 1e-4f) local.y = toward.y > 0 ? ch.Y : -ch.Y;
        const glm::vec3 support = cc + ca * local;
        glm::vec3 onBox = glm::clamp(glm::transpose(ba) * (support - bc), -half, half);
        const glm::vec3 localNormal = glm::transpose(ba) * normal;
        int axis = 0;
        for (int i = 1; i < 3; ++i)
            if (std::abs(localNormal[i]) > std::abs(localNormal[axis])) axis = i;
        if (std::abs(localNormal[axis]) > 0.999f)
            onBox[axis] = localNormal[axis] > 0 ? half[axis] : -half[axis];
        contact.Normal = PhysicsFromGlm(normal);
        contact.Point = PhysicsFromGlm((support + bc + ba * onBox) * 0.5f);
        contact.Penetration = depth;
        return true;
    }

    static bool PhysicsRoundSegment(const Entity& entity, glm::vec3& a, glm::vec3& b, float& radius)
    {
        if (entity.Collider != Entity::ColliderShape::Sphere &&
            entity.Collider != Entity::ColliderShape::Capsule) return false;
        const Vector3 half = PhysicsBoxHalfExtents(entity);
        if (std::abs(half.X - half.Z) > 1e-5f) return false;
        const float capY = entity.Collider == Entity::ColliderShape::Capsule ? half.Y * 0.5f : half.Y;
        if (std::abs(half.X - capY) > 1e-5f) return false;
        radius = half.X;
        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(entity));
        const glm::quat rotation = glm::normalize(const_cast<Entity&>(entity).GetTransform().Rotation);
        const glm::vec3 offset = rotation * glm::vec3(0, std::max(0.0f, half.Y - radius), 0);
        a = center - offset; b = center + offset;
        return true;
    }

    // Collide any convex support shape with a static source mesh triangle.
    // The source triangle is given a microscopic two-sided thickness so GJK
    // can produce a stable 3D simplex when a body rests exactly on a plane.
    static bool PhysicsConvexStaticMeshContact(
        const Entity& body, const Entity& meshEntity, PhysicsContact& contact)
    {
        const auto& mesh = const_cast<Entity&>(meshEntity).GetMeshComponent().MeshData;
        if (!mesh || !mesh->HasCpuGeometry() || mesh->GetPrimitiveType() != GL_TRIANGLES)
            return false;

        const Transform& bodyTransform = const_cast<Entity&>(body).GetTransform();
        const Transform& meshTransform = const_cast<Entity&>(meshEntity).GetTransform();
        const glm::quat meshRotation = glm::normalize(meshTransform.Rotation);
        const glm::vec3 meshPosition = PhysicsToGlm(meshTransform.Position);
        const glm::vec3 meshScale(meshTransform.Scale.X, meshTransform.Scale.Y, meshTransform.Scale.Z);
        const auto& vertices = mesh->GetVertices();
        const size_t count = std::min<size_t>(mesh->GetVertexCount(), vertices.size());

        glm::vec3 bodyMin, bodyMax;
        for (int axis = 0; axis < 3; ++axis)
        {
            glm::vec3 direction(0.0f);
            direction[axis] = 1.0f;
            bodyMax[axis] = PhysicsToGlm(PhysicsColliderSupport(body, PhysicsFromGlm(direction)))[axis];
            bodyMin[axis] = PhysicsToGlm(PhysicsColliderSupport(body, PhysicsFromGlm(-direction)))[axis];
        }

        const glm::vec3 bodyCenter = PhysicsToGlm(PhysicsShapeCenterWorld(body));
        const float halfThickness = 0.0005f;
        bool found = false;
        float deepest = 0.0f;
        PhysicsContact bestContact;
        for (size_t i = 0; i + 2 < count; i += 3)
        {
            glm::vec3 tri[3];
            for (int j = 0; j < 3; ++j)
                tri[j] = meshPosition + meshRotation *
                    (glm::vec3(vertices[i + j].X, vertices[i + j].Y, vertices[i + j].Z) * meshScale);
            glm::vec3 normal = glm::cross(tri[1] - tri[0], tri[2] - tri[0]);
            const float normalLength2 = glm::dot(normal, normal);
            if (normalLength2 < 1e-12f) continue;
            normal /= std::sqrt(normalLength2);

            glm::vec3 triMin = glm::min(tri[0], glm::min(tri[1], tri[2])) - glm::vec3(halfThickness);
            glm::vec3 triMax = glm::max(tri[0], glm::max(tri[1], tri[2])) + glm::vec3(halfThickness);
            if (triMax.x < bodyMin.x || triMin.x > bodyMax.x ||
                triMax.y < bodyMin.y || triMin.y > bodyMax.y ||
                triMax.z < bodyMin.z || triMin.z > bodyMax.z)
                continue;

            const glm::vec3 triCenter = (tri[0] + tri[1] + tri[2]) / 3.0f;
            auto support = [&](const glm::vec3& direction)
            {
                const Vector3 bodySupport = PhysicsColliderSupport(body, PhysicsFromGlm(direction));
                const glm::vec3 bodyPoint = PhysicsToGlm(bodySupport);
                const glm::vec3 triangleDirection = -direction;
                int best = 0;
                float projection = glm::dot(tri[0], triangleDirection);
                for (int j = 1; j < 3; ++j)
                {
                    const float candidate = glm::dot(tri[j], triangleDirection);
                    if (candidate > projection) { projection = candidate; best = j; }
                }
                const glm::vec3 trianglePoint = tri[best] + normal *
                    (glm::dot(triangleDirection, normal) >= 0.0f ? halfThickness : -halfThickness);
                return PhysicsMinkowskiPoint{ bodyPoint - trianglePoint, bodyPoint, trianglePoint };
            };

            PhysicsContact candidate;
            bool intersectionConfirmed = false;
            const bool gjkContact = PhysicsGjkEpaContact(
                support, triCenter - bodyCenter, candidate, &intersectionConfirmed) &&
                intersectionConfirmed;
            if (!gjkContact)
            {
                // Thin triangle prisms can leave GJK with a degenerate
                // simplex. Resolve that case with SAT axes from the triangle,
                // the body's oriented basis, and their edge cross products.
                std::vector<glm::vec3> axes;
                axes.reserve(16);
                auto addAxis = [&](glm::vec3 axis)
                {
                    const float length2 = glm::dot(axis, axis);
                    if (length2 < 1.0e-10f) return;
                    axis /= std::sqrt(length2);
                    for (const glm::vec3& existing : axes)
                        if (std::abs(glm::dot(existing, axis)) > 0.9998f)
                            return;
                    axes.push_back(axis);
                };
                const glm::vec3 centerDelta = triCenter - bodyCenter;
                addAxis(centerDelta);
                addAxis(normal);
                const glm::mat3 bodyAxes = glm::mat3_cast(
                    glm::normalize(bodyTransform.Rotation));
                for (int axis = 0; axis < 3; ++axis)
                    addAxis(bodyAxes[axis]);
                const glm::vec3 edges[3] = {
                    tri[1] - tri[0], tri[2] - tri[1], tri[0] - tri[2]
                };
                for (const glm::vec3& edge : edges)
                    for (int axis = 0; axis < 3; ++axis)
                        addAxis(glm::cross(edge, bodyAxes[axis]));

                bool separated = false;
                float minimumOverlap = std::numeric_limits<float>::max();
                glm::vec3 bestNormal(0.0f, 1.0f, 0.0f);
                for (glm::vec3 axis : axes)
                {
                    const float bodyMin = glm::dot(PhysicsToGlm(
                        PhysicsColliderSupport(body, PhysicsFromGlm(-axis))), axis);
                    const float bodyMax = glm::dot(PhysicsToGlm(
                        PhysicsColliderSupport(body, PhysicsFromGlm(axis))), axis);
                    float triMin = glm::dot(tri[0], axis);
                    float triMax = triMin;
                    for (int vertex = 1; vertex < 3; ++vertex)
                    {
                        const float projection = glm::dot(tri[vertex], axis);
                        triMin = std::min(triMin, projection);
                        triMax = std::max(triMax, projection);
                    }
                    const float thickness = halfThickness * std::abs(glm::dot(axis, normal));
                    triMin -= thickness;
                    triMax += thickness;
                    const float overlap = std::min(bodyMax, triMax) -
                                          std::max(bodyMin, triMin);
                    if (!std::isfinite(overlap) || overlap <= 0.00001f)
                    {
                        separated = true;
                        break;
                    }
                    if (overlap < minimumOverlap)
                    {
                        minimumOverlap = overlap;
                        bestNormal = glm::dot(axis, centerDelta) >= 0.0f ? axis : -axis;
                    }
                }
                if (separated || axes.empty())
                    continue;

                const Vector3 bodyPoint = PhysicsColliderSupport(
                    body, PhysicsFromGlm(bestNormal));
                int triangleVertex = 0;
                float triangleProjection = glm::dot(tri[0], -bestNormal);
                for (int vertex = 1; vertex < 3; ++vertex)
                {
                    const float projection = glm::dot(tri[vertex], -bestNormal);
                    if (projection > triangleProjection)
                    { triangleProjection = projection; triangleVertex = vertex; }
                }
                const glm::vec3 trianglePoint = tri[triangleVertex] - bestNormal *
                    (glm::dot(bestNormal, normal) >= 0.0f
                        ? halfThickness : -halfThickness);
                candidate.Normal = PhysicsFromGlm(bestNormal);
                candidate.Penetration = minimumOverlap;
                candidate.Point = PhysicsFromGlm(
                    (PhysicsToGlm(bodyPoint) + trianglePoint) * 0.5f);
            }
            if (candidate.Penetration > deepest)
            {
                deepest = candidate.Penetration;
                bestContact = candidate;
                found = true;
            }
        }
        if (!found) return false;
        contact = bestContact;
        return true;
    }

    static bool PhysicsRoundContact(const Entity& a, const Entity& b, PhysicsContact& contact)
    {
        glm::vec3 a0, a1, b0, b1;
        float ra, rb;
        if (!PhysicsRoundSegment(a, a0, a1, ra) || !PhysicsRoundSegment(b, b0, b1, rb))
            return false;
        const glm::vec3 u = a1 - a0, v = b1 - b0, w = a0 - b0;
        const float aa = glm::dot(u,u), bb = glm::dot(u,v), cc = glm::dot(v,v);
        const float dd = glm::dot(u,w), ee = glm::dot(v,w);
        float s = 0.0f, t = 0.0f;
        if (aa <= 1e-10f && cc <= 1e-10f) {}
        else if (aa <= 1e-10f) t = std::clamp(ee / cc, 0.0f, 1.0f);
        else if (cc <= 1e-10f) s = std::clamp(-dd / aa, 0.0f, 1.0f);
        else
        {
            const float denom = aa * cc - bb * bb;
            if (denom > 1e-10f) s = std::clamp((bb * ee - cc * dd) / denom, 0.0f, 1.0f);
            t = (bb * s + ee) / cc;
            if (t < 0.0f) { t = 0.0f; s = std::clamp(-dd / aa, 0.0f, 1.0f); }
            else if (t > 1.0f) { t = 1.0f; s = std::clamp((bb - dd) / aa, 0.0f, 1.0f); }
        }
        const glm::vec3 pa = a0 + u*s, pb = b0 + v*t;
        const glm::vec3 delta = pb - pa;
        const float distance = glm::length(delta);
        if (distance >= ra + rb) return false;
        glm::vec3 normal = distance > 1e-6f ? delta / distance :
            PhysicsToGlm(PhysicsShapeCenterWorld(b)) - PhysicsToGlm(PhysicsShapeCenterWorld(a));
        if (glm::dot(normal, normal) < 1e-10f) normal = glm::vec3(0, 1, 0);
        else normal = glm::normalize(normal);
        contact.Normal = PhysicsFromGlm(normal);
        contact.Penetration = ra + rb - distance;
        contact.Point = PhysicsFromGlm((pa + normal * ra + pb - normal * rb) * 0.5f);
        return true;
    }

    static bool PhysicsComputeContact(
        const Entity& a,
        const Entity& b,
        PhysicsContact& contact)
    {
        if (a.HasComponent<TerrainComponent>() && a.IsStatic)
            return PhysicsTerrainContact(a, b, contact.Normal, contact);
        if (b.HasComponent<TerrainComponent>() && b.IsStatic)
        {
            if (!PhysicsTerrainContact(b, a, contact.Normal, contact))
                return false;
            contact.Normal = Vector3(-contact.Normal.X,
                                     -contact.Normal.Y,
                                     -contact.Normal.Z);
            return true;
        }

        if (a.Collider == Entity::ColliderShape::Box && b.Collider == Entity::ColliderShape::Cylinder)
            return PhysicsBoxCylinderContact(a, b, contact);
        if (a.Collider == Entity::ColliderShape::Cylinder && b.Collider == Entity::ColliderShape::Box)
        {
            if (!PhysicsBoxCylinderContact(b, a, contact)) return false;
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }

        glm::vec3 a0, a1, b0, b1;
        float ra, rb;
        if (PhysicsRoundSegment(a, a0, a1, ra) && PhysicsRoundSegment(b, b0, b1, rb))
            return PhysicsRoundContact(a, b, contact);

        auto roundSphere = [](const Entity& entity)
        {
            if (entity.Collider != Entity::ColliderShape::Sphere) return false;
            const Vector3 h = PhysicsBoxHalfExtents(entity);
            return std::abs(h.X - h.Y) < 1e-5f && std::abs(h.X - h.Z) < 1e-5f;
        };
        if (a.Collider == Entity::ColliderShape::Box && roundSphere(b))
            return PhysicsBoxSphereContact(a, b, contact);
        if (roundSphere(a) && b.Collider == Entity::ColliderShape::Box)
        {
            if (!PhysicsBoxSphereContact(b, a, contact)) return false;
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }
        auto staticTriangles = [](const Entity& entity)
        {
            if (entity.Collider != Entity::ColliderShape::SmartMesh || !entity.IsStatic)
                return false;
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            return mesh && mesh->HasCpuGeometry() && mesh->GetPrimitiveType() == GL_TRIANGLES;
        };
        if (a.Collider == Entity::ColliderShape::Cylinder && staticTriangles(b))
            return PhysicsCylinderMeshContact(a, b, contact);
        if (b.Collider == Entity::ColliderShape::Cylinder && staticTriangles(a))
        {
            if (!PhysicsCylinderMeshContact(b, a, contact)) return false;
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }
        if (a.Collider == Entity::ColliderShape::Sphere && staticTriangles(b))
            return PhysicsSphereMeshContact(a, b, contact);
        if (b.Collider == Entity::ColliderShape::Sphere && staticTriangles(a))
        {
            if (!PhysicsSphereMeshContact(b, a, contact)) return false;
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }
        if (a.Collider == Entity::ColliderShape::Box &&
            staticTriangles(b))
            return PhysicsBoxMeshContact(a, b, contact);
        if (b.Collider == Entity::ColliderShape::Box &&
            staticTriangles(a))
        {
            if (!PhysicsBoxMeshContact(b, a, contact)) return false;
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }
        if (staticTriangles(b))
            return PhysicsConvexStaticMeshContact(a, b, contact);
        if (staticTriangles(a))
        {
            if (!PhysicsConvexStaticMeshContact(b, a, contact)) return false;
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }
        if (PhysicsUsesBoxProxy(a) && PhysicsUsesBoxProxy(b))
        {
            if (!PhysicsBoxBox(a, b, contact))
                return false;

            return true;
        }
        return PhysicsConvexContact(a, b, contact);
    }

    // Continuous collision for every supported convex body and static shape.
    // The previous sweep only considered Box against Box, so Sphere,
    // ConvexMesh and SmartMesh could tunnel while their CCD checkbox was on.
    static void PhysicsSweepContinuousBodies(std::vector<Entity>& entities, float dt)
    {
        for (Entity& body : entities)
        {
            if (!body.Active || body.IsEditorOnly() || body.IsFolder || body.IsModel ||
                !body.PhysicsEnabled || body.IsStatic || !body.ColliderEnabled ||
                !body.ContinuousCollision || body.IsTrigger)
                continue;

            const glm::vec3 motion(body.Velocity.X * dt,
                                   body.Velocity.Y * dt,
                                   body.Velocity.Z * dt);
            const float travel = glm::length(motion);
            const Vector3 bodyHalfValue = PhysicsBoxHalfExtents(body);
            const float smallestExtent = std::max(0.01f,
                std::min({bodyHalfValue.X, bodyHalfValue.Y, bodyHalfValue.Z}) * 2.0f);
            if (!std::isfinite(travel) || travel <= smallestExtent * 0.5f)
                continue;

            const glm::vec3 endPosition = PhysicsToGlm(body.GetTransform().Position);
            const glm::vec3 startPosition = endPosition - motion;
            const glm::vec3 startCenter = PhysicsToGlm(PhysicsShapeCenterWorld(body)) - motion;
            const glm::vec3 endCenter = PhysicsToGlm(PhysicsShapeCenterWorld(body));
            const float bodyRadius = PhysicsSphereRadius(body);
            const float sampleSpacing = std::max(0.01f, smallestExtent * 0.25f);
            const int samples = std::clamp(
                static_cast<int>(std::ceil(travel / sampleSpacing)), 2, 256);
            float earliestHit = 1.0f;

            for (Entity& wall : entities)
            {
                if (&wall == &body || !wall.Active || wall.IsEditorOnly() ||
                    wall.IsFolder || wall.IsModel || !wall.ColliderEnabled ||
                    wall.IsTrigger || (!wall.IsStatic && wall.PhysicsEnabled) ||
                    !PhysicsLayersAllowCollision(body, wall))
                    continue;

                const glm::vec3 wallCenter = PhysicsToGlm(PhysicsShapeCenterWorld(wall));
                const glm::vec3 segment = endCenter - startCenter;
                const float segmentLength2 = glm::dot(segment, segment);
                const float tClosest = segmentLength2 > 1e-8f
                    ? std::clamp(glm::dot(wallCenter - startCenter, segment) / segmentLength2, 0.0f, 1.0f)
                    : 0.0f;
                const glm::vec3 closestCenter = startCenter + segment * tClosest;
                if (glm::length(wallCenter - closestCenter) >
                    bodyRadius + PhysicsSphereRadius(wall) + 0.02f)
                    continue;

                bool hadClearSample = false;
                float previousClearT = 0.0f;
                bool crossed = false;
                float low = 0.0f, high = 1.0f;
                for (int sample = 0; sample <= samples; ++sample)
                {
                    const float t = static_cast<float>(sample) / static_cast<float>(samples);
                    body.GetTransform().Position = PhysicsFromGlm(startPosition + motion * t);
                    PhysicsContact contact;
                    const bool touching = PhysicsComputeContact(body, wall, contact);
                    if (!touching)
                    {
                        hadClearSample = true;
                        previousClearT = t;
                    }
                    else if (hadClearSample)
                    {
                        low = previousClearT;
                        high = t;
                        crossed = true;
                        break;
                    }
                }
                body.GetTransform().Position = PhysicsFromGlm(endPosition);
                if (!crossed) continue;

                // Refine the first contact interval so fast motion stops at
                // the surface instead of at the coarse sampling distance.
                for (int iteration = 0; iteration < 10; ++iteration)
                {
                    const float middle = (low + high) * 0.5f;
                    body.GetTransform().Position = PhysicsFromGlm(startPosition + motion * middle);
                    PhysicsContact contact;
                    if (PhysicsComputeContact(body, wall, contact)) high = middle;
                    else low = middle;
                }
                body.GetTransform().Position = PhysicsFromGlm(endPosition);
                earliestHit = std::min(earliestHit, high);
            }

            if (earliestHit < 1.0f)
            {
                const float margin = std::min(0.001f / travel, 0.001f);
                const float safeTime = std::max(0.0f, earliestHit - margin);
                body.GetTransform().Position = PhysicsFromGlm(startPosition + motion * safeTime);
            }
        }
    }

    // Clip the incident box face against the four side planes of the
    // reference face. Edge/edge contacts retain the SAT contact point.
    struct PhysicsBoxManifold
    {
        std::array<Vector3, 8> Points;
        size_t Count = 0;
    };

    static PhysicsBoxManifold PhysicsBuildBoxManifold(
        const Entity& a, const Entity& b, const PhysicsContact& contact)
    {
        PhysicsBoxManifold result;
        result.Points[0] = contact.Point;
        result.Count = 1;
        if (a.Collider != Entity::ColliderShape::Box ||
            b.Collider != Entity::ColliderShape::Box)
            return result;

        struct Box
        {
            glm::vec3 Center;
            glm::mat3 Axes;
            glm::vec3 Half;
        };
        auto makeBox = [](const Entity& entity)
        {
            const Vector3 half = PhysicsBoxHalfExtents(entity);
            return Box{ PhysicsToGlm(PhysicsShapeCenterWorld(entity)),
                glm::mat3_cast(glm::normalize(const_cast<Entity&>(entity).GetTransform().Rotation)),
                glm::vec3(half.X, half.Y, half.Z) };
        };
        const Box boxA = makeBox(a), boxB = makeBox(b);
        const glm::vec3 normal = PhysicsToGlm(contact.Normal);
        auto faceAxis = [&](const Box& box, float& alignment)
        {
            int index = 0;
            alignment = 0.0f;
            for (int i = 0; i < 3; ++i)
            {
                const float value = std::abs(glm::dot(box.Axes[i], normal));
                if (value > alignment) { alignment = value; index = i; }
            }
            return index;
        };
        float alignA, alignB;
        const int axisA = faceAxis(boxA, alignA), axisB = faceAxis(boxB, alignB);
        if (std::max(alignA, alignB) < 0.9999f)
            return result;
        const bool referenceA = alignA >= alignB;
        const Box& ref = referenceA ? boxA : boxB;
        const Box& inc = referenceA ? boxB : boxA;
        const int refAxis = referenceA ? axisA : axisB;
        const glm::vec3 refNormal = referenceA ? normal : -normal;
        const glm::vec3 refCenter = ref.Center + refNormal * ref.Half[refAxis];
        int incAxis = 0;
        for (int i = 1; i < 3; ++i)
            if (std::abs(glm::dot(inc.Axes[i], refNormal)) >
                std::abs(glm::dot(inc.Axes[incAxis], refNormal)))
                incAxis = i;
        const float sign = glm::dot(inc.Axes[incAxis], refNormal) > 0.0f ? -1.0f : 1.0f;
        const glm::vec3 incCenter = inc.Center + inc.Axes[incAxis] * (sign * inc.Half[incAxis]);
        const int u = (incAxis + 1) % 3, v = (incAxis + 2) % 3;
        const glm::vec3 du = inc.Axes[u] * inc.Half[u], dv = inc.Axes[v] * inc.Half[v];
        std::array<glm::vec3, 16> polygon{}, clipped{};
        polygon[0] = incCenter - du - dv;
        polygon[1] = incCenter + du - dv;
        polygon[2] = incCenter + du + dv;
        polygon[3] = incCenter - du + dv;
        size_t count = 4;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (axis == refAxis) continue;
            for (float side : {-1.0f, 1.0f})
            {
                const glm::vec3 planeNormal = ref.Axes[axis] * side;
                const float limit = glm::dot(ref.Center, planeNormal) + ref.Half[axis];
                size_t out = 0;
                if (!count) return result;
                glm::vec3 previous = polygon[count - 1];
                float previousD = glm::dot(previous, planeNormal) - limit;
                for (size_t i = 0; i < count; ++i)
                {
                    const glm::vec3 current = polygon[i];
                    const float d = glm::dot(current, planeNormal) - limit;
                    if ((d <= 0.0f) != (previousD <= 0.0f))
                        clipped[out++] = previous + (current - previous) * (previousD / (previousD - d));
                    if (d <= 0.0f) clipped[out++] = current;
                    previous = current;
                    previousD = d;
                }
                polygon = clipped;
                count = out;
            }
        }
        size_t accepted = 0;
        for (size_t i = 0; i < count && accepted < result.Points.size(); ++i)
        {
            const float separation = glm::dot(polygon[i] - refCenter, refNormal);
            if (separation <= 0.001f)
                result.Points[accepted++] = PhysicsFromGlm(polygon[i] - refNormal * (separation * 0.5f));
        }
        if (accepted) result.Count = accepted;
        return result;
    }

    static glm::mat3 PhysicsInverseInertiaWorld(const Entity& entity)
    {
        if (entity.IsStatic || !entity.PhysicsEnabled || entity.FreezeRotation)
            return glm::mat3(0.0f);

        const float mass = std::max(0.001f, entity.Mass);
        const Vector3 half = PhysicsBoxHalfExtents(entity);
        glm::mat3 inertia(0.0f);
        if (entity.Collider == Entity::ColliderShape::Cylinder)
        {
            const float radiusX = half.X;
            const float radiusZ = half.Z;
            const float height = half.Y * 2.0f;
            inertia[0][0] = mass * (3.0f * radiusZ * radiusZ + height * height) / 12.0f;
            inertia[1][1] = mass * (radiusX * radiusX + radiusZ * radiusZ) * 0.25f;
            inertia[2][2] = mass * (3.0f * radiusX * radiusX + height * height) / 12.0f;
        }
        else if (entity.Collider == Entity::ColliderShape::Sphere)
        {
            // Inércia de um elipsoide maciço; funciona também com escala não uniforme.
            inertia[0][0] = mass * (half.Y * half.Y + half.Z * half.Z) / 5.0f;
            inertia[1][1] = mass * (half.X * half.X + half.Z * half.Z) / 5.0f;
            inertia[2][2] = mass * (half.X * half.X + half.Y * half.Y) / 5.0f;
        }
        else if (entity.Collider == Entity::ColliderShape::Cone)
        {
            // Cone maciço, aproximado sobre o pivô geométrico do asset (o
            // centro de massa do cone deslocado é tratado abaixo pelo eixo paralelo).
            const float height = half.Y * 2.0f;
            inertia[0][0] = mass * (0.15f * half.Z * half.Z + (3.0f / 80.0f) * height * height);
            inertia[1][1] = mass * 0.15f * (half.X * half.X + half.Z * half.Z);
            inertia[2][2] = mass * (0.15f * half.X * half.X + (3.0f / 80.0f) * height * height);
        }
        else
        {
            const float width = half.X * 2.0f;
            const float height = half.Y * 2.0f;
            const float depth = half.Z * 2.0f;
            inertia[0][0] = mass * (height * height + depth * depth) / 12.0f;
            inertia[1][1] = mass * (width * width + depth * depth) / 12.0f;
            inertia[2][2] = mass * (width * width + height * height) / 12.0f;
        }

        inertia[0][0] = std::max(inertia[0][0], 0.0001f);
        inertia[1][1] = std::max(inertia[1][1], 0.0001f);
        inertia[2][2] = std::max(inertia[2][2], 0.0001f);
        const glm::mat3 inverseInertia = glm::inverse(inertia);
        const glm::mat3 rotation = glm::mat3_cast(
            const_cast<Entity&>(entity).GetTransform().Rotation);
        const glm::mat3 worldInverseInertia =
            rotation * inverseInertia * glm::transpose(rotation);
        return worldInverseInertia;
    }

    static void PhysicsApplyImpulse(
        Entity& a,
        Entity& b,
        const Vector3& normal,
        float restitution,
        float friction,
        const Vector3& contactPoint, bool sleepA, bool sleepB)
    {
        const float inverseMassA = (a.IsStatic || !a.PhysicsEnabled || sleepA) ? 0.0f : 1.0f / std::max(0.001f, a.Mass);
        const float inverseMassB = (b.IsStatic || !b.PhysicsEnabled || sleepB) ? 0.0f : 1.0f / std::max(0.001f, b.Mass);
        const float inverseMassSum = inverseMassA + inverseMassB;
        if (inverseMassSum <= 0.0f)
        {
            return;
        }

        const Vector3 rA = PhysicsSubtract(contactPoint, PhysicsMassCenterWorld(a));
        const Vector3 rB = PhysicsSubtract(contactPoint, PhysicsMassCenterWorld(b));
        const Vector3 velocityAtA = PhysicsAddScaled(
            (a.IsStatic || !a.PhysicsEnabled || sleepA) ? Vector3(0, 0, 0) : a.Velocity, PhysicsCross((a.IsStatic || !a.PhysicsEnabled || sleepA) ? Vector3(0, 0, 0) : a.AngularVelocity, rA), 1.0f);
        const Vector3 velocityAtB = PhysicsAddScaled(
            (b.IsStatic || !b.PhysicsEnabled || sleepB) ? Vector3(0, 0, 0) : b.Velocity, PhysicsCross((b.IsStatic || !b.PhysicsEnabled || sleepB) ? Vector3(0, 0, 0) : b.AngularVelocity, rB), 1.0f);
        Vector3 relativeVelocity = PhysicsSubtract(velocityAtB, velocityAtA);
        const float normalVelocity = PhysicsDot(relativeVelocity, normal);
        const glm::mat3 inverseInertiaA = sleepA ? glm::mat3(0.0f) : PhysicsInverseInertiaWorld(a);
        const glm::mat3 inverseInertiaB = sleepB ? glm::mat3(0.0f) : PhysicsInverseInertiaWorld(b);
        const glm::vec3 normalGlm = PhysicsToGlm(normal);
        const glm::vec3 rAGlm = PhysicsToGlm(rA);
        const glm::vec3 rBGlm = PhysicsToGlm(rB);
        const float angularMass = glm::dot(normalGlm,
            glm::cross(inverseInertiaA * glm::cross(rAGlm, normalGlm), rAGlm) +
            glm::cross(inverseInertiaB * glm::cross(rBGlm, normalGlm), rBGlm));
        const float normalMass = std::max(0.0001f, inverseMassSum + angularMass);
        if (normalVelocity >= 0.0f)
        {
            // Sequential contact points can leave a small separating speed
            // after an inelastic impact. Remove only this solver-scale bounce
            // while the pair is still touching; preserve larger intentional
            // outward motion and all configured restitution.
            constexpr float inelasticSeparationThreshold = 0.35f;
            if (restitution <= 0.0f && normalVelocity < inelasticSeparationThreshold)
            {
                const float impulse = normalVelocity / normalMass;
                if (!a.IsStatic && a.PhysicsEnabled && !sleepA)
                {
                    a.Velocity = PhysicsAddScaled(a.Velocity, normal, impulse * inverseMassA);
                    a.AngularVelocity = PhysicsAddScaled(a.AngularVelocity,
                        PhysicsFromGlm(inverseInertiaA * glm::cross(rAGlm, normalGlm)), impulse);
                }
                if (!b.IsStatic && b.PhysicsEnabled && !sleepB)
                {
                    b.Velocity = PhysicsAddScaled(b.Velocity, normal, -impulse * inverseMassB);
                    b.AngularVelocity = PhysicsAddScaled(b.AngularVelocity,
                        PhysicsFromGlm(inverseInertiaB * glm::cross(rBGlm, -normalGlm)), impulse);
                }
            }
            return;
        }

        // Evita quiques perpétuos/jitter quando a velocidade relativa normal for baixa
        const float effectiveRestitution = std::abs(normalVelocity) < 0.75f
            ? 0.0f
            : std::clamp(restitution, 0.0f, 1.0f);
        const float normalImpulse =
            -(1.0f + effectiveRestitution) * normalVelocity / normalMass;
        if (!a.IsStatic && a.PhysicsEnabled && !sleepA)
        {
            a.Velocity = PhysicsAddScaled(
                a.Velocity, normal, -normalImpulse * inverseMassA);
            a.AngularVelocity = PhysicsAddScaled(
                a.AngularVelocity,
                PhysicsFromGlm(inverseInertiaA * glm::cross(rAGlm, -normalGlm)),
                normalImpulse);
        }
        if (!b.IsStatic && b.PhysicsEnabled && !sleepB)
        {
            b.Velocity = PhysicsAddScaled(
                b.Velocity, normal, normalImpulse * inverseMassB);
            b.AngularVelocity = PhysicsAddScaled(
                b.AngularVelocity,
                PhysicsFromGlm(inverseInertiaB * glm::cross(rBGlm, normalGlm)),
                normalImpulse);
        }

        // Coulomb friction removes tangential motion at the contact.
        relativeVelocity = PhysicsSubtract(
            PhysicsAddScaled((b.IsStatic || !b.PhysicsEnabled || sleepB) ? Vector3(0, 0, 0) : b.Velocity, PhysicsCross((b.IsStatic || !b.PhysicsEnabled || sleepB) ? Vector3(0, 0, 0) : b.AngularVelocity, rB), 1.0f),
            PhysicsAddScaled((a.IsStatic || !a.PhysicsEnabled || sleepA) ? Vector3(0, 0, 0) : a.Velocity, PhysicsCross((a.IsStatic || !a.PhysicsEnabled || sleepA) ? Vector3(0, 0, 0) : a.AngularVelocity, rA), 1.0f));
        const float updatedNormalVelocity = PhysicsDot(relativeVelocity, normal);
        Vector3 tangent(
            relativeVelocity.X - normal.X * updatedNormalVelocity,
            relativeVelocity.Y - normal.Y * updatedNormalVelocity,
            relativeVelocity.Z - normal.Z * updatedNormalVelocity
        );
        if (PhysicsLengthSquared(tangent) <= 0.000001f)
        {
            return;
        }

        tangent = PhysicsNormalizeOr(tangent, Vector3(0.0f, 0.0f, 0.0f));
        const glm::vec3 tangentGlm = PhysicsToGlm(tangent);
        const float tangentAngularMass = glm::dot(tangentGlm,
            glm::cross(inverseInertiaA * glm::cross(rAGlm, tangentGlm), rAGlm) +
            glm::cross(inverseInertiaB * glm::cross(rBGlm, tangentGlm), rBGlm));
        float tangentImpulse = -PhysicsDot(relativeVelocity, tangent) /
            std::max(0.0001f, inverseMassSum + tangentAngularMass);
        const float maximumTangentImpulse =
            normalImpulse * std::clamp(friction, 0.0f, 1.0f);
        tangentImpulse = std::clamp(
            tangentImpulse,
            -maximumTangentImpulse,
            maximumTangentImpulse
        );

        if (!a.IsStatic && a.PhysicsEnabled && !sleepA)
        {
            a.Velocity = PhysicsAddScaled(
                a.Velocity, tangent, -tangentImpulse * inverseMassA);
            a.AngularVelocity = PhysicsAddScaled(
                a.AngularVelocity,
                PhysicsFromGlm(inverseInertiaA * glm::cross(rAGlm, -tangentGlm)),
                tangentImpulse);
        }
        if (!b.IsStatic && b.PhysicsEnabled && !sleepB)
        {
            b.Velocity = PhysicsAddScaled(
                b.Velocity, tangent, tangentImpulse * inverseMassB);
            b.AngularVelocity = PhysicsAddScaled(
                b.AngularVelocity,
                PhysicsFromGlm(inverseInertiaB * glm::cross(rBGlm, tangentGlm)),
                tangentImpulse);
        }
    }
}

void PhysicsWorld::Step2D(Scene& scene, float fixedDeltaTime)
{
    BeginSleepStep(scene, true);
    auto& entities = scene.GetEntities();
    constexpr float gravity = -9.81f;
    constexpr int solverIterations = 24;

    struct Body2D
    {
        size_t EntityIndex = 0;
        float X = 0.0f, Y = 0.0f;
        float HalfX = 0.0f, HalfY = 0.0f;
        float BroadHalfY = 0.0f;
        float Angle = 0.0f;
        float Radius = 0.0f;
        float MinX = 0.0f, MaxX = 0.0f;
        bool Circle = false;
        bool Dynamic = false;
    };
    struct Contact2D
    {
        float NormalX = 0.0f, NormalY = 1.0f;
        float Penetration = 0.0f;
        float PointX = 0.0f, PointY = 0.0f;
        float SecondX = 0.0f, SecondY = 0.0f;
        bool HasSecond = false;
    };
    struct CollisionEvent2D
    {
        uint64_t A = 0, B = 0;
        int Type = 0;
        float X = 0.0f, Y = 0.0f;
        float NormalX = 0.0f, NormalY = 1.0f;
        float Impulse = 0.0f;
    };

    // Integrate only 2D rigid bodies. Plain sprites do not acquire a dynamic
    // body implicitly; collider-only sprites still act as static surfaces.
    bool hasDynamicBody = false;
    for (Entity& entity : entities)
    {
        if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel ||
            !entity.Active || !entity.PhysicsEnabled)
            continue;
        if (!entity.IsStatic && IsSleeping(entity.GetID()))
        {
            hasDynamicBody = true;
            continue;
        }
        Transform& transform = entity.GetTransform();
        transform.Position.Z = 0.0f;
        entity.Velocity.Z = 0.0f;
        entity.AngularVelocity.X = 0.0f;
        entity.AngularVelocity.Y = 0.0f;
        transform.EulerRotation.X = 0.0f;
        transform.EulerRotation.Y = 0.0f;
        const float angle = glm::eulerAngles(glm::normalize(transform.Rotation)).z;
        transform.Rotation = glm::angleAxis(angle, glm::vec3(0.0f, 0.0f, 1.0f));
        transform.EulerRotation.Z = glm::degrees(angle);
        if (entity.IsStatic)
            continue;
        hasDynamicBody = true;

        if (entity.UseGravity)
            entity.Velocity.Y += gravity * fixedDeltaTime;
        const float damping = std::exp(-0.025f * fixedDeltaTime);
        entity.Velocity.X *= damping;
        entity.Velocity.Y *= damping;
        transform.Position.X += entity.Velocity.X * fixedDeltaTime;
        transform.Position.Y += entity.Velocity.Y * fixedDeltaTime;
        if (!entity.FreezeRotation)
        {
            entity.AngularVelocity.Z *= std::exp(-0.35f * fixedDeltaTime);
            const float nextAngle = angle + entity.AngularVelocity.Z * fixedDeltaTime;
            const Vector3 oldCenter = PhysicsMassCenterWorld(entity);
            transform.Rotation = glm::angleAxis(nextAngle, glm::vec3(0.0f, 0.0f, 1.0f));
            const Vector3 newCenter = PhysicsMassCenterWorld(entity);
            transform.Position.X += oldCenter.X - newCenter.X;
            transform.Position.Y += oldCenter.Y - newCenter.Y;
            transform.EulerRotation.Z = glm::degrees(nextAngle);
        }
        else
            entity.AngularVelocity.Z = 0.0f;
    }

    PhysicsSweepStaticBoxes(entities, fixedDeltaTime, true);

    if (!hasDynamicBody)
    {
        for (const auto& [previousPair, entityIDs] : m_ContactPairs)
        {
            (void)previousPair;
            if (!scene.FindEntityByID(entityIDs.first) ||
                !scene.FindEntityByID(entityIDs.second))
                continue;
            EmitCollisionEvent(entityIDs.first, entityIDs.second, 2);
            EmitCollisionEvent(entityIDs.second, entityIDs.first, 2);
        }
        m_ContactPairs.clear();
        return;
    }

    auto buildBody = [&](size_t index, Body2D& body) -> bool
    {
        Entity& entity = entities[index];
        if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel ||
            entity.IsGlobalLight() || entity.HasUI() || entity.HasCamera() ||
            !entity.Active || !entity.ColliderEnabled)
            return false;
        const Transform& transform = entity.GetTransform();
        body.EntityIndex = index;
        const Vector3 shapeCenter = PhysicsShapeCenterWorld(entity);
        body.X = shapeCenter.X;
        body.Y = shapeCenter.Y;
        const Vector3 shapeHalf = PhysicsBoxHalfExtents(entity);
        const float scaleX = shapeHalf.X * 2.0f;
        const float scaleY = shapeHalf.Y * 2.0f;
        body.Angle = glm::eulerAngles(glm::normalize(transform.Rotation)).z;
        body.Circle = entity.Collider == Entity::ColliderShape::Sphere;
        body.Dynamic = entity.PhysicsEnabled && !entity.IsStatic;
        if (body.Circle)
        {
            body.Radius = std::max(scaleX, scaleY) * 0.5f;
            body.HalfX = body.Radius;
            body.HalfY = body.Radius;
        }
        else
        {
            body.HalfX = scaleX * 0.5f;
            body.HalfY = scaleY * 0.5f;
            body.Radius = 0.0f;
        }
        const float c = std::abs(std::cos(body.Angle));
        const float s = std::abs(std::sin(body.Angle));
        const float worldHalfX = body.Circle ? body.Radius : c * body.HalfX + s * body.HalfY;
        body.BroadHalfY = body.Circle ? body.Radius : s * body.HalfX + c * body.HalfY;
        // The solver can move a dynamic body into a neighbour during this
        // substep. Include its maximum correction in the candidate bounds.
        const float padding = body.Dynamic ? 0.25f : 0.0f;
        body.BroadHalfY += padding;
        body.MinX = body.X - worldHalfX - padding;
        body.MaxX = body.X + worldHalfX + padding;
        return true;
    };

    auto computeContact = [&](const Body2D& a, const Body2D& b, Contact2D& contact) -> bool
    {
        // Smart Mesh in 2D follows the projected source triangles, including
        // concave outlines. Other collider choices retain their own shapes.
        auto hasTriangles = [&](const Body2D& body)
        {
            const Entity& entity = entities[body.EntityIndex];
            if (entity.Collider != Entity::ColliderShape::SmartMesh) return false;
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            return mesh && mesh->HasCpuGeometry() && mesh->GetPrimitiveType() == GL_TRIANGLES;
        };
        const bool meshA = hasTriangles(a), meshB = hasTriangles(b);
        if (meshA || meshB)
        {
            struct Polygon { std::array<glm::vec2, 4> P; size_t Count; };
            auto polygons = [&](const Body2D& body, bool isMesh)
            {
                std::vector<Polygon> result;
                if (isMesh)
                {
                    const Entity& entity = entities[body.EntityIndex];
                    const Transform& t = const_cast<Entity&>(entity).GetTransform();
                    const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
                    const auto& vertices = mesh->GetVertices();
                    const size_t count = std::min<size_t>(mesh->GetVertexCount(), vertices.size());
                    const float cs = std::cos(body.Angle), sn = std::sin(body.Angle);
                    auto project = [&](const Vertex& v)
                    {
                        const float x = v.X * t.Scale.X, y = v.Y * t.Scale.Y;
                        return glm::vec2(t.Position.X + cs*x - sn*y, t.Position.Y + sn*x + cs*y);
                    };
                    for (size_t i = 0; i + 2 < count; i += 3)
                        result.push_back({{project(vertices[i]), project(vertices[i+1]),
                                           project(vertices[i+2]), glm::vec2(0)}, 3});
                }
                else
                {
                    const glm::vec2 center(body.X, body.Y);
                    const glm::vec2 x(std::cos(body.Angle)*body.HalfX, std::sin(body.Angle)*body.HalfX);
                    const glm::vec2 y(-std::sin(body.Angle)*body.HalfY, std::cos(body.Angle)*body.HalfY);
                    result.push_back({{center-x-y, center+x-y, center+x+y, center-x+y}, 4});
                }
                return result;
            };
            const auto pa = polygons(a, meshA), pb = polygons(b, meshB);
            bool found = false;
            float deepest = 0.0f;
            for (const Polygon& p : pa) for (const Polygon& q : pb)
            {
                float minimum = std::numeric_limits<float>::max();
                glm::vec2 normal(0, 1);
                auto test = [&](glm::vec2 axis)
                {
                    const float length = glm::length(axis);
                    if (length < 1e-6f) return true;
                    axis /= length;
                    auto interval = [&](const Polygon& poly, const Body2D& body, float& lo, float& hi)
                    {
                        if (body.Circle)
                        {
                            const float c = glm::dot(glm::vec2(body.X, body.Y), axis);
                            lo = c - body.Radius; hi = c + body.Radius;
                            return;
                        }
                        lo = hi = glm::dot(poly.P[0], axis);
                        for (size_t i = 1; i < poly.Count; ++i)
                        {
                            const float d = glm::dot(poly.P[i], axis);
                            lo = std::min(lo, d); hi = std::max(hi, d);
                        }
                    };
                    float al, ah, bl, bh;
                    interval(p, a, al, ah); interval(q, b, bl, bh);
                    const float forward = ah - bl, backward = bh - al;
                    if (forward <= 0 || backward <= 0) return false;
                    const float depth = std::min(forward, backward);
                    if (depth < minimum)
                    {
                        minimum = depth;
                        normal = forward < backward ? axis : -axis;
                    }
                    return true;
                };
                auto edges = [&](const Polygon& poly, bool circle)
                {
                    if (circle) return true;
                    for (size_t i = 0; i < poly.Count; ++i)
                    {
                        const glm::vec2 e = poly.P[(i+1)%poly.Count] - poly.P[i];
                        if (!test(glm::vec2(-e.y, e.x))) return false;
                    }
                    return true;
                };
                if (!edges(p, a.Circle) || !edges(q, b.Circle)) continue;
                if (a.Circle || b.Circle)
                {
                    const Polygon& poly = a.Circle ? q : p;
                    const Body2D& circle = a.Circle ? a : b;
                    const glm::vec2 center(circle.X, circle.Y);
                    size_t nearest = 0;
                    for (size_t i = 1; i < poly.Count; ++i)
                        if (glm::dot(poly.P[i]-center, poly.P[i]-center) <
                            glm::dot(poly.P[nearest]-center, poly.P[nearest]-center)) nearest = i;
                    if (!test(poly.P[nearest] - center)) continue;
                }
                if (minimum <= deepest) continue;
                auto feature = [&](const Polygon& poly, const Body2D& body, glm::vec2 direction)
                {
                    if (body.Circle) return glm::vec2(body.X, body.Y) + direction * body.Radius;
                    float maxDot = -std::numeric_limits<float>::max();
                    for (size_t i = 0; i < poly.Count; ++i)
                        maxDot = std::max(maxDot, glm::dot(poly.P[i], direction));
                    glm::vec2 sum(0); float n = 0;
                    for (size_t i = 0; i < poly.Count; ++i)
                        if (maxDot - glm::dot(poly.P[i], direction) < 0.0001f)
                        { sum += poly.P[i]; n += 1; }
                    return sum / n;
                };
                const glm::vec2 point = (feature(p, a, normal) + feature(q, b, -normal)) * 0.5f;
                contact.NormalX = normal.x; contact.NormalY = normal.y;
                contact.Penetration = minimum; contact.PointX = point.x; contact.PointY = point.y;
                deepest = minimum; found = true;
            }
            return found;
        }
        if (a.Circle && b.Circle)
        {
            const float dx = b.X - a.X, dy = b.Y - a.Y;
            const float distanceSq = dx * dx + dy * dy;
            const float radii = a.Radius + b.Radius;
            if (distanceSq >= radii * radii)
                return false;
            const float distance = std::sqrt(std::max(distanceSq, 1.0e-8f));
            contact.NormalX = distance > 1.0e-4f ? dx / distance : 1.0f;
            contact.NormalY = distance > 1.0e-4f ? dy / distance : 0.0f;
            contact.Penetration = radii - distance;
            contact.PointX = a.X + contact.NormalX * (a.Radius - contact.Penetration * 0.5f);
            contact.PointY = a.Y + contact.NormalY * (a.Radius - contact.Penetration * 0.5f);
            return true;
        }

        auto circleBox = [](const Body2D& circle, const Body2D& box,
                            float& nx, float& ny, float& penetration,
                            float& pointX, float& pointY) -> bool
        {
            const float c = std::cos(box.Angle), s = std::sin(box.Angle);
            const float dxWorld = circle.X - box.X, dyWorld = circle.Y - box.Y;
            const float localX = c * dxWorld + s * dyWorld;
            const float localY = -s * dxWorld + c * dyWorld;
            const float closestX = std::clamp(localX, -box.HalfX, box.HalfX);
            const float closestY = std::clamp(localY, -box.HalfY, box.HalfY);
            float dx = closestX - localX, dy = closestY - localY;
            const bool inside = dx * dx + dy * dy <= 1.0e-8f;
            const float distanceSq = dx * dx + dy * dy;
            if (distanceSq > circle.Radius * circle.Radius)
                return false;
            if (distanceSq > 1.0e-8f)
            {
                const float distance = std::sqrt(distanceSq);
                dx /= distance;
                dy /= distance;
                penetration = circle.Radius - distance;
            }
            else
            {
                const float toLeft = localX + box.HalfX;
                const float toRight = box.HalfX - localX;
                const float toBottom = localY + box.HalfY;
                const float toTop = box.HalfY - localY;
                const float nearest = std::min({ toLeft, toRight, toBottom, toTop });
                if (nearest == toLeft)      { dx = -1.0f; dy = 0.0f; }
                else if (nearest == toRight){ dx = 1.0f; dy = 0.0f; }
                else if (nearest == toBottom){ dx = 0.0f; dy = -1.0f; }
                else                        { dx = 0.0f; dy = 1.0f; }
                penetration = circle.Radius + nearest;
                // The normal points from the circle toward the box interior
                // so subtracting it separates an embedded circle outward.
                dx = -dx;
                dy = -dy;
            }
            nx = c * dx - s * dy;
            ny = s * dx + c * dy;
            const float pointDistance = inside ? -(penetration * 0.5f) : circle.Radius - penetration * 0.5f;
            const float localPointX = localX + dx * pointDistance;
            const float localPointY = localY + dy * pointDistance;
            pointX = box.X + c * localPointX - s * localPointY;
            pointY = box.Y + s * localPointX + c * localPointY;
            return true;
        };

        if (a.Circle || b.Circle)
        {
            float nx = 0.0f, ny = 1.0f, penetration = 0.0f;
            float pointX = 0.0f, pointY = 0.0f;
            const bool hit = a.Circle
                ? circleBox(a, b, nx, ny, penetration, pointX, pointY)
                : circleBox(b, a, nx, ny, penetration, pointX, pointY);
            if (!hit)
                return false;
            contact.NormalX = a.Circle ? nx : -nx;
            contact.NormalY = a.Circle ? ny : -ny;
            contact.Penetration = penetration;
            contact.PointX = pointX;
            contact.PointY = pointY;
            return true;
        }

        const float ax[2] = { std::cos(a.Angle), std::sin(a.Angle) };
        const float ay[2] = { -std::sin(a.Angle), std::cos(a.Angle) };
        const float bx[2] = { std::cos(b.Angle), std::sin(b.Angle) };
        const float by[2] = { -std::sin(b.Angle), std::cos(b.Angle) };
        const float deltaX = b.X - a.X, deltaY = b.Y - a.Y;
        float bestOverlap = std::numeric_limits<float>::max();
        float normalX = 0.0f, normalY = 1.0f;
        const float* axes[4] = { ax, ay, bx, by };
        for (const float* axis : axes)
        {
            const float projection = deltaX * axis[0] + deltaY * axis[1];
            const float radiusA = a.HalfX * std::abs(ax[0] * axis[0] + ax[1] * axis[1]) +
                                  a.HalfY * std::abs(ay[0] * axis[0] + ay[1] * axis[1]);
            const float radiusB = b.HalfX * std::abs(bx[0] * axis[0] + bx[1] * axis[1]) +
                                  b.HalfY * std::abs(by[0] * axis[0] + by[1] * axis[1]);
            const float overlap = radiusA + radiusB - std::abs(projection);
            if (overlap <= 0.0f)
                return false;
            if (overlap < bestOverlap)
            {
                bestOverlap = overlap;
                const float sign = projection >= 0.0f ? 1.0f : -1.0f;
                normalX = axis[0] * sign;
                normalY = axis[1] * sign;
            }
        }

        // Exact coincident boxes have no geometric direction to separate
        // along. A deterministic pair-specific axis and sign avoids sending
        // every body in a dense initial overlap toward the same side of a
        // room. The chosen direction is still checked against both box
        // projections, so this only resolves the ambiguous normal.
        if (deltaX * deltaX + deltaY * deltaY < 1.0e-8f)
        {
            const uint64_t idA = entities[a.EntityIndex].GetID();
            const uint64_t idB = entities[b.EntityIndex].GetID();
            const uint64_t pairHash = PhysicsPairKey(idA, idB);
            const float* axis = axes[(pairHash >> 1u) & 1u];
            const float radiusA = a.HalfX * std::abs(ax[0] * axis[0] + ax[1] * axis[1]) +
                                  a.HalfY * std::abs(ay[0] * axis[0] + ay[1] * axis[1]);
            const float radiusB = b.HalfX * std::abs(bx[0] * axis[0] + bx[1] * axis[1]) +
                                  b.HalfY * std::abs(by[0] * axis[0] + by[1] * axis[1]);
            bestOverlap = radiusA + radiusB;
            const float sign = (pairHash & 1u) ? -1.0f : 1.0f;
            normalX = axis[0] * sign;
            normalY = axis[1] * sign;
        }

        const float tangentX = -normalY, tangentY = normalX;
        auto supportFeatureInterval = [&](const Body2D& body,
                                          const float* axisX,
                                          const float* axisY,
                                          float supportDirection,
                                          float& minimum,
                                          float& maximum)
        {
            float featureCenter = body.X * tangentX + body.Y * tangentY;
            float featureHalfLength = 0.0f;
            const float axisNormal[2] = {
                axisX[0] * normalX + axisX[1] * normalY,
                axisY[0] * normalX + axisY[1] * normalY
            };
            const float axisTangent[2] = {
                axisX[0] * tangentX + axisX[1] * tangentY,
                axisY[0] * tangentX + axisY[1] * tangentY
            };
            const float extents[2] = { body.HalfX, body.HalfY };
            for (int axis = 0; axis < 2; ++axis)
            {
                if (std::abs(axisNormal[axis]) < 0.0001f)
                    featureHalfLength += extents[axis] * std::abs(axisTangent[axis]);
                else
                    featureCenter += (axisNormal[axis] * supportDirection >= 0.0f
                        ? extents[axis] : -extents[axis]) * axisTangent[axis];
            }
            minimum = featureCenter - featureHalfLength;
            maximum = featureCenter + featureHalfLength;
        };
        float featureAMin = 0.0f, featureAMax = 0.0f;
        float featureBMin = 0.0f, featureBMax = 0.0f;
        supportFeatureInterval(a, ax, ay, 1.0f, featureAMin, featureAMax);
        supportFeatureInterval(b, bx, by, -1.0f, featureBMin, featureBMax);
        const float tangentMin = std::max(featureAMin, featureBMin);
        const float tangentMax = std::min(featureAMax, featureBMax);
        const float tangentPoint = (tangentMin + tangentMax) * 0.5f;
        const float centerAOnNormal = a.X * normalX + a.Y * normalY;
        const float centerBOnNormal = b.X * normalX + b.Y * normalY;
        const float radiusANormal = a.HalfX * std::abs(ax[0] * normalX + ax[1] * normalY) +
                                    a.HalfY * std::abs(ay[0] * normalX + ay[1] * normalY);
        const float radiusBNormal = b.HalfX * std::abs(bx[0] * normalX + bx[1] * normalY) +
                                    b.HalfY * std::abs(by[0] * normalX + by[1] * normalY);
        const float normalPoint = (centerAOnNormal + radiusANormal +
                                   centerBOnNormal - radiusBNormal) * 0.5f;
        contact.NormalX = normalX;
        contact.NormalY = normalY;
        contact.Penetration = bestOverlap;
        contact.PointX = normalX * normalPoint + tangentX * tangentPoint;
        contact.PointY = normalY * normalPoint + tangentY * tangentPoint;
        if (tangentMax - tangentMin > 0.001f)
        {
            contact.PointX = normalX * normalPoint + tangentX * tangentMin;
            contact.PointY = normalY * normalPoint + tangentY * tangentMin;
            contact.SecondX = normalX * normalPoint + tangentX * tangentMax;
            contact.SecondY = normalY * normalPoint + tangentY * tangentMax;
            contact.HasSecond = true;
        }
        // A perfectly centered, axis-aligned vertical stack has a symmetric
        // support patch. Using its midpoint avoids injecting a tiny torque
        // from two independently solved edge points when both bodies start
        // with exactly aligned centers. Off-center or rotated contacts keep
        // the full two-point manifold and can still tip naturally.
        if (contact.HasSecond && std::abs(normalX) < 1.0e-4f &&
            std::abs(std::abs(normalY) - 1.0f) < 1.0e-4f &&
            std::abs(std::sin(a.Angle)) < 1.0e-4f &&
            std::abs(std::sin(b.Angle)) < 1.0e-4f &&
            std::abs(a.X - b.X) < 1.0e-4f)
        {
            contact.PointX = (a.X + b.X) * 0.5f;
            contact.HasSecond = false;
        }
        return true;
    };

    auto inverseInertia = [](const Entity& entity)
    {
        if (entity.IsStatic || entity.FreezeRotation)
            return 0.0f;
        const Vector3 half = PhysicsBoxHalfExtents(entity);
        const float width = half.X * 2.0f;
        const float height = half.Y * 2.0f;
        const float mass = std::max(0.001f, entity.Mass);
        const float inertia = entity.Collider == Entity::ColliderShape::Sphere
            ? 0.5f * mass * std::pow(std::max(width, height) * 0.5f, 2.0f)
            : mass * (width * width + height * height) / 12.0f;
        return 1.0f / std::max(0.0001f, inertia);
    };

    auto cross2 = [](float rx, float ry, float vx, float vy)
    {
        return rx * vy - ry * vx;
    };

    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> currentContacts;
    currentContacts.reserve(std::max(m_ContactPairs.size(), entities.size()));
    std::unordered_map<uint64_t, CollisionEvent2D> collisionEvents;
    std::vector<Body2D> bodies;
    bodies.reserve(entities.size());

    for (size_t i = 0; i < entities.size(); ++i)
    {
        Body2D body;
        if (buildBody(i, body))
            bodies.push_back(body);
    }
    std::sort(bodies.begin(), bodies.end(), [](const Body2D& a, const Body2D& b)
    {
        return a.MinX != b.MinX ? a.MinX < b.MinX : a.EntityIndex < b.EntityIndex;
    });

    // Candidate broadphase is built once per fixed step. The solver refreshes
    // each candidate's exact shape every iteration, avoiding 8 full rebuilds
    // and sorts while still converging contacts at the original iteration count.
    std::vector<std::pair<size_t, size_t>> candidatePairs;
    candidatePairs.reserve(bodies.size() * 2);
    for (size_t i = 0; i < bodies.size(); ++i)
    {
        const Body2D& broadA = bodies[i];
        for (size_t j = i + 1; j < bodies.size() && bodies[j].MinX <= broadA.MaxX; ++j)
        {
            const Body2D& broadB = bodies[j];
            if ((!broadA.Dynamic && !broadB.Dynamic) ||
                !PhysicsLayersAllowCollision(entities[broadA.EntityIndex], entities[broadB.EntityIndex]) ||
                std::abs(broadB.Y - broadA.Y) > broadA.BroadHalfY + broadB.BroadHalfY)
                continue;
            candidatePairs.emplace_back(i, j);
        }
    }
    std::sort(candidatePairs.begin(), candidatePairs.end(),
              [&](const std::pair<size_t, size_t>& lhs, const std::pair<size_t, size_t>& rhs)
    {
        const float minYLhs = std::min(bodies[lhs.first].Y, bodies[lhs.second].Y);
        const float minYRhs = std::min(bodies[rhs.first].Y, bodies[rhs.second].Y);
        return minYLhs < minYRhs;
    });

    std::vector<size_t> staticBodyIndices;
    staticBodyIndices.reserve(bodies.size());
    for (size_t i = 0; i < bodies.size(); ++i)
    {
        if (!bodies[i].Dynamic)
            staticBodyIndices.push_back(i);
    }

    // Position corrections share a per-body budget across all contacts.
    std::vector<float> correctionUsed(entities.size(), 0.0f);
    for (int iteration = 0; iteration < solverIterations; ++iteration)
    {
        if (iteration > 0)
        {
            for (Body2D& body : bodies)
            {
                Body2D updated;
                if (buildBody(body.EntityIndex, updated))
                    body = updated;
            }
        }

        for (const auto& pair : candidatePairs)
        {
                Body2D& broadA = bodies[pair.first];
                Body2D& broadB = bodies[pair.second];
                Entity& a = entities[broadA.EntityIndex];
                Entity& b = entities[broadB.EntityIndex];
                if (broadA.MaxX < broadB.MinX || broadB.MaxX < broadA.MinX ||
                    std::abs(broadB.Y - broadA.Y) >
                        broadA.BroadHalfY + broadB.BroadHalfY)
                    continue;
                if (iteration > 0 && (a.IsTrigger || b.IsTrigger)) continue;
                if (iteration > 0 &&
                    (IsSleeping(a.GetID()) || !broadA.Dynamic) &&
                    (IsSleeping(b.GetID()) || !broadB.Dynamic))
                    continue;
                if (!PhysicsLayersAllowCollision(a, b))
                    continue;
                Contact2D contact;
                const uint64_t idA = a.GetID(), idB = b.GetID();
                const uint64_t pairKey = PhysicsPairKey(idA, idB);
                Vector3 cachedNormal, cachedPoint;
                float cachedDepth = 0;
                if (GetRestingContact(a, b, pairKey, cachedNormal, cachedPoint, cachedDepth))
                {
                    contact.NormalX = cachedNormal.X; contact.NormalY = cachedNormal.Y;
                    contact.PointX = cachedPoint.X; contact.PointY = cachedPoint.Y;
                    contact.Penetration = cachedDepth;
                }
                else
                {
                    if (!computeContact(broadA, broadB, contact)) continue;
                    CacheRestingContact(a, b, pairKey,
                        Vector3(contact.NormalX, contact.NormalY, 0),
                        Vector3(contact.PointX, contact.PointY, 0), contact.Penetration);
                }
                currentContacts.emplace(pairKey, std::make_pair(idA, idB));
                if (collisionEvents.find(pairKey) == collisionEvents.end())
                {
                    const auto previous = m_ContactPairs.find(pairKey);
                    const bool isTrigger = a.IsTrigger || b.IsTrigger;
                    const int eventType = isTrigger
                        ? (previous == m_ContactPairs.end() ? 3 : 4)
                        : (previous == m_ContactPairs.end() ? 0 : 1);
                    collisionEvents.emplace(pairKey, CollisionEvent2D{
                        idA, idB, eventType, contact.PointX, contact.PointY,
                        contact.NormalX, contact.NormalY, 0.0f });
                }

                // Triggeres informam scripts sem alterar velocidade, posição,
                // atrito ou repouso dos corpos que se sobrepõem.
                if (a.IsTrigger || b.IsTrigger)
                    continue;

                UpdateSleepingContact(a, b, Vector3(contact.NormalX, contact.NormalY, 0), contact.Penetration);
                const bool solveA = broadA.Dynamic && !IsSleeping(a.GetID());
                const bool solveB = broadB.Dynamic && !IsSleeping(b.GetID());
                const float inverseMassA = solveA ? 1.0f / std::max(0.001f, a.Mass) : 0.0f;
                const float inverseMassB = solveB ? 1.0f / std::max(0.001f, b.Mass) : 0.0f;
                const float inverseMassSum = inverseMassA + inverseMassB;
                if (inverseMassSum <= 0.0f)
                    continue;

                const int pointCount = contact.HasSecond ? 2 : 1;
                for (int pointIndex = 0; pointIndex < pointCount; ++pointIndex)
                {
                    const float pointX = pointIndex == 0 ? contact.PointX : contact.SecondX;
                    const float pointY = pointIndex == 0 ? contact.PointY : contact.SecondY;
                const float rAx = pointX - broadA.X;
                const float rAy = pointY - broadA.Y;
                const float rBx = pointX - broadB.X;
                const float rBy = pointY - broadB.Y;
                const float invInertiaA = solveA ? inverseInertia(a) : 0.0f;
                const float invInertiaB = solveB ? inverseInertia(b) : 0.0f;
                auto relativeAtContact = [&]()
                {
                    const float velocityAx = solveA ? a.Velocity.X - a.AngularVelocity.Z * rAy : 0.0f;
                    const float velocityAy = solveA ? a.Velocity.Y + a.AngularVelocity.Z * rAx : 0.0f;
                    const float velocityBx = solveB ? b.Velocity.X - b.AngularVelocity.Z * rBy : 0.0f;
                    const float velocityBy = solveB ? b.Velocity.Y + b.AngularVelocity.Z * rBx : 0.0f;
                    return std::pair<float, float>(velocityBx - velocityAx,
                                                   velocityBy - velocityAy);
                };
                auto relative = relativeAtContact();
                const float normalSpeed = relative.first * contact.NormalX +
                                          relative.second * contact.NormalY;
                float normalImpulse = 0.0f;
                if (normalSpeed < 0.0f)
                {
                    const float restitution = iteration == 0 && std::abs(normalSpeed) > 0.75f
                        ? std::min(std::clamp(a.Restitution, 0.0f, 1.0f),
                                   std::clamp(b.Restitution, 0.0f, 1.0f))
                        : 0.0f;
                    const float armA = cross2(rAx, rAy, contact.NormalX, contact.NormalY);
                    const float armB = cross2(rBx, rBy, contact.NormalX, contact.NormalY);
                    const float effectiveMass = inverseMassSum +
                        armA * armA * invInertiaA + armB * armB * invInertiaB;
                    normalImpulse = -(1.0f + restitution) * normalSpeed /
                                    std::max(0.0001f, effectiveMass);
                    if (solveA)
                    {
                        a.Velocity.X -= contact.NormalX * normalImpulse * inverseMassA;
                        a.Velocity.Y -= contact.NormalY * normalImpulse * inverseMassA;
                        a.AngularVelocity.Z -= armA * normalImpulse * invInertiaA;
                    }
                    if (solveB)
                    {
                        b.Velocity.X += contact.NormalX * normalImpulse * inverseMassB;
                        b.Velocity.Y += contact.NormalY * normalImpulse * inverseMassB;
                        b.AngularVelocity.Z += armB * normalImpulse * invInertiaB;
                    }
                    collisionEvents[pairKey].Impulse = std::max(
                        collisionEvents[pairKey].Impulse, normalImpulse);
                }

                relative = relativeAtContact();
                const float tangentX = relative.first -
                                       (relative.first * contact.NormalX + relative.second * contact.NormalY) * contact.NormalX;
                const float tangentY = relative.second -
                                       (relative.first * contact.NormalX + relative.second * contact.NormalY) * contact.NormalY;
                const float tangentLength = std::sqrt(tangentX * tangentX + tangentY * tangentY);
                if (normalImpulse > 0.0f && tangentLength > 1.0e-5f)
                {
                    const float tx = tangentX / tangentLength, ty = tangentY / tangentLength;
                    const float friction = std::sqrt(
                        std::clamp(a.Friction, 0.0f, 1.0f) *
                        std::clamp(b.Friction, 0.0f, 1.0f));
                    const float tangentArmA = cross2(rAx, rAy, tx, ty);
                    const float tangentArmB = cross2(rBx, rBy, tx, ty);
                    const float tangentMass = inverseMassSum +
                        tangentArmA * tangentArmA * invInertiaA +
                        tangentArmB * tangentArmB * invInertiaB;
                    const float tangentImpulse = std::clamp(
                        -(relative.first * tx + relative.second * ty) /
                            std::max(0.0001f, tangentMass),
                        -normalImpulse * friction, normalImpulse * friction);
                    if (solveA)
                    {
                        a.Velocity.X -= tx * tangentImpulse * inverseMassA;
                        a.Velocity.Y -= ty * tangentImpulse * inverseMassA;
                        a.AngularVelocity.Z -= tangentArmA * tangentImpulse * invInertiaA;
                    }
                    if (solveB)
                    {
                        b.Velocity.X += tx * tangentImpulse * inverseMassB;
                        b.Velocity.Y += ty * tangentImpulse * inverseMassB;
                        b.AngularVelocity.Z += tangentArmB * tangentImpulse * invInertiaB;
                    }
                }

                }

                constexpr float penetrationSlop = 0.001f;
                const float correction = std::max(0.0f, contact.Penetration - penetrationSlop) *
                    0.35f / inverseMassSum;
                if (solveA)
                {
                    const float distance = PhysicsLimitPositionCorrection(
                        a, correction * inverseMassA, correctionUsed[broadA.EntityIndex], true);
                    const float dx = -contact.NormalX * distance, dy = -contact.NormalY * distance;
                    a.GetTransform().Position.X += dx;
                    a.GetTransform().Position.Y += dy;
                    broadA.X += dx;
                    broadA.Y += dy;
                }
                if (solveB)
                {
                    const float distance = PhysicsLimitPositionCorrection(
                        b, correction * inverseMassB, correctionUsed[broadB.EntityIndex], true);
                    const float dx = contact.NormalX * distance, dy = contact.NormalY * distance;
                    b.GetTransform().Position.X += dx;
                    b.GetTransform().Position.Y += dy;
                    broadB.X += dx;
                    broadB.Y += dy;
                }
        }
    }

    // Final static containment pass: catch any dynamic body pushed into a static
    // wall/floor during multi-body depenetration so nothing tunnels out of enclosures.
    if (!staticBodyIndices.empty())
    {
        std::vector<float> containmentCorrectionUsed(entities.size(), 0.0f);
        for (int containmentPass = 0; containmentPass < 4; ++containmentPass)
        for (Body2D& body : bodies)
        {
            if (!body.Dynamic)
                continue;
            Body2D updated;
            if (!buildBody(body.EntityIndex, updated))
                continue;
            body = updated;
            Entity& dyn = entities[body.EntityIndex];
            // Triggers report overlap only. The containment safety pass runs
            // after the regular solver and must not silently depenetrate them.
            if (dyn.IsTrigger)
                continue;
            for (size_t staticIdx : staticBodyIndices)
            {
                const Body2D& wall = bodies[staticIdx];
                Entity& wallEntity = entities[wall.EntityIndex];
                if (wallEntity.IsTrigger || !PhysicsLayersAllowCollision(dyn, wallEntity))
                    continue;
                if (wall.MaxX < body.MinX || wall.MinX > body.MaxX ||
                    std::abs(wall.Y - body.Y) > wall.BroadHalfY + body.BroadHalfY)
                    continue;
                Contact2D wallContact;
                if (!computeContact(body, wall, wallContact))
                    continue;
                constexpr float containmentThreshold = 0.03f;
                if (wallContact.Penetration > containmentThreshold &&
                    body.EntityIndex < containmentCorrectionUsed.size())
                {
                    // Keep a separate, bounded budget for enclosure walls. A
                    // dense pile may exhaust the ordinary depenetration budget
                    // on body contacts; without this pass it can be pushed
                    // through a room boundary by the remaining pair solves.
                    constexpr float maxContainmentCorrectionPerStep = 0.5f;
                    const float remainingCorrection = std::max(0.0f,
                        maxContainmentCorrectionPerStep -
                        containmentCorrectionUsed[body.EntityIndex]);
                    const float wallCorrection = std::min(
                        std::max(0.0f, wallContact.Penetration - 0.01f),
                        remainingCorrection);
                    containmentCorrectionUsed[body.EntityIndex] += wallCorrection;
                    if (wallCorrection <= 0.0f) continue;
                    dyn.GetTransform().Position.X -= wallContact.NormalX * wallCorrection;
                    dyn.GetTransform().Position.Y -= wallContact.NormalY * wallCorrection;
                    Body2D corrected;
                    if (buildBody(body.EntityIndex, corrected)) body = corrected;
                    const float vn = dyn.Velocity.X * wallContact.NormalX +
                                     dyn.Velocity.Y * wallContact.NormalY;
                    if (vn > 0.0f)
                    {
                        dyn.Velocity.X -= wallContact.NormalX * vn;
                        dyn.Velocity.Y -= wallContact.NormalY * vn;
                    }
                }
            }
        }
    }

    for (const auto& [pairKey, event] : collisionEvents)
    {
        (void)pairKey;
        EmitCollisionEvent(
            event.A, event.B, event.Type, event.X, event.Y, 0.0f,
            -event.NormalX, -event.NormalY, 0.0f, event.Impulse);
        EmitCollisionEvent(
            event.B, event.A, event.Type, event.X, event.Y, 0.0f,
            event.NormalX, event.NormalY, 0.0f, event.Impulse);
    }
    for (const auto& [previousPair, entityIDs] : m_ContactPairs)
    {
        if (currentContacts.find(previousPair) != currentContacts.end() ||
            !scene.FindEntityByID(entityIDs.first) ||
            !scene.FindEntityByID(entityIDs.second))
            continue;
        Entity* a = scene.FindEntityByID(entityIDs.first);
        Entity* b = scene.FindEntityByID(entityIDs.second);
        const int exitEvent = (a && a->IsTrigger) || (b && b->IsTrigger) ? 5 : 2;
        EmitCollisionEvent(entityIDs.first, entityIDs.second, exitEvent);
        EmitCollisionEvent(entityIDs.second, entityIDs.first, exitEvent);
    }
    m_ContactPairs = std::move(currentContacts);
    EndSleepStep(scene, fixedDeltaTime);
}

void PhysicsWorld::Step(Scene& scene, bool world2D, float fixedDeltaTime)
{
    if (world2D)
    {
        Step2D(scene, fixedDeltaTime);
        return;
    }

    BeginSleepStep(scene, false);
    auto& entities = scene.GetEntities();
    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> currentContacts;
    currentContacts.reserve(std::max(m_ContactPairs.size(), entities.size() * 2));
    constexpr float gravity = -9.81f;
    constexpr int solverIterations = 10;
    constexpr float angularDampingPerSecond = 0.35f;

    for (Entity& entity : entities)
    {
        if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel || !entity.Active || !entity.PhysicsEnabled || entity.IsStatic)
        {
            continue;
        }

        if (IsSleeping(entity.GetID())) continue;

        if (entity.UseGravity)
            entity.Velocity.Y += gravity * fixedDeltaTime;

        // Amortecimento linear natural (arrasto do ar)
        constexpr float defaultLinearDamping = 0.05f;
        const float linDampFactor = std::clamp(1.0f - defaultLinearDamping * fixedDeltaTime, 0.0f, 1.0f);
        entity.Velocity.X *= linDampFactor;
        entity.Velocity.Y *= linDampFactor;
        entity.Velocity.Z *= linDampFactor;

        if (!entity.FreezeRotation)
        {
            const float angularDamping = std::exp(-angularDampingPerSecond * fixedDeltaTime);
            entity.AngularVelocity.X *= angularDamping;
            entity.AngularVelocity.Y *= angularDamping;
            entity.AngularVelocity.Z *= angularDamping;


        }

        Transform& transform = entity.GetTransform();
        transform.Position = PhysicsAddScaled(
            transform.Position,
            entity.Velocity,
            fixedDeltaTime
        );

        if (!entity.FreezeRotation &&
            PhysicsLengthSquared(entity.AngularVelocity) > 0.000001f)
        {
            const Vector3 oldMassCenter = PhysicsMassCenterWorld(entity);
            const float angularSpeed = std::sqrt(
                PhysicsLengthSquared(entity.AngularVelocity));
            const glm::vec3 angularAxis(
                entity.AngularVelocity.X / angularSpeed,
                entity.AngularVelocity.Y / angularSpeed,
                entity.AngularVelocity.Z / angularSpeed);
            const glm::quat deltaRotation = glm::angleAxis(
                angularSpeed * fixedDeltaTime, angularAxis);
            transform.Rotation = glm::normalize(deltaRotation * transform.Rotation);
            const Vector3 newMassCenter = PhysicsMassCenterWorld(entity);
            transform.Position = PhysicsAddScaled(transform.Position,
                PhysicsSubtract(oldMassCenter, newMassCenter), 1.0f);
            const glm::vec3 euler = glm::degrees(glm::eulerAngles(transform.Rotation));
            transform.EulerRotation = Vector3(euler.x, euler.y, euler.z);
        }
    }

    PhysicsSweepContinuousBodies(entities, fixedDeltaTime);

    std::vector<PhysicsBroadphaseBody> broadphaseBodies;
    std::vector<PhysicsCandidatePair> candidatePairs;
    broadphaseBodies.reserve(entities.size());
    candidatePairs.reserve(std::min<size_t>(entities.size() * 4, 65536));

    // Build the conservative candidate set once per fixed step. Rebuilding and
    // sorting the broadphase in every solver pass multiplied CPU cost by ten;
    // exact contacts are still recomputed below on every pass.
    for (size_t entityIndex = 0; entityIndex < entities.size(); ++entityIndex)
    {
        const Entity& entity = entities[entityIndex];
        if (entity.IsEditorOnly() || !entity.Active ||
            !entity.ColliderEnabled || entity.IsFolder || entity.IsModel)
            continue;

        const Vector3 half = PhysicsBoxHalfExtents(entity);
        const float boxRadius = std::sqrt(
            half.X * half.X + half.Y * half.Y + half.Z * half.Z);
        float radius = world2D
            ? std::max({ half.X, half.Y, PhysicsSphereRadius(entity) })
            : std::max(boxRadius, PhysicsSphereRadius(entity));
        glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(entity));
        if (entity.HasTerrain())
        {
            const TerrainComponent& terrain = const_cast<Entity&>(entity).GetTerrainComponent();
            const Transform& t = const_cast<Entity&>(entity).GetTransform();
            const float x = std::abs(t.Scale.X) * terrain.Size * 0.5f;
            const float z = std::abs(t.Scale.Z) * terrain.Size * 0.5f;
            // Height samples are local to the terrain origin, including
            // negative heights. Use the mesh bounds when available.
            float height = std::abs(t.Scale.Y * terrain.HeightScale);
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry())
                height = std::max(height, std::abs(t.Scale.Y) *
                    (std::abs(mesh->GetBoundingCenter().y) + mesh->GetBoundingHalfExtents().y));
            center = PhysicsToGlm(t.Position);
            radius = std::sqrt(x*x + height*height + z*z);
        }
        if (entity.PhysicsEnabled && !entity.IsStatic)
            radius += 0.25f;
        broadphaseBodies.push_back({
            entityIndex,
            center,
            radius,
            center.x - radius,
            center.x + radius,
            entity.IsStatic || !entity.PhysicsEnabled
        });
    }

    std::sort(broadphaseBodies.begin(), broadphaseBodies.end(),
        [](const PhysicsBroadphaseBody& a, const PhysicsBroadphaseBody& b)
        {
            if (a.MinX != b.MinX)
                return a.MinX < b.MinX;
            return a.EntityIndex < b.EntityIndex;
        });

    for (size_t leftIndex = 0; leftIndex < broadphaseBodies.size(); ++leftIndex)
    {
        const PhysicsBroadphaseBody& left = broadphaseBodies[leftIndex];
        for (size_t rightIndex = leftIndex + 1;
             rightIndex < broadphaseBodies.size() &&
                 broadphaseBodies[rightIndex].MinX <= left.MaxX;
             ++rightIndex)
        {
            const PhysicsBroadphaseBody& right = broadphaseBodies[rightIndex];
            if (left.IsStatic && right.IsStatic)
                continue;
            if (!PhysicsLayersAllowCollision(
                    entities[left.EntityIndex], entities[right.EntityIndex]))
                continue;

            const float dx = right.Center.x - left.Center.x;
            const float dy = right.Center.y - left.Center.y;
            const float dz = right.Center.z - left.Center.z;
            const float combinedRadius = left.Radius + right.Radius;
            const float distanceSq = world2D
                ? dx * dx + dy * dy
                : dx * dx + dy * dy + dz * dz;
            if (distanceSq > combinedRadius * combinedRadius)
                continue;

            candidatePairs.push_back({
                std::min(left.EntityIndex, right.EntityIndex),
                std::max(left.EntityIndex, right.EntityIndex)
            });
        }
    }

    // Preserve deterministic resolution order so piles settle consistently.
    std::sort(candidatePairs.begin(), candidatePairs.end(),
        [](const PhysicsCandidatePair& a, const PhysicsCandidatePair& b)
        {
            return a.A != b.A ? a.A < b.A : a.B < b.B;
        });

    std::vector<float> correctionUsed(entities.size(), 0.0f);
    for (int iteration = 0; iteration < solverIterations; ++iteration)
    {
        for (const PhysicsCandidatePair& pair : candidatePairs)
        {
                if (pair.A >= entities.size() || pair.B >= entities.size())
                    continue;
                if (iteration > 0)
                {
                    const Entity& a = entities[pair.A];
                    const Entity& b = entities[pair.B];
                    if (a.IsTrigger || b.IsTrigger) continue;
                    if ((a.IsStatic || !a.PhysicsEnabled || IsSleeping(a.GetID())) &&
                        (b.IsStatic || !b.PhysicsEnabled || IsSleeping(b.GetID())))
                        continue;
                }
                PhysicsContact contact;
                uint64_t entityAID = 0;
                uint64_t entityBID = 0;
                int pendingCollisionEvent = -1;
                float pendingImpulse = 0.0f;
                bool pendingTrigger = false;
                Vector3 eventContactPoint;
                {
                    Entity& a = entities[pair.A];
                    Entity& b = entities[pair.B];
                    if (!PhysicsLayersAllowCollision(a, b))
                        continue;
                    const uint64_t key = PhysicsPairKey(a.GetID(), b.GetID());
                    if (!GetRestingContact(a, b, key, contact.Normal, contact.Point, contact.Penetration))
                    {
                        if (!PhysicsComputeContact(a, b, contact)) continue;
                        CacheRestingContact(a, b, key, contact.Normal, contact.Point, contact.Penetration);
                    }

                    entityAID = a.GetID();
                    entityBID = b.GetID();
                    const uint64_t pairKey = PhysicsPairKey(entityAID, entityBID);
                    const bool wasReportedThisStep = currentContacts.count(pairKey) > 0;
                    currentContacts.emplace(pairKey, std::make_pair(entityAID, entityBID));
                    pendingTrigger = a.IsTrigger || b.IsTrigger;
                    if (!wasReportedThisStep)
                    {
                        const bool wasPreviouslyTouching = m_ContactPairs.count(pairKey) > 0;
                        pendingCollisionEvent = pendingTrigger
                            ? (wasPreviouslyTouching ? 4 : 3)
                            : (wasPreviouslyTouching ? 1 : 0);
                        const Vector3 relativeVelocity = PhysicsSubtract(b.Velocity, a.Velocity);
                        const float closingSpeed = std::max(0.0f, -PhysicsDot(relativeVelocity, contact.Normal));
                        const float invA = (a.IsStatic || !a.PhysicsEnabled) ? 0.0f : 1.0f / std::max(0.001f, a.Mass);
                        const float invB = (b.IsStatic || !b.PhysicsEnabled) ? 0.0f : 1.0f / std::max(0.001f, b.Mass);
                        pendingImpulse = invA + invB > 0.0f ? closingSpeed / (invA + invB) : 0.0f;
                    }
                    eventContactPoint = contact.Point;
                }
                const Vector3 eventContactNormal = contact.Normal;
                if (pendingCollisionEvent >= 0)
                {
                    EmitCollisionEvent(entityAID, entityBID, pendingCollisionEvent,
                        eventContactPoint.X, eventContactPoint.Y, eventContactPoint.Z,
                        -eventContactNormal.X, -eventContactNormal.Y, -eventContactNormal.Z, pendingImpulse);
                    EmitCollisionEvent(entityBID, entityAID, pendingCollisionEvent,
                        eventContactPoint.X, eventContactPoint.Y, eventContactPoint.Z,
                        eventContactNormal.X, eventContactNormal.Y, eventContactNormal.Z, pendingImpulse);
                }
                if (pair.A >= entities.size() || pair.B >= entities.size() ||
                    entities[pair.A].GetID() != entityAID || entities[pair.B].GetID() != entityBID)
                    continue;
                Entity& a = entities[pair.A];
                Entity& b = entities[pair.B];
                if (pendingTrigger || a.IsTrigger || b.IsTrigger) continue;
                UpdateSleepingContact(a, b, contact.Normal, contact.Penetration);
                const bool sleepA = IsSleeping(a.GetID()), sleepB = IsSleeping(b.GetID());
                const bool dynamicA = a.PhysicsEnabled && !a.IsStatic && !sleepA;
                const bool dynamicB = b.PhysicsEnabled && !b.IsStatic && !sleepB;
                const float inverseMassA = dynamicA ? 1.0f / std::max(0.001f, a.Mass) : 0.0f;
                const float inverseMassB = dynamicB ? 1.0f / std::max(0.001f, b.Mass) : 0.0f;
                const float inverseMassSum = inverseMassA + inverseMassB;
                if (inverseMassSum <= 0.0f) continue;

                const float friction = std::sqrt(std::clamp(a.Friction, 0.0f, 1.0f) *
                                                 std::clamp(b.Friction, 0.0f, 1.0f));
                const PhysicsBoxManifold manifold = PhysicsBuildBoxManifold(a, b, contact);
                for (size_t point = 0; point < manifold.Count; ++point)
                    PhysicsApplyImpulse(a, b, contact.Normal,
                        iteration == 0 ? std::min(a.Restitution, b.Restitution) : 0.0f,
                        friction, manifold.Points[point], sleepA, sleepB);

                // Correct overlap once per pair, independently of manifold size.
                constexpr float penetrationSlop = 0.001f;
                constexpr float correctionPercent = 0.35f;
                const float correction = std::max(0.0f, contact.Penetration - penetrationSlop) *
                                         correctionPercent / inverseMassSum;
                if (pair.A >= correctionUsed.size() || pair.B >= correctionUsed.size()) continue;
                if (dynamicA)
                {
                    const float distance = PhysicsLimitPositionCorrection(
                        a, correction * inverseMassA, correctionUsed[pair.A], false);
                    a.GetTransform().Position = PhysicsAddScaled(a.GetTransform().Position, contact.Normal, -distance);
                }
                if (dynamicB)
                {
                    const float distance = PhysicsLimitPositionCorrection(
                        b, correction * inverseMassB, correctionUsed[pair.B], false);
                    b.GetTransform().Position = PhysicsAddScaled(b.GetTransform().Position, contact.Normal, distance);
                }

        }
    }

    for (const auto& [previousPair, entityIDs] : m_ContactPairs)
    {
        if (currentContacts.count(previousPair) != 0)
            continue;
        if (!scene.FindEntityByID(entityIDs.first) ||
            !scene.FindEntityByID(entityIDs.second))
            continue;
        Entity* a = scene.FindEntityByID(entityIDs.first);
        Entity* b = scene.FindEntityByID(entityIDs.second);
        const int exitEvent = (a && a->IsTrigger) || (b && b->IsTrigger) ? 5 : 2;
        EmitCollisionEvent(
            entityIDs.first, entityIDs.second, exitEvent);
        EmitCollisionEvent(
            entityIDs.second, entityIDs.first, exitEvent);
    }
    m_ContactPairs = std::move(currentContacts);
    EndSleepStep(scene, fixedDeltaTime);
}

namespace
{
    static bool RaySphereLocal(const glm::vec3& origin, const glm::vec3& direction,
                               const glm::vec3& radii, const glm::vec3& center,
                               float maxDistance, float& outDistance, glm::vec3& outNormal)
    {
        if (radii.x <= 0.00001f || radii.y <= 0.00001f || radii.z <= 0.00001f)
            return false;
        const glm::vec3 p = origin - center;
        const glm::vec3 invR2(1.0f / (radii.x * radii.x),
                              1.0f / (radii.y * radii.y),
                              1.0f / (radii.z * radii.z));
        const float a = glm::dot(direction * direction, invR2);
        const float b = 2.0f * glm::dot(p * direction, invR2);
        const float c = glm::dot(p * p, invR2) - 1.0f;
        const float discriminant = b * b - 4.0f * a * c;
        if (a <= 1e-10f || discriminant < 0.0f)
            return false;
        const float root = std::sqrt(discriminant);
        float t = (-b - root) / (2.0f * a);
        if (t < 0.0f) t = (-b + root) / (2.0f * a);
        if (t < 0.0f || t > maxDistance)
            return false;
        const glm::vec3 point = p + direction * t;
        outNormal = glm::normalize(point * invR2);
        outDistance = t;
        return true;
    }

    static bool RayBoxLocal(const glm::vec3& origin, const glm::vec3& direction,
                            const glm::vec3& half, const glm::vec3& center,
                            float maxDistance, float& outDistance, glm::vec3& outNormal)
    {
        const glm::vec3 p = origin - center;
        float nearT = 0.0f;
        float farT = maxDistance;
        glm::vec3 nearNormal(0.0f);
        glm::vec3 farNormal(0.0f);
        for (int axis = 0; axis < 3; ++axis)
        {
            if (std::abs(direction[axis]) < 1e-8f)
            {
                if (p[axis] < -half[axis] || p[axis] > half[axis]) return false;
                continue;
            }
            float t1 = (-half[axis] - p[axis]) / direction[axis];
            float t2 = ( half[axis] - p[axis]) / direction[axis];
            glm::vec3 n1(0.0f), n2(0.0f);
            n1[axis] = -1.0f;
            n2[axis] = 1.0f;
            if (t1 > t2) { std::swap(t1, t2); std::swap(n1, n2); }
            if (t1 > nearT) { nearT = t1; nearNormal = n1; }
            if (t2 < farT) { farT = t2; farNormal = n2; }
            if (nearT > farT) return false;
        }
        if (farT < 0.0f || nearT > maxDistance) return false;
        const bool startsInside = nearNormal == glm::vec3(0.0f);
        outDistance = startsInside ? farT : nearT;
        outNormal = startsInside ? farNormal : nearNormal;
        return outDistance <= maxDistance;
    }

    static bool RayTriangleLocal(const glm::vec3& origin, const glm::vec3& direction,
                                 const glm::vec3& a, const glm::vec3& b,
                                 const glm::vec3& c, float maxDistance,
                                 float& outDistance, glm::vec3& outNormal)
    {
        const glm::vec3 edge1 = b - a;
        const glm::vec3 edge2 = c - a;
        const glm::vec3 p = glm::cross(direction, edge2);
        const float determinant = glm::dot(edge1, p);
        if (std::abs(determinant) < 1e-8f) return false;
        const float invDet = 1.0f / determinant;
        const glm::vec3 fromA = origin - a;
        const float u = glm::dot(fromA, p) * invDet;
        if (u < 0.0f || u > 1.0f) return false;
        const glm::vec3 q = glm::cross(fromA, edge1);
        const float v = glm::dot(direction, q) * invDet;
        if (v < 0.0f || u + v > 1.0f) return false;
        const float t = glm::dot(edge2, q) * invDet;
        if (t < 0.0f || t > maxDistance) return false;
        outDistance = t;
        outNormal = glm::normalize(glm::cross(edge1, edge2));
        if (glm::dot(outNormal, direction) > 0.0f) outNormal = -outNormal;
        return true;
    }
}

bool PhysicsWorld::Raycast(Scene& scene, const Vector3& rayOrigin,
                           const Vector3& rayDirection, float maxDistance,
                           uint32_t layerMask, bool includeTriggers, RaycastHit& hit,
                           uint64_t ignoredEntityID, int queryPhysicsLayer)
{
    hit = RaycastHit{};
    const glm::vec3 worldDirection(rayDirection.X, rayDirection.Y, rayDirection.Z);
    const float directionLength = glm::length(worldDirection);
    if (directionLength < 1e-6f || !std::isfinite(maxDistance) || maxDistance < 0.0f)
        return false;
    const glm::vec3 normalizedWorldDirection = worldDirection / directionLength;
    const glm::vec3 worldOrigin(rayOrigin.X, rayOrigin.Y, rayOrigin.Z);
    float closestDistance = maxDistance;
    bool found = false;

    for (Entity& entity : scene.GetEntities())
    {
        if ((ignoredEntityID != 0 && entity.GetID() == ignoredEntityID) ||
            entity.IsEditorOnly() || entity.IsFolder || entity.IsModel || !entity.Active ||
            !entity.ColliderEnabled || (entity.IsTrigger && !includeTriggers))
            continue;
        const uint32_t entityLayer = 1u << static_cast<uint32_t>(std::clamp(entity.PhysicsLayer, 0, 31));
        if ((layerMask & entityLayer) == 0u) continue;
        if (queryPhysicsLayer >= 0)
        {
            const uint32_t sourceLayer = 1u << static_cast<uint32_t>(std::clamp(queryPhysicsLayer, 0, 31));
            if ((entity.PhysicsCollisionMask & sourceLayer) == 0u) continue;
        }

        Transform& transform = entity.GetTransform();
        const glm::vec3 scale(std::abs(transform.Scale.X), std::abs(transform.Scale.Y),
                              std::abs(transform.Scale.Z));
        if (scale.x < 1e-6f || scale.y < 1e-6f || scale.z < 1e-6f) continue;
        const glm::quat rotation = glm::normalize(transform.Rotation);
        const glm::quat inverseRotation = glm::inverse(rotation);
        const glm::vec3 position(transform.Position.X, transform.Position.Y, transform.Position.Z);
        const glm::vec3 localOrigin = inverseRotation * (worldOrigin - position);
        const glm::vec3 localDirection = inverseRotation * normalizedWorldDirection;
        float candidateDistance = closestDistance;
        glm::vec3 candidateNormal(0.0f);
        bool candidateHit = false;
        bool meshSurfaceHit = false;

        const auto& mesh = entity.GetMeshComponent().MeshData;
        if ((entity.Collider == Entity::ColliderShape::ConvexMesh ||
             entity.Collider == Entity::ColliderShape::SmartMesh) &&
            mesh && mesh->HasCpuGeometry() && mesh->GetPrimitiveType() == GL_TRIANGLES)
        {
            const auto& vertices = mesh->GetVertices();
            for (size_t i = 0; i + 2 < vertices.size(); i += 3)
            {
                const glm::vec3 a(vertices[i].X * transform.Scale.X,
                                  vertices[i].Y * transform.Scale.Y,
                                  vertices[i].Z * transform.Scale.Z);
                const glm::vec3 b(vertices[i + 1].X * transform.Scale.X,
                                  vertices[i + 1].Y * transform.Scale.Y,
                                  vertices[i + 1].Z * transform.Scale.Z);
                const glm::vec3 c(vertices[i + 2].X * transform.Scale.X,
                                  vertices[i + 2].Y * transform.Scale.Y,
                                  vertices[i + 2].Z * transform.Scale.Z);
                float t = 0.0f;
                glm::vec3 n(0.0f);
                if (RayTriangleLocal(localOrigin, localDirection, a, b, c,
                                     candidateDistance, t, n) && t < candidateDistance)
                {
                    candidateDistance = t;
                    candidateNormal = n;
                    candidateHit = true;
                    meshSurfaceHit = true;
                }
            }
        }
        else if (entity.Collider == Entity::ColliderShape::Sphere)
        {
            candidateHit = RaySphereLocal(localOrigin, localDirection, 0.5f * scale,
                glm::vec3(0.0f), closestDistance, candidateDistance, candidateNormal);
        }
        else if (entity.Collider == Entity::ColliderShape::Cylinder)
        {
            const float rx = 0.5f * scale.x, ry = 0.5f * scale.y, rz = 0.5f * scale.z;
            const float a = localDirection.x * localDirection.x / (rx * rx) +
                            localDirection.z * localDirection.z / (rz * rz);
            const float b = 2.0f * (localOrigin.x * localDirection.x / (rx * rx) +
                                    localOrigin.z * localDirection.z / (rz * rz));
            const float c = localOrigin.x * localOrigin.x / (rx * rx) +
                            localOrigin.z * localOrigin.z / (rz * rz) - 1.0f;
            if (a > 1e-10f)
            {
                const float disc = b * b - 4.0f * a * c;
                if (disc >= 0.0f)
                {
                    for (float t : { (-b - std::sqrt(disc)) / (2.0f * a),
                                     (-b + std::sqrt(disc)) / (2.0f * a) })
                    {
                        const float y = localOrigin.y + localDirection.y * t;
                        if (t >= 0.0f && t < candidateDistance && std::abs(y) <= ry)
                        {
                            candidateDistance = t;
                            const glm::vec3 p = localOrigin + localDirection * t;
                            candidateNormal = glm::normalize(glm::vec3(p.x / (rx * rx), 0.0f, p.z / (rz * rz)));
                            candidateHit = true;
                        }
                    }
                }
            }
            if (std::abs(localDirection.y) > 1e-8f)
                for (float sign : {-1.0f, 1.0f})
                {
                    const float t = (sign * ry - localOrigin.y) / localDirection.y;
                    const glm::vec3 p = localOrigin + localDirection * t;
                    if (t >= 0.0f && t < candidateDistance && p.x * p.x / (rx * rx) + p.z * p.z / (rz * rz) <= 1.0f)
                    {
                        candidateDistance = t;
                        candidateNormal = glm::vec3(0.0f, sign, 0.0f);
                        candidateHit = true;
                    }
                }
        }
        else if (entity.Collider == Entity::ColliderShape::Capsule)
        {
            const float rx = 0.5f * scale.x, capY = 0.5f * scale.y, rz = 0.5f * scale.z;
            const float segment = 0.5f * scale.y;
            const float a = localDirection.x * localDirection.x / (rx * rx) +
                            localDirection.z * localDirection.z / (rz * rz);
            const float b = 2.0f * (localOrigin.x * localDirection.x / (rx * rx) +
                                    localOrigin.z * localDirection.z / (rz * rz));
            const float c = localOrigin.x * localOrigin.x / (rx * rx) +
                            localOrigin.z * localOrigin.z / (rz * rz) - 1.0f;
            if (a > 1e-10f)
            {
                const float disc = b * b - 4.0f * a * c;
                if (disc >= 0.0f)
                    for (float t : { (-b - std::sqrt(disc)) / (2.0f * a),
                                     (-b + std::sqrt(disc)) / (2.0f * a) })
                    {
                        const float y = localOrigin.y + localDirection.y * t;
                        if (t >= 0.0f && t < candidateDistance && std::abs(y) <= segment)
                        {
                            candidateDistance = t;
                            const glm::vec3 p = localOrigin + localDirection * t;
                            candidateNormal = glm::normalize(glm::vec3(p.x / (rx * rx), 0.0f, p.z / (rz * rz)));
                            candidateHit = true;
                        }
                    }
            }
            for (float cap : {-segment, segment})
            {
                float t = 0.0f;
                glm::vec3 n(0.0f);
                if (RaySphereLocal(localOrigin, localDirection, glm::vec3(rx, capY, rz),
                                   glm::vec3(0.0f, cap, 0.0f), candidateDistance, t, n) &&
                    t < candidateDistance)
                {
                    candidateDistance = t;
                    candidateNormal = n;
                    candidateHit = true;
                }
            }
        }
        else if (entity.Collider == Entity::ColliderShape::Cone)
        {
            const float hx = 0.5f * scale.x, hy = 0.5f * scale.y, hz = 0.5f * scale.z;
            const float invX2 = 1.0f / (hx * hx), invZ2 = 1.0f / (hz * hz);
            const float q0 = hy - localOrigin.y;
            const float qd = -localDirection.y;
            const float a = localDirection.x * localDirection.x * invX2 +
                            localDirection.z * localDirection.z * invZ2 - qd * qd / (4.0f * hy * hy);
            const float b = 2.0f * (localOrigin.x * localDirection.x * invX2 +
                                    localOrigin.z * localDirection.z * invZ2 - q0 * qd / (4.0f * hy * hy));
            const float c = localOrigin.x * localOrigin.x * invX2 +
                            localOrigin.z * localOrigin.z * invZ2 - q0 * q0 / (4.0f * hy * hy);
            if (std::abs(a) > 1e-10f)
            {
                const float disc = b * b - 4.0f * a * c;
                if (disc >= 0.0f)
                    for (float t : { (-b - std::sqrt(disc)) / (2.0f * a),
                                     (-b + std::sqrt(disc)) / (2.0f * a) })
                    {
                        const glm::vec3 p = localOrigin + localDirection * t;
                        if (t >= 0.0f && t < candidateDistance && p.y >= -hy && p.y <= hy)
                        {
                            candidateDistance = t;
                            candidateNormal = glm::normalize(glm::vec3(2.0f * p.x * invX2,
                                (hy - p.y) / (2.0f * hy * hy), 2.0f * p.z * invZ2));
                            candidateHit = true;
                        }
                    }
            }
            if (std::abs(localDirection.y) > 1e-8f)
            {
                const float t = (-hy - localOrigin.y) / localDirection.y;
                const glm::vec3 p = localOrigin + localDirection * t;
                if (t >= 0.0f && t < candidateDistance && p.x * p.x * invX2 + p.z * p.z * invZ2 <= 1.0f)
                {
                    candidateDistance = t;
                    candidateNormal = glm::vec3(0.0f, -1.0f, 0.0f);
                    candidateHit = true;
                }
            }
        }
        else
        {
            glm::vec3 half = 0.5f * scale;
            glm::vec3 center(0.0f);
            if ((entity.Collider == Entity::ColliderShape::Mesh ||
                 entity.Collider == Entity::ColliderShape::ConvexMesh) && mesh && mesh->HasCpuGeometry())
            {
                half = mesh->GetBoundingHalfExtents() * scale;
                if (entity.Collider == Entity::ColliderShape::Mesh)
                    center = mesh->GetBoundingCenter() * glm::vec3(transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
            }
            candidateHit = RayBoxLocal(localOrigin, localDirection, half, center,
                                       closestDistance, candidateDistance, candidateNormal);
        }

        if (!candidateHit || candidateDistance >= closestDistance) continue;
        glm::vec3 worldNormal = meshSurfaceHit
            ? rotation * candidateNormal
            : rotation * (candidateNormal / glm::vec3(
                std::copysign(std::max(scale.x, 1e-6f), transform.Scale.X),
                std::copysign(std::max(scale.y, 1e-6f), transform.Scale.Y),
                std::copysign(std::max(scale.z, 1e-6f), transform.Scale.Z)));
        if (glm::length(worldNormal) < 1e-6f) continue;
        worldNormal = glm::normalize(worldNormal);
        const glm::vec3 worldPoint = worldOrigin + normalizedWorldDirection * candidateDistance;
        closestDistance = candidateDistance;
        hit.EntityID = entity.GetID();
        hit.Point = Vector3(worldPoint.x, worldPoint.y, worldPoint.z);
        hit.Normal = Vector3(worldNormal.x, worldNormal.y, worldNormal.z);
        hit.Distance = candidateDistance;
        hit.IsTrigger = entity.IsTrigger;
        found = true;
    }
    return found;
}

int PhysicsWorld::RunRegressionTests()
{
    Scene m_Scene;
    PhysicsWorld world;
    auto SimulatePhysicsStep = [&](float dt) { world.Step(m_Scene, false, dt); };
    auto SimulatePhysics2DStep = [&](float dt) { world.Step2D(m_Scene, dt); };
    constexpr float step = 1.0f / 60.0f;
    int failures = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << (condition ? "[PhysicsTest] PASS: " : "[PhysicsTest] FAIL: ")
                  << name << std::endl;
        if (!condition)
            ++failures;
    };
    auto configureBody = [](Entity& entity, const Vector3& position,
                            bool isStatic, Entity::ColliderShape shape)
    {
        entity.GetTransform().Position = position;
        entity.GetTransform().Scale = Vector3(1.0f, 1.0f, 1.0f);
        entity.GetTransform().Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        entity.PhysicsEnabled = true;
        entity.ColliderEnabled = true;
        entity.IsStatic = isStatic;
        entity.UseGravity = !isStatic;
        entity.Collider = shape;
        entity.Mass = 1.0f;
        entity.Restitution = 0.0f;
        entity.Friction = 0.8f;
        entity.Velocity = Vector3(0.0f, 0.0f, 0.0f);
        entity.AngularVelocity = Vector3(0.0f, 0.0f, 0.0f);
    };
    uint64_t monitoredEntityA = 0;
    uint64_t monitoredEntityB = 0;
    int monitoredContactEvents = 0;
    // The event observer is installed only for filter assertions below; keep
    // earlier solver regression cases free of callback side effects.


    // 1) Gravidade: um corpo livre deve adquirir aproximadamente g*t de
    // velocidade e deslocar-se para baixo de forma determinística.
    m_Scene.Clear();
    Entity& fallingSphere = m_Scene.CreateEntity();
    configureBody(fallingSphere, Vector3(0.0f, 10.0f, 0.0f), false,
                  Entity::ColliderShape::Sphere);
    fallingSphere.PickingRadius = 0.5f;
    fallingSphere.ColliderEnabled = false;
    for (int i = 0; i < 60; ++i)
        SimulatePhysicsStep(step);
    check(fallingSphere.GetTransform().Position.Y < 6.0f,
          "gravidade desloca o corpo para baixo");
    check(fallingSphere.Velocity.Y < -8.0f && fallingSphere.Velocity.Y > -11.0f,
          "aceleracao gravitacional proxima de -9.81 m/s^2");

    // Sem arrasto quadrático implícito, a queda livre segue a gravidade.
    m_Scene.Clear();
    Entity& longFall = m_Scene.CreateEntity();
    configureBody(longFall, Vector3(0.0f, 1000.0f, 0.0f), false,
                  Entity::ColliderShape::Sphere);
    longFall.ColliderEnabled = false;
    for (int i = 0; i < 600; ++i)
        SimulatePhysicsStep(step);
    check(longFall.Velocity.Y < -70.0f,
          "queda longa preserva aceleracao gravitacional sem limite artificial");

    // Um corpo lançado preserva velocidade horizontal, sobe e depois retorna
    // em arco sob ação contínua da gravidade.
    m_Scene.Clear();
    Entity& projectile = m_Scene.CreateEntity();
    configureBody(projectile, Vector3(0.0f, 2.0f, 0.0f), false,
                  Entity::ColliderShape::Sphere);
    projectile.ColliderEnabled = false;
    projectile.Velocity = Vector3(8.0f, 8.0f, 0.0f);
    for (int i = 0; i < 30; ++i)
        SimulatePhysicsStep(step);
    const float projectileApexApproachY = projectile.GetTransform().Position.Y;
    const float projectileHorizontalAtHalfSecond = projectile.GetTransform().Position.X;
    for (int i = 0; i < 120; ++i)
        SimulatePhysicsStep(step);
    check(projectileHorizontalAtHalfSecond > 3.5f &&
              projectileApexApproachY > 2.0f &&
              projectile.GetTransform().Position.Y < 2.0f,
          "impulso produz trajetória balística com subida, avanço e queda");

    // Um corpo descendo uma rampa preserva a velocidade ao sair pela ponta.
    m_Scene.Clear();
    Entity& launchRamp = m_Scene.CreateEntity();
    configureBody(launchRamp, Vector3(0.0f, 3.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    launchRamp.GetTransform().Scale = Vector3(8.0f, 0.5f, 4.0f);
    launchRamp.GetTransform().Rotation = glm::angleAxis(
        glm::radians(-15.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    launchRamp.Friction = 0.15f;
    // CreateEntity may grow Scene's vector and invalidate prior Entity refs.
    const glm::quat launchRampRotation = launchRamp.GetTransform().Rotation;
    Entity& rampRunner = m_Scene.CreateEntity();
    configureBody(rampRunner, Vector3(2.5f, 2.75f, 0.0f), false,
                  Entity::ColliderShape::Box);
    rampRunner.GetTransform().Scale = Vector3(1.0f, 0.4f, 0.5f);
    rampRunner.GetTransform().Rotation = launchRampRotation;
    rampRunner.Velocity = Vector3(7.0f, -1.875f, 0.0f);
    rampRunner.Friction = 0.15f;
    for (int i = 0; i < 90; ++i)
        SimulatePhysicsStep(step);
    check(rampRunner.GetTransform().Position.X > 4.5f &&
              rampRunner.Velocity.X > 3.0f,
          "corpo atravessa a ponta da rampa preservando impulso horizontal");
    check(rampRunner.Velocity.Y < -0.5f &&
              rampRunner.GetTransform().Position.Y < 2.75f,
          "corpo deixa a rampa em voo livre sem ser atraído pelo contato");

    // Contato de área em rampa: um cubo alinhado à superfície e com restituição
    // zero não deve receber torque de um vértice arbitrário nem ser lançado
    // para fora pelo solver ao pousar.
    m_Scene.Clear();
    Entity& stableRamp = m_Scene.CreateEntity();
    configureBody(stableRamp, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    stableRamp.GetTransform().Scale = Vector3(12.0f, 0.5f, 6.0f);
    stableRamp.GetTransform().Rotation = glm::angleAxis(
        glm::radians(-15.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    stableRamp.Friction = 0.8f;
    Entity& rampLandingBox = m_Scene.CreateEntity();
    configureBody(rampLandingBox, Vector3(0.0f, 4.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    rampLandingBox.GetTransform().Rotation = stableRamp.GetTransform().Rotation;
    rampLandingBox.Restitution = 0.0f;
    rampLandingBox.Friction = 0.8f;
    const glm::vec3 rampNormal = stableRamp.GetTransform().Rotation *
        glm::vec3(0.0f, 1.0f, 0.0f);
    float maximumRampSeparationSpeed = 0.0f;
    for (int i = 0; i < 240; ++i)
    {
        SimulatePhysicsStep(step);
        const float separationSpeed = rampLandingBox.Velocity.X * rampNormal.x +
            rampLandingBox.Velocity.Y * rampNormal.y +
            rampLandingBox.Velocity.Z * rampNormal.z;
        if (separationSpeed > maximumRampSeparationSpeed)
            maximumRampSeparationSpeed = separationSpeed;
    }
    const float rampLandingAngularSpeed = std::sqrt(
        rampLandingBox.AngularVelocity.X * rampLandingBox.AngularVelocity.X +
        rampLandingBox.AngularVelocity.Y * rampLandingBox.AngularVelocity.Y +
        rampLandingBox.AngularVelocity.Z * rampLandingBox.AngularVelocity.Z);
    check(maximumRampSeparationSpeed < 0.20f,
          "impacto sem restituição na rampa não lança o cubo para longe da superfície");
    check(rampLandingAngularSpeed < 0.60f,
          "contato alinhado na rampa não injeta rotação artificial persistente");

    // 2) Repouso: a plataforma e o corpo devem terminar sem penetração nem
    // velocidade vertical residual relevante.
    m_Scene.Clear();
    Entity& platform = m_Scene.CreateEntity();
    configureBody(platform, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    platform.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& restingBox = m_Scene.CreateEntity();
    configureBody(restingBox, Vector3(0.0f, 6.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    for (int i = 0; i < 360; ++i)
        SimulatePhysicsStep(step);
    check(restingBox.GetTransform().Position.Y >= 0.49f,
          "corpo nao penetra o piso");
    check(std::abs(restingBox.Velocity.Y) < 0.08f,
          "corpo estabiliza em repouso");

    // 3) Colisão dinâmica: duas caixas com velocidades opostas devem
    // separar-se após o impacto, sem atravessar uma à outra.
    m_Scene.Clear();
    Entity& leftBox = m_Scene.CreateEntity();
    configureBody(leftBox, Vector3(-2.0f, 2.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    leftBox.UseGravity = false;
    leftBox.Velocity.X = 4.0f;
    leftBox.Restitution = 0.6f;
    Entity& rightBox = m_Scene.CreateEntity();
    configureBody(rightBox, Vector3(2.0f, 2.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    rightBox.UseGravity = false;
    rightBox.Velocity.X = -4.0f;
    rightBox.Restitution = 0.6f;
    for (int i = 0; i < 90; ++i)
        SimulatePhysicsStep(step);
    check(leftBox.GetTransform().Position.X < rightBox.GetTransform().Position.X,
          "caixas permanecem separadas apos a colisao");
    check(leftBox.Velocity.X < 0.0f && rightBox.Velocity.X > 0.0f,
          "impulso troca o sentido das velocidades");

    // 4) Caso de regressão: cubo dinâmico levemente inclinado sobre cubo
    // estático não pode conservar torque indefinidamente.
    m_Scene.Clear();
    Entity& staticCube = m_Scene.CreateEntity();
    configureBody(staticCube, Vector3(0.0f, 0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    staticCube.GetTransform().Scale = Vector3(4.0f, 1.0f, 4.0f);
    Entity& dynamicCube = m_Scene.CreateEntity();
    configureBody(dynamicCube, Vector3(0.0f, 4.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    dynamicCube.GetTransform().Rotation = glm::angleAxis(
        glm::radians(8.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    for (int i = 0; i < 600; ++i)
        SimulatePhysicsStep(step);
    const float angularSpeed = std::sqrt(
        dynamicCube.AngularVelocity.X * dynamicCube.AngularVelocity.X +
        dynamicCube.AngularVelocity.Y * dynamicCube.AngularVelocity.Y +
        dynamicCube.AngularVelocity.Z * dynamicCube.AngularVelocity.Z);
    check(dynamicCube.GetTransform().Position.Y >= 0.49f,
          "cubo dinamico nao atravessa o cubo estatico");
    check(angularSpeed < 0.05f,
          "cubo apoiado para de girar");

    // 5) Atrito: caixas em faixas separadas devem desacelerar de forma
    // diferente quando deslizam sobre uma plataforma estática.
    m_Scene.Clear();
    Entity& floorF = m_Scene.CreateEntity();
    configureBody(floorF, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    floorF.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& lowFriction = m_Scene.CreateEntity();
    configureBody(lowFriction, Vector3(-2.0f, 1.0f, -2.0f), false,
                  Entity::ColliderShape::Box);
    lowFriction.Velocity.X = 6.0f;
    lowFriction.Friction = 0.05f;
    Entity& highFriction = m_Scene.CreateEntity();
    configureBody(highFriction, Vector3(2.0f, 1.0f, 2.0f), false,
                  Entity::ColliderShape::Box);
    highFriction.Velocity.X = 6.0f;
    highFriction.Friction = 0.9f;
    for (int i = 0; i < 300; ++i)
        SimulatePhysicsStep(step);
    check(std::abs(highFriction.Velocity.X) < std::abs(lowFriction.Velocity.X),
          "objeto com mais atrito desacelera mais rapido");

    // 6) Massa: aplicar a mesma quantidade de impulso em corpos com massas
    // distintas produz velocidades inversamente proporcionais.
    m_Scene.Clear();
    Entity& light = m_Scene.CreateEntity();
    configureBody(light, Vector3(-1.0f, 1.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    light.Mass = 0.5f;
    Entity& heavy = m_Scene.CreateEntity();
    configureBody(heavy, Vector3(1.0f, 1.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    heavy.Mass = 5.0f;
    // Simula um impulso horizontal idêntico: deltaV = impulse / mass
    const float impulse = 10.0f;
    light.Velocity.X += impulse / light.Mass;
    heavy.Velocity.X += impulse / heavy.Mass;
    check(std::abs(light.Velocity.X) > std::abs(heavy.Velocity.X),
          "massa menor recebe maior velocidade apos impulso igual");

    // 7) Cubo dinâmico sobre estático — variação de massa: mesmo com massa
    // grande o estático não deve penetrar e o dinâmico deve estabilizar.
    m_Scene.Clear();
    Entity& staticLarge = m_Scene.CreateEntity();
    configureBody(staticLarge, Vector3(0.0f, 0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    staticLarge.GetTransform().Scale = Vector3(4.0f, 1.0f, 4.0f);
    Entity& dynamicHeavy = m_Scene.CreateEntity();
    configureBody(dynamicHeavy, Vector3(0.0f, 8.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    dynamicHeavy.Mass = 50.0f; // muito mais pesado
    dynamicHeavy.GetTransform().Rotation = glm::angleAxis(
        glm::radians(5.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    for (int i = 0; i < 600; ++i)
        SimulatePhysicsStep(step);
    check(dynamicHeavy.GetTransform().Position.Y >= 0.49f,
          "cubo pesado nao atravessa o cubo estatico");

    // 8) Regressão principal: queda sobre um collider estático real. O corpo
    // deve absorver o impacto sem quicar, sem receber torque artificial e
    // sem acumular velocidade depois de entrar em repouso.
    m_Scene.Clear();
    Entity& realFloor = m_Scene.CreateEntity();
    configureBody(realFloor, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    realFloor.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& tiltedDrop = m_Scene.CreateEntity();
    configureBody(tiltedDrop, Vector3(0.0f, 8.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    tiltedDrop.Restitution = 0.0f;
    tiltedDrop.GetTransform().Rotation = glm::angleAxis(
        glm::radians(6.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    float maximumUpwardVelocity = 0.0f;
    for (int i = 0; i < 600; ++i)
    {
        SimulatePhysicsStep(step);
        maximumUpwardVelocity = std::max(maximumUpwardVelocity,
                                         tiltedDrop.Velocity.Y);
    }
    const float settledAngularSpeed = std::sqrt(
        tiltedDrop.AngularVelocity.X * tiltedDrop.AngularVelocity.X +
        tiltedDrop.AngularVelocity.Y * tiltedDrop.AngularVelocity.Y +
        tiltedDrop.AngularVelocity.Z * tiltedDrop.AngularVelocity.Z);
    const glm::mat3 settledAxes = glm::mat3_cast(
        glm::normalize(tiltedDrop.GetTransform().Rotation));
    const float settledFaceAlignment = std::max({
        std::abs(glm::dot(glm::normalize(settledAxes[0]), glm::vec3(0.0f, 1.0f, 0.0f))),
        std::abs(glm::dot(glm::normalize(settledAxes[1]), glm::vec3(0.0f, 1.0f, 0.0f))),
        std::abs(glm::dot(glm::normalize(settledAxes[2]), glm::vec3(0.0f, 1.0f, 0.0f)))
    });
    check(tiltedDrop.GetTransform().Position.Y >= 0.49f,
          "queda em piso estatico real nao atravessa");
    check(std::abs(tiltedDrop.Velocity.Y) < 0.05f &&
              maximumUpwardVelocity < 2.5f,
          "impacto no piso real dissipa o movimento e nao produz quiques sustentados");
    check(settledAngularSpeed < 0.05f,
          "impacto no piso real nao produz giro residual");
    check(settledFaceAlignment > 0.9986f,
          "cubo 3D que cai inclinado termina apoiado por uma face inteira");

    // Queda em diagonal significativa: a estabilização de repouso não pode
    // mascarar a rotação inicial nem o impacto pode manter energia acumulada.
    m_Scene.Clear();
    Entity& diagonalFloor3D = m_Scene.CreateEntity();
    configureBody(diagonalFloor3D, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    diagonalFloor3D.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& diagonalDrop3D = m_Scene.CreateEntity();
    configureBody(diagonalDrop3D, Vector3(0.0f, 5.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    diagonalDrop3D.Restitution = 0.0f;
    diagonalDrop3D.GetTransform().Rotation = glm::angleAxis(
        glm::radians(28.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    float maximumDiagonalImpactSpeed = 0.0f;
    for (int i = 0; i < 360; ++i)
    {
        SimulatePhysicsStep(step);
        const float speed = std::sqrt(
            diagonalDrop3D.Velocity.X * diagonalDrop3D.Velocity.X +
            diagonalDrop3D.Velocity.Y * diagonalDrop3D.Velocity.Y +
            diagonalDrop3D.Velocity.Z * diagonalDrop3D.Velocity.Z);
        maximumDiagonalImpactSpeed = std::max(maximumDiagonalImpactSpeed, speed);
    }
    const float diagonalAngularSpeed = std::sqrt(
        diagonalDrop3D.AngularVelocity.X * diagonalDrop3D.AngularVelocity.X +
        diagonalDrop3D.AngularVelocity.Y * diagonalDrop3D.AngularVelocity.Y +
        diagonalDrop3D.AngularVelocity.Z * diagonalDrop3D.AngularVelocity.Z);
    check(diagonalDrop3D.GetTransform().Position.Y > 0.40f &&
              std::abs(diagonalDrop3D.Velocity.Y) < 0.20f,
          "cubo 3D inclinado repousa sobre o piso sem atravessar nem quicar continuamente");
    check(maximumDiagonalImpactSpeed < 12.0f && diagonalAngularSpeed < 1.0f,
          "impacto diagonal 3D dissipa energia sem giro residual excessivo");

    // 9) Centro de massa dentro da área de apoio: mesmo com parte da base
    // para fora, um cubo com a maior parte apoiada permanece estável.
    m_Scene.Clear();
    Entity& edgePlatformStable = m_Scene.CreateEntity();
    configureBody(edgePlatformStable, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    edgePlatformStable.GetTransform().Scale = Vector3(4.0f, 1.0f, 4.0f);
    Entity& overhangingBox = m_Scene.CreateEntity();
    configureBody(overhangingBox, Vector3(1.75f, 0.55f, 0.0f), false,
                  Entity::ColliderShape::Box);
    for (int i = 0; i < 180; ++i)
        SimulatePhysicsStep(step);
    check(overhangingBox.GetTransform().Position.Y > 0.42f &&
              overhangingBox.GetTransform().Position.X < 2.0f,
          "cubo permanece apoiado quando o centro de massa esta dentro da plataforma");

    // 10) Centro de massa além do contorno: a reação no limite deve produzir
    // torque e o corpo começa a tombar, em vez de ficar suspenso no ar.
    m_Scene.Clear();
    Entity& edgePlatformTip = m_Scene.CreateEntity();
    configureBody(edgePlatformTip, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    edgePlatformTip.GetTransform().Scale = Vector3(4.0f, 1.0f, 4.0f);
    Entity& tippingBox = m_Scene.CreateEntity();
    configureBody(tippingBox, Vector3(2.15f, 0.55f, 0.0f), false,
                  Entity::ColliderShape::Box);
    for (int i = 0; i < 180; ++i)
        SimulatePhysicsStep(step);
    const float tippingAngle = glm::angle(tippingBox.GetTransform().Rotation);
    check(tippingAngle > glm::radians(12.0f) ||
              tippingBox.GetTransform().Position.Y < 0.35f,
          "cubo tomba quando o centro de massa ultrapassa a borda da plataforma");

    // Apoio mínimo e centro de massa bem fora da plataforma devem tombar.
    m_Scene.Clear();
    Entity& narrowSupport = m_Scene.CreateEntity();
    configureBody(narrowSupport, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    narrowSupport.GetTransform().Scale = Vector3(4.0f, 1.0f, 4.0f);
    Entity& mostlyUnsupportedBox = m_Scene.CreateEntity();
    configureBody(mostlyUnsupportedBox, Vector3(2.42f, 0.55f, 0.0f), false,
                  Entity::ColliderShape::Box);
    for (int i = 0; i < 180; ++i)
        SimulatePhysicsStep(step);
    const float unsupportedAngle = glm::angle(mostlyUnsupportedBox.GetTransform().Rotation);
    check(unsupportedAngle > glm::radians(12.0f) ||
              mostlyUnsupportedBox.GetTransform().Position.Y < 0.35f,
          "cubo tomba quando somente uma pequena faixa da base permanece apoiada");

    // Cilindro inclinado toca o piso pela borda da tampa; deve rolar/tombar.
    m_Scene.Clear();
    Entity& cylinderFloor = m_Scene.CreateEntity();
    configureBody(cylinderFloor, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    cylinderFloor.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& tiltedCylinder = m_Scene.CreateEntity();
    configureBody(tiltedCylinder, Vector3(0.0f, 1.12f, 0.0f), false,
                  Entity::ColliderShape::Cylinder);
    tiltedCylinder.GetTransform().Scale = Vector3(1.0f, 2.0f, 1.0f);
    const glm::quat cylinderInitialRotation = glm::angleAxis(
        glm::radians(35.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    tiltedCylinder.GetTransform().Rotation = cylinderInitialRotation;
    for (int i = 0; i < 180; ++i)
        SimulatePhysicsStep(step);
    const float cylinderRotationChange = glm::angle(glm::normalize(
        tiltedCylinder.GetTransform().Rotation * glm::inverse(cylinderInitialRotation)));
    check(tiltedCylinder.GetTransform().Position.Y >= 0.49f,
          "cilindro tombando nao atravessa o piso");
    check(cylinderRotationChange > glm::radians(12.0f),
          "cilindro inclinado rola/tomba em vez de manter torque artificialmente zerado");

    // Colliders arredondados usam a geometria escolhida; repouso no piso deve
    // respeitar os raios/alturas reais, sem herdar a bounding box como contato.
    m_Scene.Clear();
    Entity& curvedFloor = m_Scene.CreateEntity();
    configureBody(curvedFloor, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    curvedFloor.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& fallingSphereCollider = m_Scene.CreateEntity();
    configureBody(fallingSphereCollider, Vector3(0.0f, 4.0f, 0.0f), false,
                  Entity::ColliderShape::Sphere);
    fallingSphereCollider.UseGravity = true;
    for (int i = 0; i < 240; ++i)
        SimulatePhysicsStep(step);
    check(fallingSphereCollider.GetTransform().Position.Y >= 0.49f &&
              std::abs(fallingSphereCollider.Velocity.Y) < 0.15f,
          "esfera repousa no piso usando raio visível de 0.5 m");

    m_Scene.Clear();
    Entity& capsuleFloor = m_Scene.CreateEntity();
    configureBody(capsuleFloor, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    capsuleFloor.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& fallingCapsule = m_Scene.CreateEntity();
    configureBody(fallingCapsule, Vector3(0.0f, 5.0f, 0.0f), false,
                  Entity::ColliderShape::Capsule);
    for (int i = 0; i < 300; ++i)
        SimulatePhysicsStep(step);
    check(fallingCapsule.GetTransform().Position.Y >= 0.98f &&
              std::abs(fallingCapsule.Velocity.Y) < 0.20f,
          "cápsula mantém a altura de suporte real ao repousar");

    m_Scene.Clear();
    Entity& coneFloor = m_Scene.CreateEntity();
    configureBody(coneFloor, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    coneFloor.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& fallingCone = m_Scene.CreateEntity();
    configureBody(fallingCone, Vector3(0.0f, 4.0f, 0.0f), false,
                  Entity::ColliderShape::Cone);
    for (int i = 0; i < 240; ++i)
        SimulatePhysicsStep(step);
    check(fallingCone.GetTransform().Position.Y >= 0.49f &&
              std::abs(fallingCone.Velocity.Y) < 0.20f,
          "cone apoia pela base real em vez de colidir como esfera");

    // Regressão de falso positivo: um cilindro circular não pode colidir com
    // o canto de uma caixa quando a distância radial passa entre as duas.
    m_Scene.Clear();
    Entity& cornerBlock = m_Scene.CreateEntity();
    configureBody(cornerBlock, Vector3(0.55f, 0.0f, 0.55f), true,
                  Entity::ColliderShape::Box);
    cornerBlock.GetTransform().Scale = Vector3(0.2f, 2.0f, 0.2f);
    Entity& cornerCylinder = m_Scene.CreateEntity();
    configureBody(cornerCylinder, Vector3(0.0f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Cylinder);
    cornerCylinder.UseGravity = false;
    SimulatePhysicsStep(step);
    const Vector3& cylinderCornerPosition = cornerCylinder.GetTransform().Position;
    check(cylinderCornerPosition.X * cylinderCornerPosition.X +
              cylinderCornerPosition.Y * cylinderCornerPosition.Y +
              cylinderCornerPosition.Z * cylinderCornerPosition.Z < 0.0001f,
          "cilindro não recebe colisão falsa no canto do collider retangular");

    m_Scene.Clear();
    Entity& verticalWall = m_Scene.CreateEntity();
    configureBody(verticalWall, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    verticalWall.GetTransform().Scale = Vector3(0.2f, 3.0f, 3.0f);
    Entity& movingCylinder = m_Scene.CreateEntity();
    configureBody(movingCylinder, Vector3(-2.0f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Cylinder);
    movingCylinder.UseGravity = false;
    movingCylinder.Velocity.X = 5.0f;
    for (int i = 0; i < 60; ++i)
        SimulatePhysicsStep(step);
    check(movingCylinder.GetTransform().Position.X < -0.54f &&
              std::abs(movingCylinder.Velocity.X) < 0.35f,
          "cilindro colide com parede usando a seção circular e não a caixa envolvente");

    // Collider Mesh usa os limites e o centro local do mesh, não o pivô como
    // centro da caixa. Um mesh deslocado não deve bloquear um corpo no pivô.
    m_Scene.Clear();
    Entity& offsetMesh = m_Scene.CreateEntity();
    configureBody(offsetMesh, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Mesh);
    offsetMesh.GetMeshComponent().MeshData = std::make_shared<Mesh>();
    std::vector<Vertex> offsetVertices = MeshFactory::CreateCube();
    for (Vertex& vertex : offsetVertices)
        vertex.X += 2.0f;
    offsetMesh.GetMeshComponent().MeshData->Create(
        offsetVertices, GL_TRIANGLES, "PhysicsOffsetMeshRegression");
    Entity& pivotBox = m_Scene.CreateEntity();
    configureBody(pivotBox, Vector3(0.0f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    pivotBox.UseGravity = false;
    SimulatePhysicsStep(step);
    const Vector3& pivotBoxPosition = pivotBox.GetTransform().Position;
    check(pivotBoxPosition.X * pivotBoxPosition.X +
              pivotBoxPosition.Y * pivotBoxPosition.Y +
              pivotBoxPosition.Z * pivotBoxPosition.Z < 0.0001f,
          "collider Mesh deslocado acompanha o centro real da geometria");

    m_Scene.Clear();
    Entity& convexWall = m_Scene.CreateEntity();
    configureBody(convexWall, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::ConvexMesh);
    convexWall.GetMeshComponent().MeshData = std::make_shared<Mesh>();
    convexWall.GetMeshComponent().MeshData->Create(
        MeshFactory::CreateCube(), GL_TRIANGLES, "PhysicsConvexMeshRegression");
    Entity& convexMeshRunner = m_Scene.CreateEntity();
    configureBody(convexMeshRunner, Vector3(-2.0f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    convexMeshRunner.UseGravity = false;
    convexMeshRunner.Velocity.X = 5.0f;
    for (int i = 0; i < 60; ++i)
        SimulatePhysicsStep(step);
    check(convexMeshRunner.GetTransform().Position.X < -0.94f &&
              std::abs(convexMeshRunner.Velocity.X) < 0.35f,
          "Convex Mesh recebe impacto ao atingir a geometria real");

    m_Scene.Clear();
    Entity& tetraCollider = m_Scene.CreateEntity();
    configureBody(tetraCollider, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::ConvexMesh);
    const Vertex tetraA(0, 0, 0, 0, 0, 1, 0, 0);
    const Vertex tetraB(2, 0, 0, 0, 0, 1, 0, 0);
    const Vertex tetraC(0, 2, 0, 0, 0, 1, 0, 0);
    const Vertex tetraD(0, 0, 2, 0, 0, 1, 0, 0);
    tetraCollider.GetMeshComponent().MeshData = std::make_shared<Mesh>();
    tetraCollider.GetMeshComponent().MeshData->Create(
        { tetraA, tetraC, tetraB, tetraA, tetraB, tetraD,
          tetraA, tetraD, tetraC, tetraB, tetraC, tetraD },
        GL_TRIANGLES, "PhysicsConvexTetrahedronRegression");
    Entity& tetraCornerBox = m_Scene.CreateEntity();
    configureBody(tetraCornerBox, Vector3(0.15f, 1.7f, 1.7f), false,
                  Entity::ColliderShape::Box);
    tetraCornerBox.UseGravity = false;
    tetraCornerBox.GetTransform().Scale = Vector3(0.2f, 0.2f, 0.2f);
    SimulatePhysicsStep(step);
    check(std::abs(tetraCornerBox.GetTransform().Position.X - 0.15f) < 0.001f &&
              std::abs(tetraCornerBox.GetTransform().Position.Y - 1.7f) < 0.001f &&
              std::abs(tetraCornerBox.GetTransform().Position.Z - 1.7f) < 0.001f,
          "Convex Mesh rejeita falso contato apenas na caixa envolvente");

    m_Scene.Clear();
    Entity& heightfield = m_Scene.CreateEntity();
    configureBody(heightfield, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Mesh);
    heightfield.AddTerrain(5);
    heightfield.GetTerrainComponent().Size = 8.0f;
    heightfield.GetTerrainComponent().HeightScale = 2.0f;
    heightfield.GetTerrainComponent().At(3, 3) = 1.0f;
    heightfield.GetMeshComponent().MeshData = std::make_shared<Mesh>();
    heightfield.GetMeshComponent().MeshData->Create(
        heightfield.GetTerrainComponent().BuildVertices(),
        GL_TRIANGLES, "PhysicsHeightfieldRegression");
    Entity& lowlandSphere = m_Scene.CreateEntity();
    configureBody(lowlandSphere, Vector3(-3.0f, 4.0f, -3.0f), false,
                  Entity::ColliderShape::Sphere);
    for (int i = 0; i < 240; ++i)
        SimulatePhysicsStep(step);
    check(lowlandSphere.GetTransform().Position.Y >= 0.49f &&
              lowlandSphere.GetTransform().Position.Y < 0.85f &&
              std::abs(lowlandSphere.Velocity.Y) < 0.2f,
          "corpo colide com a altura local do terreno, sem usar o pico da caixa envolvente");

    // 11) CCD: uma queda muito rápida ainda deve terminar apoiada no piso,
    // sem atravessar o collider estático entre dois passos fixos.
    m_Scene.Clear();
    Entity& ccdFloor = m_Scene.CreateEntity();
    configureBody(ccdFloor, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    ccdFloor.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& fastDrop = m_Scene.CreateEntity();
    configureBody(fastDrop, Vector3(0.0f, 20.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    fastDrop.ContinuousCollision = true;
    fastDrop.Velocity.Y = -80.0f;
    for (int i = 0; i < 180; ++i)
        SimulatePhysicsStep(step);
    check(fastDrop.GetTransform().Position.Y >= 0.49f,
          "CCD impede atravessar o piso em alta velocidade");

    // 12) Física 2D própria: gravidade, repouso em colisor estático e
    // restrição de movimento ao plano XY, sem chamar o solver tridimensional.
    m_Scene.Clear();
    Entity& floor2D = m_Scene.CreateEntity();
    configureBody(floor2D, Vector3(0.0f, -0.5f, 8.0f), true,
                  Entity::ColliderShape::Box);
    floor2D.GetTransform().Scale = Vector3(20.0f, 1.0f, 1.0f);
    floor2D.UseGravity = false;
    Entity& falling2D = m_Scene.CreateEntity();
    configureBody(falling2D, Vector3(0.0f, 5.0f, 20.0f), false,
                  Entity::ColliderShape::Box);
    for (int i = 0; i < 120; ++i)
        SimulatePhysics2DStep(step);
    check(std::abs(falling2D.GetTransform().Position.Y - 0.5f) < 0.08f &&
              std::abs(falling2D.Velocity.Y) < 0.1f,
          "gravidade 2D e colisão de caixa mantêm corpo dinâmico apoiado");
    check(falling2D.GetTransform().Position.Z == 0.0f && falling2D.Velocity.Z == 0.0f,
          "corpo físico 2D permanece no plano XY");

    m_Scene.Clear();
    Entity& flatFloor2D = m_Scene.CreateEntity();
    configureBody(flatFloor2D, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    flatFloor2D.GetTransform().Scale = Vector3(20.0f, 1.0f, 1.0f);
    flatFloor2D.UseGravity = false;
    Entity& tiltedDrop2D = m_Scene.CreateEntity();
    configureBody(tiltedDrop2D, Vector3(0.0f, 5.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    tiltedDrop2D.GetTransform().Rotation = glm::angleAxis(
        glm::radians(12.0f), glm::vec3(0.0f, 0.0f, 1.0f));
    for (int i = 0; i < 360; ++i)
        SimulatePhysics2DStep(step);
    check(tiltedDrop2D.GetTransform().Position.Y > 0.48f &&
              glm::angle(tiltedDrop2D.GetTransform().Rotation) < glm::radians(3.0f),
          "quadrado 2D que cai inclinado assenta a base inteira no chão");

    // Caixa e chão inclinados precisam usar as mesmas orientações reais no
    // narrow phase; um AABB horizontal antigo não pode continuar colidindo.
    m_Scene.Clear();
    const float rampAngle2D = glm::radians(20.0f);
    const glm::quat rampRotation2D = glm::angleAxis(
        rampAngle2D, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec2 rampNormal2D(-std::sin(rampAngle2D), std::cos(rampAngle2D));
    Entity& rampFloor2D = m_Scene.CreateEntity();
    configureBody(rampFloor2D, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    rampFloor2D.GetTransform().Scale = Vector3(20.0f, 0.5f, 1.0f);
    rampFloor2D.GetTransform().Rotation = rampRotation2D;
    rampFloor2D.UseGravity = false;
    Entity& rampBox2D = m_Scene.CreateEntity();
    configureBody(rampBox2D,
        Vector3(rampNormal2D.x * 2.0f, rampNormal2D.y * 2.0f, 0.0f),
        false, Entity::ColliderShape::Box);
    rampBox2D.GetTransform().Rotation = rampRotation2D;
    rampBox2D.Friction = 0.9f;
    for (int i = 0; i < 240; ++i)
        SimulatePhysics2DStep(step);
    const float rampSupportDistance2D =
        rampBox2D.GetTransform().Position.X * rampNormal2D.x +
        rampBox2D.GetTransform().Position.Y * rampNormal2D.y;
    const float rampTangentSpeed2D =
        std::abs(rampBox2D.Velocity.X * -rampNormal2D.y +
                 rampBox2D.Velocity.Y * rampNormal2D.x);
    check(rampSupportDistance2D > 0.55f && rampSupportDistance2D < 0.95f &&
              std::abs(rampBox2D.Velocity.X * rampNormal2D.x +
                       rampBox2D.Velocity.Y * rampNormal2D.y) < 0.15f &&
              rampTangentSpeed2D < 0.15f &&
              std::abs(rampBox2D.GetTransform().EulerRotation.Z - 20.0f) < 2.0f,
          "caixa 2D repousa na face inclinada real sem colisão fantasma horizontal");

    // O centro de massa além da borda não deve receber um apoio fictício no
    // centro do piso: a reação no contato periférico precisa tombar a caixa.
    m_Scene.Clear();
    Entity& shortFloor2D = m_Scene.CreateEntity();
    configureBody(shortFloor2D, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    shortFloor2D.GetTransform().Scale = Vector3(1.0f, 0.2f, 1.0f);
    shortFloor2D.UseGravity = false;
    Entity& edgeBox2D = m_Scene.CreateEntity();
    configureBody(edgeBox2D, Vector3(0.63f, 0.6f, 0.0f), false,
                  Entity::ColliderShape::Box);
    for (int i = 0; i < 120; ++i)
        SimulatePhysics2DStep(step);
    check(std::abs(edgeBox2D.GetTransform().EulerRotation.Z) > 8.0f,
          "caixa 2D tomba quando o centro de massa ultrapassa a borda do apoio");

    // Um círculo dinâmico sobreposto a outro estático deve ser separado, e
    // marcar Gravity não move um corpo estático.
    m_Scene.Clear();
    Entity& static2D = m_Scene.CreateEntity();
    configureBody(static2D, Vector3(0.0f, 2.0f, 0.0f), true,
                  Entity::ColliderShape::Sphere);
    static2D.UseGravity = true;
    Entity& dynamicCircle2D = m_Scene.CreateEntity();
    configureBody(dynamicCircle2D, Vector3(0.75f, 2.0f, 0.0f), false,
                  Entity::ColliderShape::Sphere);
    dynamicCircle2D.UseGravity = false;
    for (int i = 0; i < 8; ++i)
        SimulatePhysics2DStep(step);
    const float circleDistance = std::abs(
        dynamicCircle2D.GetTransform().Position.X - static2D.GetTransform().Position.X);
    check(circleDistance >= 0.99f,
          "colisores circulares 2D separam dois corpos sobrepostos");
    check(static2D.GetTransform().Position.Y == 2.0f,
          "corpo estático 2D ignora a gravidade");

    m_Scene.Clear();
    Entity& trigger2D = m_Scene.CreateEntity();
    configureBody(trigger2D, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    trigger2D.IsTrigger = true;
    trigger2D.UseGravity = false;
    Entity& entrant2D = m_Scene.CreateEntity();
    configureBody(entrant2D, Vector3(0.35f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    entrant2D.UseGravity = false;
    const Vector3 trigger2DStart = entrant2D.GetTransform().Position;
    SimulatePhysics2DStep(step);
    check(std::abs(entrant2D.GetTransform().Position.X - trigger2DStart.X) < 0.001f,
          "trigger 2D detecta sobreposição sem corrigir posição");

    m_Scene.Clear();
    Entity& trigger3D = m_Scene.CreateEntity();
    configureBody(trigger3D, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    trigger3D.IsTrigger = true;
    trigger3D.UseGravity = false;
    Entity& entrant3D = m_Scene.CreateEntity();
    configureBody(entrant3D, Vector3(0.35f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    entrant3D.UseGravity = false;
    const Vector3 trigger3DStart = entrant3D.GetTransform().Position;
    SimulatePhysicsStep(step);
    check(std::abs(entrant3D.GetTransform().Position.X - trigger3DStart.X) < 0.001f &&
              std::abs(entrant3D.GetTransform().Position.Y - trigger3DStart.Y) < 0.001f,
          "trigger 3D detecta sobreposição sem corrigir posição");

    // Collision masks are bilateral and use a physics-only layer namespace.
    // Existing entities default to all bits enabled, preserving old scenes.
    world.SetCollisionEventHandler([&](uint64_t a, uint64_t b, int,
                                       float, float, float, float, float, float, float)
    {
        if ((a == monitoredEntityA && b == monitoredEntityB) ||
            (a == monitoredEntityB && b == monitoredEntityA))
            ++monitoredContactEvents;
    });
    m_Scene.Clear();
    world.Reset();
    Entity& filteredFloor2D = m_Scene.CreateEntity();
    configureBody(filteredFloor2D, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    filteredFloor2D.UseGravity = false;
    filteredFloor2D.PhysicsLayer = 3;
    filteredFloor2D.PhysicsCollisionMask = 1u << 3;
    Entity& filteredBody2D = m_Scene.CreateEntity();
    configureBody(filteredBody2D, Vector3(0.35f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    filteredBody2D.UseGravity = false;
    filteredBody2D.PhysicsLayer = 1;
    monitoredEntityA = filteredFloor2D.GetID();
    monitoredEntityB = filteredBody2D.GetID();
    monitoredContactEvents = 0;
    SimulatePhysics2DStep(step);
    check(std::abs(filteredBody2D.GetTransform().Position.X - 0.35f) < 0.001f &&
              monitoredContactEvents == 0,
          "2D filter blocks solver contacts and collision callbacks");
    filteredFloor2D.PhysicsCollisionMask |= 1u << 1;
    SimulatePhysics2DStep(step);
    check(filteredBody2D.GetTransform().Position.X > 0.35f &&
              monitoredContactEvents >= 2,
          "2D contact resumes when both layer masks allow the pair");

    m_Scene.Clear();
    world.Reset();
    Entity& filteredFloor3D = m_Scene.CreateEntity();
    configureBody(filteredFloor3D, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    filteredFloor3D.UseGravity = false;
    filteredFloor3D.PhysicsLayer = 5;
    filteredFloor3D.PhysicsCollisionMask = 1u << 5;
    Entity& filteredBody3D = m_Scene.CreateEntity();
    configureBody(filteredBody3D, Vector3(0.35f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    filteredBody3D.UseGravity = false;
    filteredBody3D.PhysicsLayer = 2;
    monitoredEntityA = filteredFloor3D.GetID();
    monitoredEntityB = filteredBody3D.GetID();
    monitoredContactEvents = 0;
    SimulatePhysicsStep(step);
    check(std::abs(filteredBody3D.GetTransform().Position.X - 0.35f) < 0.001f &&
              monitoredContactEvents == 0,
          "3D filter blocks solver contacts and collision callbacks");
    filteredFloor3D.PhysicsCollisionMask |= 1u << 2;
    SimulatePhysicsStep(step);
    check(filteredBody3D.GetTransform().Position.X > 0.35f &&
              monitoredContactEvents >= 2,
          "3D contact resumes when both layer masks allow the pair");

    m_Scene.Clear();
    world.Reset();
    Entity& filteredTrigger = m_Scene.CreateEntity();
    configureBody(filteredTrigger, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    filteredTrigger.UseGravity = false;
    filteredTrigger.IsTrigger = true;
    filteredTrigger.PhysicsLayer = 8;
    filteredTrigger.PhysicsCollisionMask = 1u << 8;
    Entity& filteredTriggerBody = m_Scene.CreateEntity();
    configureBody(filteredTriggerBody, Vector3(0.2f, 0.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    filteredTriggerBody.UseGravity = false;
    filteredTriggerBody.PhysicsLayer = 9;
    monitoredEntityA = filteredTrigger.GetID();
    monitoredEntityB = filteredTriggerBody.GetID();
    monitoredContactEvents = 0;
    SimulatePhysics2DStep(step);
    check(monitoredContactEvents == 0,
          "collision masks also filter trigger enter callbacks");

    m_Scene.Clear();
    world.Reset();
    Entity& rayBox = m_Scene.CreateEntity();
    configureBody(rayBox, Vector3(5.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    rayBox.PhysicsLayer = 4;
    PhysicsWorld::RaycastHit rayHit;
    check(PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(2.0f, 0.0f, 0.0f),
              10.0f, 1u << 4, false, rayHit) && rayHit.EntityID == rayBox.GetID() &&
              std::abs(rayHit.Distance - 4.5f) < 0.001f &&
              rayHit.Normal.X < -0.99f,
          "3D raycast normalizes direction and returns nearest box contact");
    check(!PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f),
              10.0f, 1u << 3, false, rayHit),
          "raycast filters physics layers");

    rayBox.IsTrigger = true;
    check(!PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f),
              10.0f, 1u << 4, false, rayHit) &&
              PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f),
              10.0f, 1u << 4, true, rayHit) && rayHit.IsTrigger,
          "raycast excludes triggers by default and includes them on request");

    m_Scene.Clear();
    Entity& raySphere = m_Scene.CreateEntity();
    configureBody(raySphere, Vector3(5.0f, 2.0f, 0.0f), true,
                  Entity::ColliderShape::Sphere);
    check(PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 2.0f, 0.0f),
              Vector3(1.0f, 0.0f, 0.0f), 10.0f, 0xFFFFFFFFu, false, rayHit) &&
              rayHit.EntityID == raySphere.GetID() &&
              std::abs(rayHit.Distance - 4.5f) < 0.001f,
          "raycast uses sphere collider geometry");

    m_Scene.Clear();
    Entity& rayCylinder = m_Scene.CreateEntity();
    configureBody(rayCylinder, Vector3(5.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Cylinder);
    check(PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f),
              10.0f, 0xFFFFFFFFu, false, rayHit) &&
              rayHit.EntityID == rayCylinder.GetID() &&
              std::abs(rayHit.Distance - 4.5f) < 0.001f,
          "raycast uses finite cylinder collider geometry");

    m_Scene.Clear();
    Entity& rayCapsule = m_Scene.CreateEntity();
    configureBody(rayCapsule, Vector3(5.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Capsule);
    check(PhysicsWorld::Raycast(m_Scene, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f),
              10.0f, 0xFFFFFFFFu, false, rayHit) &&
              rayHit.EntityID == rayCapsule.GetID() &&
              std::abs(rayHit.Distance - 4.5f) < 0.001f,
          "raycast uses capsule collider geometry");

    // 193 quadrados 2D sobrepostos na mesma posição dentro de uma caixa oca
    // não podem explodir em velocidade nem atravessar as paredes estáticas.
    m_Scene.Clear();
    world.Reset();
    auto addHollowWall2D = [&](Vector3 pos, Vector3 scale)
    {
        Entity& wall = m_Scene.CreateEntity();
        configureBody(wall, pos, true, Entity::ColliderShape::Box);
        wall.GetTransform().Scale = scale;
        wall.UseGravity = false;
    };
    addHollowWall2D(Vector3(0.0f, -4.5f, 0.0f), Vector3(10.0f, 1.0f, 1.0f));
    addHollowWall2D(Vector3(0.0f,  4.5f, 0.0f), Vector3(10.0f, 1.0f, 1.0f));
    addHollowWall2D(Vector3(-4.5f, 0.0f, 0.0f), Vector3(1.0f, 10.0f, 1.0f));
    addHollowWall2D(Vector3( 4.5f, 0.0f, 0.0f), Vector3(1.0f, 10.0f, 1.0f));

    std::vector<uint64_t> stackedBoxIds2D;
    stackedBoxIds2D.reserve(193);
    for (int i = 0; i < 193; ++i)
    {
        Entity& sq = m_Scene.CreateEntity();
        configureBody(sq, Vector3(0.0f, 0.0f, 0.0f), false, Entity::ColliderShape::Box);
        sq.GetTransform().Scale = Vector3(0.5f, 0.5f, 1.0f);
        stackedBoxIds2D.push_back(sq.GetID());
    }
    for (int f = 0; f < 180; ++f)
        SimulatePhysics2DStep(step);

    bool allContained2D = true;
    bool speedBounded2D = true;
    for (uint64_t id : stackedBoxIds2D)
    {
        Entity* e = m_Scene.FindEntityByID(id);
        if (!e)
        {
            allContained2D = false;
            continue;
        }
        const Vector3& p = e->GetTransform().Position;
        if (p.X < -4.0f || p.X > 4.0f || p.Y < -4.0f || p.Y > 4.0f)
            allContained2D = false;
        const float speedSq = e->Velocity.X * e->Velocity.X + e->Velocity.Y * e->Velocity.Y;
        if (!std::isfinite(speedSq) || speedSq >= 15.0f * 15.0f)
            speedBounded2D = false;
    }
    check(allContained2D && speedBounded2D,
          "193 quadrados 2D sobrepostos permanecem contidos na caixa oca sem explosão");

    // Pilha vertical de 10 caixas 2D não pode afundar umas dentro das outras.
    m_Scene.Clear();
    world.Reset();
    Entity& stackFloor2D = m_Scene.CreateEntity();
    configureBody(stackFloor2D, Vector3(0.0f, -0.5f, 0.0f), true,
                  Entity::ColliderShape::Box);
    stackFloor2D.GetTransform().Scale = Vector3(20.0f, 1.0f, 1.0f);
    stackFloor2D.UseGravity = false;
    uint64_t topStackBoxId2D = 0;
    for (int i = 0; i < 10; ++i)
    {
        Entity& box = m_Scene.CreateEntity();
        configureBody(box, Vector3(0.0f, 0.5f + static_cast<float>(i), 0.0f),
                      false, Entity::ColliderShape::Box);
        topStackBoxId2D = box.GetID();
    }
    for (int f = 0; f < 180; ++f)
        SimulatePhysics2DStep(step);
    Entity* topStackBox2D = m_Scene.FindEntityByID(topStackBoxId2D);
    check(topStackBox2D && topStackBox2D->GetTransform().Position.Y > 9.2f &&
              std::abs(topStackBox2D->Velocity.Y) < 0.25f,
          "pilha vertical de 10 caixas 2D mantém altura sem afundar umas nas outras");

    // Corpos filhos de um Modelo colidem no espaço de mundo. O Modelo é um
    // grupo espacial: os filhos herdam a transformação dele, então a física
    // achata o transform local antes dos passos e devolve ao pai depois. Sem
    // esse ajuste o collider do filho fica preso na posição local e a colisão
    // some sempre que o Modelo está deslocado.
    m_Scene.Clear();
    world.Reset();
    Entity& modelParent = m_Scene.CreateEntity();
    modelParent.GetTransform().Position = Vector3(0.0f, 10.0f, 0.0f);
    modelParent.GetTransform().Rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    modelParent.GetTransform().Scale = Vector3(1.0f, 1.0f, 1.0f);
    modelParent.IsModel = true;
    const uint64_t modelParentId = modelParent.GetID();
    Entity& modelGround = m_Scene.CreateEntity();
    configureBody(modelGround, Vector3(0.0f, 0.0f, 0.0f), true,
                  Entity::ColliderShape::Box);
    modelGround.GetTransform().Scale = Vector3(20.0f, 1.0f, 20.0f);
    Entity& modelChild = m_Scene.CreateEntity();
    configureBody(modelChild, Vector3(0.0f, 5.0f, 0.0f), false,
                  Entity::ColliderShape::Box);
    const uint64_t modelChildId = modelChild.GetID();
    m_Scene.SetParent(modelChildId, modelParentId, true);
    for (int i = 0; i < 240; ++i)
        world.Update(m_Scene, false, step);
    m_Scene.UpdateTransforms();
    Entity* parentedChild = m_Scene.FindEntityByID(modelChildId);
    const float parentedChildWorldY = parentedChild
        ? parentedChild->GetTransform().WorldMatrix[3][1]
        : -1000.0f;
    check(parentedChild && parentedChildWorldY > 0.99f &&
              parentedChildWorldY < 1.6f,
          "corpo filho de um Modelo colide no espaco de mundo do pai");

    // Complete collider compatibility sweep: every 3D shape must make a
    // contact when overlapped and remain contact-free when clearly separated.
    // Mesh-backed colliders share a real triangulated cube so these checks
    // exercise their geometry paths rather than an empty-mesh fallback.
    const std::array<Entity::ColliderShape, 8> colliderShapes3D = {
        Entity::ColliderShape::Box,
        Entity::ColliderShape::Sphere,
        Entity::ColliderShape::Capsule,
        Entity::ColliderShape::Cylinder,
        Entity::ColliderShape::Cone,
        Entity::ColliderShape::Mesh,
        Entity::ColliderShape::ConvexMesh,
        Entity::ColliderShape::SmartMesh
    };
    auto isMeshCollider = [](Entity::ColliderShape shape)
    {
        return shape == Entity::ColliderShape::Mesh ||
               shape == Entity::ColliderShape::ConvexMesh ||
               shape == Entity::ColliderShape::SmartMesh;
    };
    auto colliderName = [](Entity::ColliderShape shape) -> const char*
    {
        switch (shape)
        {
        case Entity::ColliderShape::Box: return "Box";
        case Entity::ColliderShape::Sphere: return "Sphere";
        case Entity::ColliderShape::Capsule: return "Capsule";
        case Entity::ColliderShape::Cylinder: return "Cylinder";
        case Entity::ColliderShape::Cone: return "Cone";
        case Entity::ColliderShape::Mesh: return "Mesh";
        case Entity::ColliderShape::ConvexMesh: return "ConvexMesh";
        case Entity::ColliderShape::SmartMesh: return "SmartMesh";
        }
        return "Unknown";
    };
    auto collisionCube = std::make_shared<Mesh>();
    collisionCube->Create(MeshFactory::CreateCube(), GL_TRIANGLES,
                          "PhysicsColliderMatrixCube");
    int matrixEnterEvents = 0;
    int matrixFalsePositiveEvents = 0;
    world.SetCollisionEventHandler([&](uint64_t, uint64_t, int eventType,
                                       float, float, float, float, float, float, float)
    {
        if (eventType == 0) ++matrixEnterEvents;
        else if (eventType != 2) ++matrixFalsePositiveEvents;
    });
    bool every3DPairCollides = true;
    bool everySeparated3DPairStaysClear = true;
    for (const Entity::ColliderShape staticShape : colliderShapes3D)
    {
        for (const Entity::ColliderShape dynamicShape : colliderShapes3D)
        {
            m_Scene.Clear();
            world.Reset();
            matrixEnterEvents = 0;
            matrixFalsePositiveEvents = 0;
            Entity& staticBody = m_Scene.CreateEntity();
            configureBody(staticBody, Vector3(0.0f, 0.0f, 0.0f), true, staticShape);
            Entity& dynamicBody = m_Scene.CreateEntity();
            configureBody(dynamicBody, Vector3(0.25f, 0.13f, 0.0f), false, dynamicShape);
            dynamicBody.UseGravity = false;
            const uint64_t staticID = staticBody.GetID();
            const uint64_t dynamicID = dynamicBody.GetID();
            if (isMeshCollider(staticShape))
                m_Scene.FindEntityByID(staticID)->GetMeshComponent().MeshData = collisionCube;
            if (isMeshCollider(dynamicShape))
                m_Scene.FindEntityByID(dynamicID)->GetMeshComponent().MeshData = collisionCube;
            SimulatePhysicsStep(step);
            if (matrixEnterEvents == 0 || matrixFalsePositiveEvents != 0)
            {
                every3DPairCollides = false;
                std::cout << "[PhysicsTest] 3D overlap missing: static="
                          << colliderName(staticShape) << " dynamic="
                          << colliderName(dynamicShape) << std::endl;
            }

            m_Scene.Clear();
            world.Reset();
            matrixEnterEvents = 0;
            matrixFalsePositiveEvents = 0;
            Entity& separatedStatic = m_Scene.CreateEntity();
            configureBody(separatedStatic, Vector3(0.0f, 0.0f, 0.0f), true, staticShape);
            Entity& separatedDynamic = m_Scene.CreateEntity();
            configureBody(separatedDynamic, Vector3(8.0f, 0.0f, 0.0f), false, dynamicShape);
            separatedDynamic.UseGravity = false;
            const uint64_t separatedStaticID = separatedStatic.GetID();
            const uint64_t separatedDynamicID = separatedDynamic.GetID();
            if (isMeshCollider(staticShape))
                m_Scene.FindEntityByID(separatedStaticID)->GetMeshComponent().MeshData = collisionCube;
            if (isMeshCollider(dynamicShape))
                m_Scene.FindEntityByID(separatedDynamicID)->GetMeshComponent().MeshData = collisionCube;
            SimulatePhysicsStep(step);
            if (matrixEnterEvents != 0 || matrixFalsePositiveEvents != 0)
            {
                everySeparated3DPairStaysClear = false;
                std::cout << "[PhysicsTest] 3D false contact: static="
                          << colliderName(staticShape) << " dynamic="
                          << colliderName(dynamicShape) << std::endl;
            }
        }
    }
    check(every3DPairCollides,
          "matriz completa de pares collider 3D registra contato em sobreposicao");
    check(everySeparated3DPairStaysClear,
          "matriz completa de pares collider 3D rejeita formas separadas");

    // The 2D Inspector exposes Box, Sphere, and SmartMesh. Exercise all nine
    // static/dynamic pair directions through the actual 2D solver.
    const std::array<Entity::ColliderShape, 3> colliderShapes2D = {
        Entity::ColliderShape::Box,
        Entity::ColliderShape::Sphere,
        Entity::ColliderShape::SmartMesh
    };
    bool every2DPairCollides = true;
    bool everySeparated2DPairStaysClear = true;
    for (const Entity::ColliderShape staticShape : colliderShapes2D)
    {
        for (const Entity::ColliderShape dynamicShape : colliderShapes2D)
        {
            m_Scene.Clear();
            world.Reset();
            matrixEnterEvents = 0;
            matrixFalsePositiveEvents = 0;
            Entity& staticBody = m_Scene.CreateEntity();
            configureBody(staticBody, Vector3(0.0f, 0.0f, 0.0f), true, staticShape);
            Entity& dynamicBody = m_Scene.CreateEntity();
            configureBody(dynamicBody, Vector3(0.25f, 0.13f, 0.0f), false, dynamicShape);
            dynamicBody.UseGravity = false;
            const uint64_t staticID = staticBody.GetID();
            const uint64_t dynamicID = dynamicBody.GetID();
            if (staticShape == Entity::ColliderShape::SmartMesh)
                m_Scene.FindEntityByID(staticID)->GetMeshComponent().MeshData = collisionCube;
            if (dynamicShape == Entity::ColliderShape::SmartMesh)
                m_Scene.FindEntityByID(dynamicID)->GetMeshComponent().MeshData = collisionCube;
            SimulatePhysics2DStep(step);
            if (matrixEnterEvents == 0 || matrixFalsePositiveEvents != 0)
            {
                every2DPairCollides = false;
                std::cout << "[PhysicsTest] 2D overlap missing: static="
                          << colliderName(staticShape) << " dynamic="
                          << colliderName(dynamicShape) << std::endl;
            }

            m_Scene.Clear();
            world.Reset();
            matrixEnterEvents = 0;
            matrixFalsePositiveEvents = 0;
            Entity& separatedStatic = m_Scene.CreateEntity();
            configureBody(separatedStatic, Vector3(0.0f, 0.0f, 0.0f), true, staticShape);
            Entity& separatedDynamic = m_Scene.CreateEntity();
            configureBody(separatedDynamic, Vector3(8.0f, 0.0f, 0.0f), false, dynamicShape);
            separatedDynamic.UseGravity = false;
            const uint64_t separatedStaticID = separatedStatic.GetID();
            const uint64_t separatedDynamicID = separatedDynamic.GetID();
            if (staticShape == Entity::ColliderShape::SmartMesh)
                m_Scene.FindEntityByID(separatedStaticID)->GetMeshComponent().MeshData = collisionCube;
            if (dynamicShape == Entity::ColliderShape::SmartMesh)
                m_Scene.FindEntityByID(separatedDynamicID)->GetMeshComponent().MeshData = collisionCube;
            SimulatePhysics2DStep(step);
            if (matrixEnterEvents != 0 || matrixFalsePositiveEvents != 0)
            {
                everySeparated2DPairStaysClear = false;
                std::cout << "[PhysicsTest] 2D false contact: static="
                          << colliderName(staticShape) << " dynamic="
                          << colliderName(dynamicShape) << std::endl;
            }
        }
    }
    check(every2DPairCollides,
          "matriz completa de pares collider 2D registra contato em sobreposicao");
    check(everySeparated2DPairStaysClear,
          "matriz completa de pares collider 2D rejeita formas separadas");

    // Trigger mode must report an overlap but must not depenetrate any of the
    // selectable 3D collider shapes.
    bool every3DTriggerShapeWorks = true;
    for (const Entity::ColliderShape shape : colliderShapes3D)
    {
        m_Scene.Clear();
        world.Reset();
        matrixEnterEvents = 0;
        matrixFalsePositiveEvents = 0;
        Entity& fixedBody = m_Scene.CreateEntity();
        configureBody(fixedBody, Vector3(0.0f, 0.0f, 0.0f), true,
                      Entity::ColliderShape::Box);
        Entity& triggerBody = m_Scene.CreateEntity();
        configureBody(triggerBody, Vector3(0.25f, 0.13f, 0.0f), false, shape);
        triggerBody.UseGravity = false;
        triggerBody.IsTrigger = true;
        const uint64_t triggerID = triggerBody.GetID();
        if (isMeshCollider(shape))
            m_Scene.FindEntityByID(triggerID)->GetMeshComponent().MeshData = collisionCube;
        const Vector3 before = m_Scene.FindEntityByID(triggerID)->GetTransform().Position;
        world.SetCollisionEventHandler([&](uint64_t, uint64_t, int eventType,
                                           float, float, float, float, float, float, float)
        {
            if (eventType == 3) ++matrixEnterEvents;
            else if (eventType != 5) ++matrixFalsePositiveEvents;
        });
        SimulatePhysicsStep(step);
        Entity* afterBody = m_Scene.FindEntityByID(triggerID);
        if (matrixEnterEvents == 0 || !afterBody ||
            glm::length(PhysicsToGlm(afterBody->GetTransform().Position) -
                        PhysicsToGlm(before)) > 1.0e-5f)
        {
            every3DTriggerShapeWorks = false;
            std::cout << "[PhysicsTest] trigger shape failed: "
                      << colliderName(shape) << std::endl;
        }
    }
    check(every3DTriggerShapeWorks,
          "trigger 3D detecta todos os formatos sem deslocar o corpo");

    bool every2DTriggerShapeWorks = true;
    for (const Entity::ColliderShape shape : colliderShapes2D)
    {
        m_Scene.Clear();
        world.Reset();
        matrixEnterEvents = 0;
        matrixFalsePositiveEvents = 0;
        Entity& fixedBody = m_Scene.CreateEntity();
        configureBody(fixedBody, Vector3(0.0f, 0.0f, 0.0f), true,
                      Entity::ColliderShape::Box);
        Entity& triggerBody = m_Scene.CreateEntity();
        configureBody(triggerBody, Vector3(0.25f, 0.13f, 0.0f), false, shape);
        triggerBody.UseGravity = false;
        triggerBody.IsTrigger = true;
        const uint64_t triggerID = triggerBody.GetID();
        if (shape == Entity::ColliderShape::SmartMesh)
            m_Scene.FindEntityByID(triggerID)->GetMeshComponent().MeshData = collisionCube;
        const Vector3 before = m_Scene.FindEntityByID(triggerID)->GetTransform().Position;
        world.SetCollisionEventHandler([&](uint64_t, uint64_t, int eventType,
                                           float, float, float, float, float, float, float)
        {
            if (eventType == 3) ++matrixEnterEvents;
            else if (eventType != 5) ++matrixFalsePositiveEvents;
        });
        SimulatePhysics2DStep(step);
        Entity* afterBody = m_Scene.FindEntityByID(triggerID);
        if (matrixEnterEvents == 0 || !afterBody ||
            glm::length(PhysicsToGlm(afterBody->GetTransform().Position) -
                        PhysicsToGlm(before)) > 1.0e-5f)
        {
            every2DTriggerShapeWorks = false;
            std::cout << "[PhysicsTest] 2D trigger diagnostics: enter="
                      << matrixEnterEvents << " other=" << matrixFalsePositiveEvents
                      << " moved=" << (afterBody ? glm::length(
                          PhysicsToGlm(afterBody->GetTransform().Position) -
                          PhysicsToGlm(before)) : -1.0f) << std::endl;
            std::cout << "[PhysicsTest] 2D trigger shape failed: "
                      << colliderName(shape) << std::endl;
        }
    }
    check(every2DTriggerShapeWorks,
          "trigger 2D detecta todos os formatos sem deslocar o corpo");

    std::cout << "[PhysicsTest] " << (failures == 0 ? "SUITE PASSOU" : "SUITE FALHOU")
              << " (" << failures << " falha(s))" << std::endl;
    return failures == 0 ? 0 : 1;
}

