#include "PhysicsWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>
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
    if (deltaTime <= 0.0f || scene.GetEntities().empty())
    {
        return;
    }

    constexpr float fixedTimeStep = 1.0f / 60.0f;
    constexpr float maximumAccumulatedTime = 0.25f;
    m_Accumulator = std::min(
        maximumAccumulatedTime,
        m_Accumulator + deltaTime
    );

    int stepCount = 0;
    constexpr int maximumStepsPerFrame = 8;

    // Física opera em espaço de mundo: entidades filhas de um Modelo têm o
    // transform achatado antes dos passos e convertido de volta ao final.
    std::vector<PhysicsFlattenedTransform> flattenedTransforms;
    PhysicsFlattenSceneTransforms(scene, flattenedTransforms);

    while (m_Accumulator >= fixedTimeStep && stepCount < maximumStepsPerFrame)
    {
        // Substeps adaptativos reduzem tunneling em corpos rÃ¡pidos sem
        // obrigar todas as cenas a pagar o custo mÃ¡ximo de CCD.
        int microSteps = 1;
        for (const Entity& entity : scene.GetEntities())
        {
            if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel ||
                !entity.Active || !entity.PhysicsEnabled ||
                entity.IsStatic || !entity.ContinuousCollision)
                continue;
            const Vector3& velocity = entity.Velocity;
            const Transform& bodyTransform = const_cast<Entity&>(entity).GetTransform();
            const float speed = world2D
                ? std::sqrt(velocity.X * velocity.X + velocity.Y * velocity.Y)
                : std::sqrt(velocity.X * velocity.X + velocity.Y * velocity.Y + velocity.Z * velocity.Z);
            const float smallestExtent = std::max(0.02f, std::min(
                std::abs(bodyTransform.Scale.X), std::abs(bodyTransform.Scale.Y)) * 0.5f);
            const float angularSpeed = world2D ? 0.0f : std::sqrt(
                entity.AngularVelocity.X * entity.AngularVelocity.X +
                entity.AngularVelocity.Y * entity.AngularVelocity.Y +
                entity.AngularVelocity.Z * entity.AngularVelocity.Z);
            const float largestExtent = std::max({
                std::abs(bodyTransform.Scale.X), std::abs(bodyTransform.Scale.Y),
                world2D ? 0.0f : std::abs(bodyTransform.Scale.Z), 0.02f
            }) * 0.5f;
            const float sweptDistance =
                (speed + angularSpeed * largestExtent) * fixedTimeStep;
            microSteps = std::max(microSteps, std::min(
                16, static_cast<int>(std::ceil(
                    sweptDistance / smallestExtent))));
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
            entity.Collider == Entity::ColliderShape::ConvexMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry())
                return mesh->GetBoundingHalfExtents();
        }

        // DimensÃµes locais compatÃ­veis com MeshFactory: esfera/cilindro/cone
        // tÃªm diÃ¢metro 1; a cÃ¡psula tem raio .5 e centros das tampas em +/- .5.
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
            entity.Collider == Entity::ColliderShape::ConvexMesh)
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

    static float PhysicsSphereRadius(const Entity& entity)
    {
        // Raio de bounding sphere para broadphase, calculado pela geometria do
        // collider (PickingRadius Ã© de seleÃ§Ã£o/editor, nÃ£o escala fÃ­sica).
        const Vector3 half = PhysicsBoxHalfExtents(entity);
        return std::max(0.005f, std::sqrt(
            half.X * half.X + half.Y * half.Y + half.Z * half.Z));
    }

    static bool PhysicsIsCurvedCollider(const Entity& entity)
    {
        return entity.Collider == Entity::ColliderShape::Sphere ||
               entity.Collider == Entity::ColliderShape::Capsule ||
               entity.Collider == Entity::ColliderShape::Cylinder ||
               entity.Collider == Entity::ColliderShape::Cone;
    }

    static bool PhysicsCanUseFlatSupportContact(const Entity& entity)
    {
        return entity.Collider == Entity::ColliderShape::Box ||
               PhysicsIsCurvedCollider(entity) ||
               entity.Collider == Entity::ColliderShape::ConvexMesh;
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
        if (entity.Collider == Entity::ColliderShape::ConvexMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry() && !mesh->GetVertices().empty())
            {
                const glm::vec3 signedScale(
                    transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
                const glm::vec3 d = glm::dot(direction, direction) > 0.0000001f
                    ? glm::normalize(direction) : glm::vec3(1.0f, 0.0f, 0.0f);
                glm::vec3 bestPoint(0.0f);
                float bestProjection = -std::numeric_limits<float>::max();
                for (const Vertex& vertex : mesh->GetVertices())
                {
                    const glm::vec3 point(
                        vertex.X * signedScale.x,
                        vertex.Y * signedScale.y,
                        vertex.Z * signedScale.z);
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
            // Ellipsoide de suporte exato para escala nÃ£o uniforme; a esfera
            // padrÃ£o continua tendo raio local .5, igual Ã  malha visÃ­vel.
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

        // Box e Mesh usam proxy AABB orientado: o Mesh mantÃ©m dimensÃµes e
        // centro local da geometria, mas ainda nÃ£o Ã© uma malha triangular.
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
    // poliedrais. Um Ãºnico vÃ©rtice extremo cria torque artificial em choques
    // frontais simÃ©tricos; para primitivas curvas, o suporte continua pontual.
    static Vector3 PhysicsColliderSupportFeatureCenter(
        const Entity& entity,
        const Vector3& direction)
    {
        if (entity.Collider != Entity::ColliderShape::Box &&
            entity.Collider != Entity::ColliderShape::Mesh &&
            entity.Collider != Entity::ColliderShape::ConvexMesh)
            return PhysicsColliderSupport(entity, direction);

        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        const glm::quat rotation = glm::normalize(transform.Rotation);
        const glm::vec3 signedScale(
            transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
        const glm::vec3 localDirection = glm::inverse(rotation) *
            PhysicsToGlm(direction);
        const glm::vec3 scaledDirection = localDirection * signedScale;
        glm::vec3 localPoint(0.0f);

        if (entity.Collider == Entity::ColliderShape::ConvexMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (!mesh || !mesh->HasCpuGeometry() || mesh->GetVertices().empty())
                return PhysicsColliderSupport(entity, direction);

            float maximumProjection = -std::numeric_limits<float>::max();
            for (const Vertex& vertex : mesh->GetVertices())
                maximumProjection = std::max(maximumProjection,
                    glm::dot(glm::vec3(vertex.X, vertex.Y, vertex.Z), scaledDirection));

            const float tolerance = 0.0001f * std::max(1.0f, std::abs(maximumProjection));
            std::vector<glm::vec3> featureVertices;
            for (const Vertex& vertex : mesh->GetVertices())
            {
                const glm::vec3 point(vertex.X, vertex.Y, vertex.Z);
                if (maximumProjection - glm::dot(point, scaledDirection) > tolerance)
                    continue;
                if (std::none_of(featureVertices.begin(), featureVertices.end(),
                    [&](const glm::vec3& existing)
                    {
                        const glm::vec3 delta = existing - point;
                        return glm::dot(delta, delta) < 0.0000001f;
                    }))
                    featureVertices.push_back(point);
            }
            if (featureVertices.empty())
                return PhysicsColliderSupport(entity, direction);
            for (const glm::vec3& point : featureVertices)
                localPoint += point * signedScale;
            localPoint /= static_cast<float>(featureVertices.size());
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

    static bool PhysicsEpaContact(
        const Entity& a,
        const Entity& b,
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
            const glm::vec3 centerDelta = PhysicsToGlm(PhysicsShapeCenterWorld(b)) -
                                          PhysicsToGlm(PhysicsShapeCenterWorld(a));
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
            const PhysicsMinkowskiPoint support = PhysicsMinkowskiSupport(a, b, nearest.Normal);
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

    static bool PhysicsConvexContact(
        const Entity& a,
        const Entity& b,
        PhysicsContact& contact)
    {
        glm::vec3 direction = PhysicsToGlm(PhysicsShapeCenterWorld(b)) -
                              PhysicsToGlm(PhysicsShapeCenterWorld(a));
        if (glm::dot(direction, direction) < 0.000001f)
            direction = glm::vec3(1.0f, 0.0f, 0.0f);

        std::vector<PhysicsMinkowskiPoint> simplex;
        simplex.reserve(4);
        simplex.push_back(PhysicsMinkowskiSupport(a, b, direction));
        direction = -simplex.back().Point;
        for (int iteration = 0; iteration < 40; ++iteration)
        {
            const float directionLengthSquared = glm::dot(direction, direction);
            if (directionLengthSquared < 0.0000001f)
                direction = glm::vec3(0.0f, 1.0f, 0.0f);
            else
                direction /= std::sqrt(directionLengthSquared);
            const PhysicsMinkowskiPoint point = PhysicsMinkowskiSupport(a, b, direction);
            if (glm::dot(point.Point, direction) < -0.00001f)
                return false;
            simplex.push_back(point);
            if (PhysicsUpdateSimplex(simplex, direction))
            {
                if (PhysicsEpaContact(a, b, simplex, contact))
                    return true;
                // GJK confirmou interseÃ§Ã£o, mas o EPA pode degenerar em
                // contatos coplanares; cai no SAT de contingÃªncia abaixo.
                break;
            }
        }

        // GJK pode ficar degenerado em contatos coplanares grandes (p.ex. um
        // cilindro inclinado sobre um chÃ£o muito maior). SÃ³ nesse caso limite,
        // usa o SAT da caixa envolvente para confirmar o candidato; contatos
        // normais continuam no caminho convexo exato e falsos positivos que o
        // GJK conseguiu separar continuam rejeitados.
        PhysicsContact proxyContact;
        if (!PhysicsBoxBox(a, b, proxyContact))
            return false;
        glm::vec3 normal = PhysicsToGlm(PhysicsShapeCenterWorld(b)) -
                           PhysicsToGlm(PhysicsShapeCenterWorld(a));
        const float normalLength = glm::length(normal);
        normal = normalLength > 0.000001f
            ? normal / normalLength : glm::vec3(0.0f, 1.0f, 0.0f);
        const Vector3 supportA = PhysicsColliderSupport(a, PhysicsFromGlm(normal));
        const Vector3 supportB = PhysicsColliderSupport(b, PhysicsFromGlm(-normal));
        const float penetration = glm::dot(
            PhysicsToGlm(supportA) - PhysicsToGlm(supportB), normal);
        if (penetration <= 0.00001f)
            return false;

        contact.Normal = PhysicsFromGlm(normal);
        contact.Penetration = penetration;
        const Vector3 inverseNormal(-contact.Normal.X,
                                    -contact.Normal.Y,
                                    -contact.Normal.Z);
        const Vector3 featureA = PhysicsColliderSupportFeatureCenter(
            a, contact.Normal);
        const Vector3 featureB = PhysicsColliderSupportFeatureCenter(
            b, inverseNormal);
        contact.Point = PhysicsFromGlm(
            (PhysicsToGlm(featureA) + PhysicsToGlm(featureB)) * 0.5f);

        const Entity* staticSurface = nullptr;
        Vector3 surfaceToBodyNormal;
        Vector3 bodySupport;
        if (a.IsStatic && a.Collider == Entity::ColliderShape::Box &&
            std::abs(normal.y) > 0.80f)
        {
            staticSurface = &a;
            surfaceToBodyNormal = contact.Normal;
            bodySupport = supportB;
        }
        else if (b.IsStatic && b.Collider == Entity::ColliderShape::Box &&
                 std::abs(normal.y) > 0.80f)
        {
            staticSurface = &b;
            surfaceToBodyNormal = PhysicsFromGlm(-normal);
            bodySupport = supportA;
        }
        if (staticSurface)
        {
            const Transform& surfaceTransform =
                const_cast<Entity&>(*staticSurface).GetTransform();
            const glm::quat surfaceRotation = glm::normalize(surfaceTransform.Rotation);
            const glm::vec3 surfaceCenter = PhysicsToGlm(
                PhysicsShapeCenterWorld(*staticSurface));
            const glm::vec3 localBodyPoint = glm::inverse(surfaceRotation) *
                (PhysicsToGlm(bodySupport) - surfaceCenter);
            const Vector3 surfaceHalf = PhysicsBoxHalfExtents(*staticSurface);
            const glm::vec3 surfaceUp = surfaceRotation * glm::vec3(0, 1, 0);
            const float faceSign = glm::dot(
                surfaceUp, PhysicsToGlm(surfaceToBodyNormal)) >= 0.0f ? 1.0f : -1.0f;
            const glm::vec3 localPoint(
                std::clamp(localBodyPoint.x, -surfaceHalf.X, surfaceHalf.X),
                faceSign * surfaceHalf.Y,
                std::clamp(localBodyPoint.z, -surfaceHalf.Z, surfaceHalf.Z));
            contact.Point = PhysicsFromGlm(surfaceCenter + surfaceRotation * localPoint);
        }
        return true;
    }

    static Vector3 PhysicsSupportPoint(const Entity& entity, const Vector3& direction)
    {
        return PhysicsColliderSupport(entity, direction);
    }

    // Calcula o ponto resultante de apoio na face superior de uma plataforma
    // estÃ¡tica finita. Enquanto o centro de massa estÃ¡ dentro da Ã¡rea, a forÃ§a
    // normal passa por ele (sem torque); ao ultrapassar a borda, a resultante
    // fica no limite da plataforma e a gravidade pode tombar o corpo.
    static bool PhysicsStaticSupportPoint(
        const Entity& surface,
        const Entity& body,
        const Vector3& contactNormal,
        Vector3& supportPoint)
    {
        if (surface.Collider != Entity::ColliderShape::Box ||
            body.Collider != Entity::ColliderShape::Box ||
            std::abs(contactNormal.Y) < 0.80f)
            return false;

        const Transform& surfaceTransform = const_cast<Entity&>(surface).GetTransform();
        const glm::quat surfaceRotation = glm::normalize(surfaceTransform.Rotation);
        const glm::vec3 surfaceUp = surfaceRotation * glm::vec3(0.0f, 1.0f, 0.0f);
        if (std::abs(glm::dot(surfaceUp, glm::vec3(0.0f, 1.0f, 0.0f))) < 0.995f)
            return false;

        // SÃ³ tratamos a base inteira como Ã¡rea de apoio quando uma face/eixo
        // do corpo estÃ¡ paralelo ao piso. Um objeto inclinado que toca numa
        // aresta nÃ£o pode receber uma forÃ§a fictÃ­cia sob o centro de massa.
        const Transform& bodyTransform = const_cast<Entity&>(body).GetTransform();
        const glm::mat3 bodyRotation = glm::mat3_cast(
            glm::normalize(bodyTransform.Rotation));
        float bestFaceAlignment = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
            bestFaceAlignment = std::max(bestFaceAlignment,
                std::abs(glm::dot(glm::normalize(bodyRotation[axis]), surfaceUp)));
        // SÃ³ absorve erro angular residual muito pequeno. TolerÃ¢ncias largas
        // deixam um cubo inclinado equilibrado artificialmente sobre uma aresta.
        if (bestFaceAlignment < 0.9995f)
            return false;

        const glm::vec3 normal = PhysicsToGlm(contactNormal);
        const float faceSign = glm::dot(surfaceUp, normal) >= 0.0f ? 1.0f : -1.0f;
        const glm::vec3 bodyCenter = PhysicsToGlm(
            const_cast<Entity&>(body).GetTransform().Position);
        const glm::vec3 surfaceCenter = PhysicsToGlm(PhysicsShapeCenterWorld(surface));
        const glm::vec3 localCenter = glm::inverse(surfaceRotation) *
            (bodyCenter - surfaceCenter);
        const Vector3 half = PhysicsBoxHalfExtents(surface);
        const float localX = std::clamp(localCenter.x, -half.X, half.X);
        const float localZ = std::clamp(localCenter.z, -half.Z, half.Z);
        const glm::vec3 localPoint(localX, faceSign * half.Y, localZ);
        supportPoint = PhysicsFromGlm(
            surfaceCenter + surfaceRotation * localPoint);
        return true;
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
        // Usa o centro da face/aresta de apoio em vez de um Ãºnico vÃ©rtice
        // extremo. Em impactos sobre rampas, um vÃ©rtice arbitrÃ¡rio desloca o
        // braÃ§o do impulso e injeta torque que faz o corpo saltar/tombar sem
        // correspondÃªncia com a Ã¡rea real de contato.
        const Vector3 supportA = PhysicsColliderSupportFeatureCenter(a, contact.Normal);
        const Vector3 inverseNormal(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
        const Vector3 supportB = PhysicsColliderSupportFeatureCenter(b, inverseNormal);
        contact.Point = Vector3(
            (supportA.X + supportB.X) * 0.5f,
            (supportA.Y + supportB.Y) * 0.5f,
            (supportA.Z + supportB.Z) * 0.5f);
        return true;
    }

    static bool PhysicsFlatBoxSupportContact(
        const Entity& surface,
        const Entity& body,
        Vector3& surfaceToBodyNormal,
        PhysicsContact& contact)
    {
        if (!surface.IsStatic || surface.Collider != Entity::ColliderShape::Box ||
            body.IsStatic || !PhysicsCanUseFlatSupportContact(body))
            return false;

        const Transform& surfaceTransform = const_cast<Entity&>(surface).GetTransform();
        const glm::quat rotation = glm::normalize(surfaceTransform.Rotation);
        const glm::vec3 up = rotation * glm::vec3(0.0f, 1.0f, 0.0f);
        if (std::abs(glm::dot(up, glm::vec3(0.0f, 1.0f, 0.0f))) < 0.995f)
            return false;

        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(surface));
        const glm::vec3 bodyCenter = PhysicsToGlm(PhysicsShapeCenterWorld(body));
        const glm::vec3 localBodyCenter = glm::inverse(rotation) * (bodyCenter - center);
        const float faceSign = localBodyCenter.y >= 0.0f ? 1.0f : -1.0f;
        const glm::vec3 normal = up * faceSign;
        const glm::vec3 axisX = rotation * glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 axisZ = rotation * glm::vec3(0.0f, 0.0f, 1.0f);
        const Vector3 half = PhysicsBoxHalfExtents(surface);
        if (faceSign * localBodyCenter.y < half.Y - 0.02f)
            return false;
        const glm::quat inverseRotation = glm::inverse(rotation);

        const glm::vec3 minimumX = inverseRotation * (
            PhysicsToGlm(PhysicsColliderSupport(body, PhysicsFromGlm(-axisX))) - center);
        const glm::vec3 maximumX = inverseRotation * (
            PhysicsToGlm(PhysicsColliderSupport(body, PhysicsFromGlm(axisX))) - center);
        const glm::vec3 minimumZ = inverseRotation * (
            PhysicsToGlm(PhysicsColliderSupport(body, PhysicsFromGlm(-axisZ))) - center);
        const glm::vec3 maximumZ = inverseRotation * (
            PhysicsToGlm(PhysicsColliderSupport(body, PhysicsFromGlm(axisZ))) - center);
        if (maximumX.x < -half.X || minimumX.x > half.X ||
            maximumZ.z < -half.Z || minimumZ.z > half.Z)
            return false;

        const glm::vec3 bodySupport = PhysicsToGlm(PhysicsColliderSupportFeatureCenter(
            body, PhysicsFromGlm(-normal)));
        const glm::vec3 localSupport = inverseRotation * (bodySupport - center);
        const float faceY = faceSign * half.Y;
        const float penetration = faceSign * (faceY - localSupport.y);
        if (penetration <= 0.00001f)
            return false;

        surfaceToBodyNormal = PhysicsFromGlm(normal);
        contact.Normal = surfaceToBodyNormal;
        contact.Penetration = penetration;
        const glm::vec3 localContact(
            std::clamp(localSupport.x, -half.X, half.X),
            faceY,
            std::clamp(localSupport.z, -half.Z, half.Z));
        contact.Point = PhysicsFromGlm(center + rotation * localContact);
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

            // Mesma diagonal e triangulaÃ§Ã£o que TerrainComponent::BuildVertices.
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

            // Normal via inversa-transposta para respeitar escala nÃ£o uniforme.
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
            // a base do collider ainda alcance a superfÃ­cie.
            const glm::vec3 localSupport = inverseRotation * (supportWorld - position);
            if (!sample(localSupport.x, localSupport.z,
                        surfaceHeight, normalWorld, surfacePoint))
                return false;
        }
        // Heightfields representam sempre a superfÃ­cie superior. Inverter a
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

        if (PhysicsCanUseFlatSupportContact(a) && b.IsStatic &&
            PhysicsFlatBoxSupportContact(b, a, contact.Normal, contact))
        {
            contact.Normal = Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
            return true;
        }
        if (PhysicsCanUseFlatSupportContact(b) && a.IsStatic &&
            PhysicsFlatBoxSupportContact(a, b, contact.Normal, contact))
            return true;

        if (PhysicsUsesBoxProxy(a) && PhysicsUsesBoxProxy(b))
        {
            if (!PhysicsBoxBox(a, b, contact))
                return false;

            auto projectContactToStaticBox = [&](const Entity& surface,
                                                 const Entity& body,
                                                 const Vector3& surfaceToBodyNormal)
            {
                const Transform& surfaceTransform =
                    const_cast<Entity&>(surface).GetTransform();
                const glm::quat rotation = glm::normalize(surfaceTransform.Rotation);
                const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(surface));
                const glm::vec3 up = rotation * glm::vec3(0.0f, 1.0f, 0.0f);
                const glm::vec3 normal = PhysicsToGlm(surfaceToBodyNormal);
                const float faceSign = glm::dot(up, normal) >= 0.0f ? 1.0f : -1.0f;
                const Vector3 bodySupport = PhysicsColliderSupport(
                    body, PhysicsFromGlm(-normal));
                const glm::vec3 localSupport = glm::inverse(rotation) *
                    (PhysicsToGlm(bodySupport) - center);
                const Vector3 half = PhysicsBoxHalfExtents(surface);
                const glm::vec3 localPoint(
                    std::clamp(localSupport.x, -half.X, half.X),
                    faceSign * half.Y,
                    std::clamp(localSupport.z, -half.Z, half.Z));
                contact.Point = PhysicsFromGlm(center + rotation * localPoint);
            };

            // For a tilted box on a horizontal static floor, the support
            // feature may be one corner. Project that real feature onto the
            // floor so its lever arm produces the gravity-driven tipping
            // torque; averaging it with the whole floor face falsely moves
            // the contact toward the COM and lets the box balance on an edge.
            if (std::abs(contact.Normal.Y) > 0.80f)
            {
                if (a.IsStatic && a.Collider == Entity::ColliderShape::Box &&
                    !b.IsStatic && b.Collider == Entity::ColliderShape::Box)
                    projectContactToStaticBox(a, b, contact.Normal);
                else if (b.IsStatic && b.Collider == Entity::ColliderShape::Box &&
                         !a.IsStatic && a.Collider == Entity::ColliderShape::Box)
                {
                    const Vector3 surfaceToBodyNormal(
                        -contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
                    projectContactToStaticBox(b, a, surfaceToBodyNormal);
                }
            }
            return true;
        }
        return PhysicsConvexContact(a, b, contact);
    }

    static glm::mat3 PhysicsInverseInertiaWorld(const Entity& entity)
    {
        if (entity.IsStatic || entity.FreezeRotation)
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
            // InÃ©rcia de um elipsoide maciÃ§o; funciona tambÃ©m com escala nÃ£o uniforme.
            inertia[0][0] = mass * (half.Y * half.Y + half.Z * half.Z) / 5.0f;
            inertia[1][1] = mass * (half.X * half.X + half.Z * half.Z) / 5.0f;
            inertia[2][2] = mass * (half.X * half.X + half.Y * half.Y) / 5.0f;
        }
        else if (entity.Collider == Entity::ColliderShape::Cone)
        {
            // Cone maciÃ§o, aproximado sobre o pivÃ´ geomÃ©trico do asset (o
            // centro de massa do cone deslocado Ã© tratado abaixo pelo eixo paralelo).
            const float height = half.Y * 2.0f;
            inertia[0][0] = mass * (0.15f * half.Z * half.Z + 0.10f * height * height);
            inertia[1][1] = mass * 0.15f * (half.X * half.X + half.Z * half.Z);
            inertia[2][2] = mass * (0.15f * half.X * half.X + 0.10f * height * height);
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

        if (entity.Collider == Entity::ColliderShape::Mesh ||
            entity.Collider == Entity::ColliderShape::ConvexMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->HasCpuGeometry())
            {
                const Transform& transform = const_cast<Entity&>(entity).GetTransform();
                const glm::vec3 offset = mesh->GetBoundingCenter() * glm::vec3(
                    std::abs(transform.Scale.X),
                    std::abs(transform.Scale.Y),
                    std::abs(transform.Scale.Z));
                // Teorema dos eixos paralelos: o collider pode estar deslocado
                // do pivÃ´/centro de massa usado pelo rigid body.
                glm::mat3 offsetInertia(0.0f);
                const float offsetSquared = glm::dot(offset, offset);
                for (int column = 0; column < 3; ++column)
                    for (int row = 0; row < 3; ++row)
                        offsetInertia[column][row] =
                            (column == row ? offsetSquared : 0.0f) -
                            offset[column] * offset[row];
                inertia += mass * offsetInertia;
            }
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
        const Vector3& contactPoint)
    {
        const float inverseMassA = a.IsStatic ? 0.0f : 1.0f / std::max(0.001f, a.Mass);
        const float inverseMassB = b.IsStatic ? 0.0f : 1.0f / std::max(0.001f, b.Mass);
        const float inverseMassSum = inverseMassA + inverseMassB;
        if (inverseMassSum <= 0.0f)
        {
            return;
        }

        const Vector3 rA = PhysicsSubtract(contactPoint, a.GetTransform().Position);
        const Vector3 rB = PhysicsSubtract(contactPoint, b.GetTransform().Position);
        const Vector3 velocityAtA = PhysicsAddScaled(
            a.Velocity, PhysicsCross(a.AngularVelocity, rA), 1.0f);
        const Vector3 velocityAtB = PhysicsAddScaled(
            b.Velocity, PhysicsCross(b.AngularVelocity, rB), 1.0f);
        Vector3 relativeVelocity = PhysicsSubtract(velocityAtB, velocityAtA);
        const float normalVelocity = PhysicsDot(relativeVelocity, normal);
        if (normalVelocity >= 0.0f)
        {
            return;
        }

        // Evita quiques perpÃ©tuos/jitter quando a velocidade relativa normal for baixa
        const float effectiveRestitution = std::abs(normalVelocity) < 0.75f
            ? 0.0f
            : std::clamp(restitution, 0.0f, 1.0f);
        const glm::mat3 inverseInertiaA = PhysicsInverseInertiaWorld(a);
        const glm::mat3 inverseInertiaB = PhysicsInverseInertiaWorld(b);
        const glm::vec3 normalGlm = PhysicsToGlm(normal);
        const glm::vec3 rAGlm = PhysicsToGlm(rA);
        const glm::vec3 rBGlm = PhysicsToGlm(rB);
        const float angularMass = glm::dot(normalGlm,
            glm::cross(inverseInertiaA * glm::cross(rAGlm, normalGlm), rAGlm) +
            glm::cross(inverseInertiaB * glm::cross(rBGlm, normalGlm), rBGlm));
        const float normalMass = std::max(0.0001f, inverseMassSum + angularMass);
        const float normalImpulse =
            -(1.0f + effectiveRestitution) * normalVelocity / normalMass;
        if (!a.IsStatic)
        {
            a.Velocity = PhysicsAddScaled(
                a.Velocity, normal, -normalImpulse * inverseMassA);
            a.AngularVelocity = PhysicsAddScaled(
                a.AngularVelocity,
                PhysicsFromGlm(inverseInertiaA * glm::cross(rAGlm, -normalGlm)),
                normalImpulse);
        }
        if (!b.IsStatic)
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
            PhysicsAddScaled(b.Velocity, PhysicsCross(b.AngularVelocity, rB), 1.0f),
            PhysicsAddScaled(a.Velocity, PhysicsCross(a.AngularVelocity, rA), 1.0f));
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

        if (!a.IsStatic)
        {
            a.Velocity = PhysicsAddScaled(
                a.Velocity, tangent, -tangentImpulse * inverseMassA);
            a.AngularVelocity = PhysicsAddScaled(
                a.AngularVelocity,
                PhysicsFromGlm(inverseInertiaA * glm::cross(rAGlm, -tangentGlm)),
                tangentImpulse);
        }
        if (!b.IsStatic)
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
    auto& entities = scene.GetEntities();
    constexpr float gravity = -9.81f;
    constexpr int solverIterations = 16;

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
            entity.Velocity.Y = std::max(-35.0f, entity.Velocity.Y + gravity * fixedDeltaTime);
        const float damping = std::exp(-0.025f * fixedDeltaTime);
        entity.Velocity.X *= damping;
        entity.Velocity.Y *= damping;
        transform.Position.X += entity.Velocity.X * fixedDeltaTime;
        transform.Position.Y += entity.Velocity.Y * fixedDeltaTime;
        if (!entity.FreezeRotation)
        {
            entity.AngularVelocity.Z *= std::exp(-0.35f * fixedDeltaTime);
            const float nextAngle = angle + entity.AngularVelocity.Z * fixedDeltaTime;
            transform.Rotation = glm::angleAxis(nextAngle, glm::vec3(0.0f, 0.0f, 1.0f));
            transform.EulerRotation.Z = glm::degrees(nextAngle);
        }
        else
            entity.AngularVelocity.Z = 0.0f;
    }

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
        body.X = transform.Position.X;
        body.Y = transform.Position.Y;
        const float scaleX = std::max(0.001f, std::abs(transform.Scale.X));
        const float scaleY = std::max(0.001f, std::abs(transform.Scale.Y));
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
        body.MinX = body.X - worldHalfX;
        body.MaxX = body.X + worldHalfX;
        return true;
    };

    auto computeContact = [&](const Body2D& a, const Body2D& b, Contact2D& contact) -> bool
    {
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
            }
            nx = c * dx - s * dy;
            ny = s * dx + c * dy;
            const float localPointX = localX + dx * (circle.Radius - penetration * 0.5f);
            const float localPointY = localY + dy * (circle.Radius - penetration * 0.5f);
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
        return true;
    };

    auto inverseInertia = [](const Entity& entity)
    {
        if (entity.IsStatic || entity.FreezeRotation)
            return 0.0f;
        const Transform& transform = const_cast<Entity&>(entity).GetTransform();
        const float width = std::abs(transform.Scale.X);
        const float height = std::abs(transform.Scale.Y);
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

    // Track cumulative dynamic-dynamic positional correction per entity in this step
    // so dense overlapping piles separate smoothly without tunneling past walls.
    std::vector<float> dynamicDispSq(entities.size(), 0.0f);
    constexpr float maxDynamicStepDisplacement = 0.12f;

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
                if (!PhysicsLayersAllowCollision(a, b))
                    continue;
                Contact2D contact;
                if (!computeContact(broadA, broadB, contact))
                    continue;

                const uint64_t idA = a.GetID(), idB = b.GetID();
                const uint64_t pairKey = PhysicsPairKey(idA, idB);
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

                // Triggeres informam scripts sem alterar velocidade, posiÃ§Ã£o,
                // atrito ou repouso dos corpos que se sobrepÃµem.
                if (a.IsTrigger || b.IsTrigger)
                    continue;

                const float inverseMassA = broadA.Dynamic ? 1.0f / std::max(0.001f, a.Mass) : 0.0f;
                const float inverseMassB = broadB.Dynamic ? 1.0f / std::max(0.001f, b.Mass) : 0.0f;
                const float inverseMassSum = inverseMassA + inverseMassB;
                if (inverseMassSum <= 0.0f)
                    continue;

                const float rAx = contact.PointX - a.GetTransform().Position.X;
                const float rAy = contact.PointY - a.GetTransform().Position.Y;
                const float rBx = contact.PointX - b.GetTransform().Position.X;
                const float rBy = contact.PointY - b.GetTransform().Position.Y;
                const float invInertiaA = inverseInertia(a);
                const float invInertiaB = inverseInertia(b);
                auto isFaceSupported = [&](const Body2D& body,
                                           const Body2D& surface,
                                           const Entity& bodyEntity,
                                           const Entity& surfaceEntity)
                {
                    if (!body.Dynamic || !surfaceEntity.IsStatic ||
                        bodyEntity.Collider != Entity::ColliderShape::Box ||
                        surfaceEntity.Collider != Entity::ColliderShape::Box)
                        return false;
                    const float bodyAxisYx = -std::sin(body.Angle);
                    const float bodyAxisYy = std::cos(body.Angle);
                    if (std::abs(bodyAxisYx * contact.NormalX +
                                 bodyAxisYy * contact.NormalY) < 0.9995f)
                        return false;
                    const float surfaceAxisXx = std::cos(surface.Angle);
                    const float surfaceAxisXy = std::sin(surface.Angle);
                    const float centerOffset =
                        (body.X - surface.X) * surfaceAxisXx +
                        (body.Y - surface.Y) * surfaceAxisXy;
                    const float surfaceHalfX = surface.HalfX;
                    return std::abs(centerOffset) <= surfaceHalfX + 0.001f;
                };
                // A face-on box resting inside a finite static face has a
                // contact manifold, not a single friction point. Apply the
                // tangential resultant through the COM while it remains over
                // the support polygon; once it crosses an edge, real torque
                // is restored and the body tips.
                const bool supportedA = isFaceSupported(broadA, broadB, a, b);
                const bool supportedB = isFaceSupported(broadB, broadA, b, a);
                auto relativeAtContact = [&]()
                {
                    const float velocityAx = a.Velocity.X - a.AngularVelocity.Z * rAy;
                    const float velocityAy = a.Velocity.Y + a.AngularVelocity.Z * rAx;
                    const float velocityBx = b.Velocity.X - b.AngularVelocity.Z * rBy;
                    const float velocityBy = b.Velocity.Y + b.AngularVelocity.Z * rBx;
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
                    if (broadA.Dynamic)
                    {
                        a.Velocity.X -= contact.NormalX * normalImpulse * inverseMassA;
                        a.Velocity.Y -= contact.NormalY * normalImpulse * inverseMassA;
                        a.AngularVelocity.Z -= armA * normalImpulse * invInertiaA;
                    }
                    if (broadB.Dynamic)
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
                    const float tangentArmA = supportedA ? 0.0f : cross2(rAx, rAy, tx, ty);
                    const float tangentArmB = supportedB ? 0.0f : cross2(rBx, rBy, tx, ty);
                    const float tangentMass = inverseMassSum +
                        tangentArmA * tangentArmA * invInertiaA +
                        tangentArmB * tangentArmB * invInertiaB;
                    const float tangentImpulse = std::clamp(
                        -(relative.first * tx + relative.second * ty) /
                            std::max(0.0001f, tangentMass),
                        -normalImpulse * friction, normalImpulse * friction);
                    if (broadA.Dynamic)
                    {
                        a.Velocity.X -= tx * tangentImpulse * inverseMassA;
                        a.Velocity.Y -= ty * tangentImpulse * inverseMassA;
                        a.AngularVelocity.Z -= tangentArmA * tangentImpulse * invInertiaA;
                    }
                    if (broadB.Dynamic)
                    {
                        b.Velocity.X += tx * tangentImpulse * inverseMassB;
                        b.Velocity.Y += ty * tangentImpulse * inverseMassB;
                        b.AngularVelocity.Z += tangentArmB * tangentImpulse * invInertiaB;
                    }
                }

                constexpr float penetrationSlop = 0.001f;
                const bool bothDynamic = broadA.Dynamic && broadB.Dynamic;
                const float correctionPercent = bothDynamic ? 0.35f : 0.45f;
                float correction = std::max(0.0f, contact.Penetration - penetrationSlop) *
                    correctionPercent / inverseMassSum;
                if (bothDynamic)
                {
                    const float maxMassFactor = std::max(inverseMassA, inverseMassB);
                    if (maxMassFactor > 0.0f)
                        correction = std::min(correction, 0.025f / maxMassFactor);
                }
                if (broadA.Dynamic)
                {
                    float dx = -contact.NormalX * correction * inverseMassA;
                    float dy = -contact.NormalY * correction * inverseMassA;
                    if (bothDynamic)
                    {
                        const float used = std::sqrt(dynamicDispSq[broadA.EntityIndex]);
                        const float remaining = std::max(0.0f, maxDynamicStepDisplacement - used);
                        const float stepLen = std::sqrt(dx * dx + dy * dy);
                        if (stepLen > remaining && stepLen > 1.0e-6f)
                        {
                            const float s = remaining / stepLen;
                            dx *= s; dy *= s;
                        }
                        dynamicDispSq[broadA.EntityIndex] = (used + std::sqrt(dx * dx + dy * dy)) *
                                                            (used + std::sqrt(dx * dx + dy * dy));
                    }
                    a.GetTransform().Position.X += dx;
                    a.GetTransform().Position.Y += dy;
                    broadA.X = a.GetTransform().Position.X;
                    broadA.Y = a.GetTransform().Position.Y;
                }
                if (broadB.Dynamic)
                {
                    float dx = contact.NormalX * correction * inverseMassB;
                    float dy = contact.NormalY * correction * inverseMassB;
                    if (bothDynamic)
                    {
                        const float used = std::sqrt(dynamicDispSq[broadB.EntityIndex]);
                        const float remaining = std::max(0.0f, maxDynamicStepDisplacement - used);
                        const float stepLen = std::sqrt(dx * dx + dy * dy);
                        if (stepLen > remaining && stepLen > 1.0e-6f)
                        {
                            const float s = remaining / stepLen;
                            dx *= s; dy *= s;
                        }
                        dynamicDispSq[broadB.EntityIndex] = (used + std::sqrt(dx * dx + dy * dy)) *
                                                            (used + std::sqrt(dx * dx + dy * dy));
                    }
                    b.GetTransform().Position.X += dx;
                    b.GetTransform().Position.Y += dy;
                    broadB.X = b.GetTransform().Position.X;
                    broadB.Y = b.GetTransform().Position.Y;
                }
        }
    }

    // Final static containment pass: catch any dynamic body pushed into a static
    // wall/floor during multi-body depenetration so nothing tunnels out of enclosures.
    if (!staticBodyIndices.empty())
    {
        for (Body2D& body : bodies)
        {
            if (!body.Dynamic)
                continue;
            Body2D updated;
            if (!buildBody(body.EntityIndex, updated))
                continue;
            body = updated;
            Entity& dyn = entities[body.EntityIndex];
            for (size_t staticIdx : staticBodyIndices)
            {
                const Body2D& wall = bodies[staticIdx];
                Entity& wallEntity = entities[wall.EntityIndex];
                if (wallEntity.IsTrigger || !PhysicsLayersAllowCollision(dyn, wallEntity))
                    continue;
                if (std::abs(wall.X - body.X) > wall.Radius + body.Radius ||
                    std::abs(wall.Y - body.Y) > wall.BroadHalfY + body.BroadHalfY)
                    continue;
                Contact2D wallContact;
                if (!computeContact(body, wall, wallContact))
                    continue;
                constexpr float containmentThreshold = 0.03f;
                if (wallContact.Penetration > containmentThreshold)
                {
                    const float wallCorrection = wallContact.Penetration - 0.01f;
                    dyn.GetTransform().Position.X -= wallContact.NormalX * wallCorrection;
                    dyn.GetTransform().Position.Y -= wallContact.NormalY * wallCorrection;
                    body.X = dyn.GetTransform().Position.X;
                    body.Y = dyn.GetTransform().Position.Y;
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
}

void PhysicsWorld::Step(Scene& scene, bool world2D, float fixedDeltaTime)
{
    if (world2D)
    {
        Step2D(scene, fixedDeltaTime);
        return;
    }

    auto& entities = scene.GetEntities();
    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> currentContacts;
    currentContacts.reserve(std::max(m_ContactPairs.size(), entities.size() * 2));
    constexpr float gravity = -9.81f;
    constexpr int solverIterations = 10;
    constexpr float maximumAngularSpeed = 40.0f;
    constexpr float angularDampingPerSecond = 4.0f;
    constexpr float terminalFallSpeed = 25.0f;

    for (Entity& entity : entities)
    {
        if (entity.IsEditorOnly() || !entity.PhysicsEnabled || entity.IsStatic)
        {
            continue;
        }

        if (entity.UseGravity)
        {
            // Arrasto quadrÃ¡tico do ar. Em velocidades baixas quase nÃ£o altera
            // a gravidade terrestre; em quedas longas sua forÃ§a cresce atÃ©
            // equilibrar g prÃ³ximo Ã  velocidade terminal configurada.
            const float dragCoefficient = -gravity /
                (terminalFallSpeed * terminalFallSpeed);
            const float airDragAcceleration = -dragCoefficient *
                entity.Velocity.Y * std::abs(entity.Velocity.Y);
            entity.Velocity.Y +=
                (gravity + airDragAcceleration) * fixedDeltaTime;
        }

        // Amortecimento linear natural (arrasto do ar)
        constexpr float defaultLinearDamping = 0.05f;
        const float linDampFactor = std::clamp(1.0f - defaultLinearDamping * fixedDeltaTime, 0.0f, 1.0f);
        entity.Velocity.X *= linDampFactor;
        entity.Velocity.Y *= linDampFactor;
        entity.Velocity.Z *= linDampFactor;

        // Clamp de velocidade linear para evitar tunneling catastrÃ³fico
        constexpr float maximumLinearSpeed = 120.0f;
        const float currentSpeedSq = PhysicsLengthSquared(entity.Velocity);
        if (currentSpeedSq > maximumLinearSpeed * maximumLinearSpeed)
        {
            const float speedScale = maximumLinearSpeed / std::sqrt(currentSpeedSq);
            entity.Velocity.X *= speedScale;
            entity.Velocity.Y *= speedScale;
            entity.Velocity.Z *= speedScale;
        }

        // Contatos fora do centro aplicam torque. Amortecimento angular configurÃ¡vel
        // protege contra giro perpÃ©tuo e acÃºmulo de energia em contatos sucessivos.
        if (!entity.FreezeRotation)
        {
            const float totalAngularDampRate = angularDampingPerSecond + 0.5f;
            const float angularDamping = std::exp(-totalAngularDampRate * fixedDeltaTime);
            entity.AngularVelocity.X *= angularDamping;
            entity.AngularVelocity.Y *= angularDamping;
            entity.AngularVelocity.Z *= angularDamping;

            const float angularSpeed = std::sqrt(
                PhysicsLengthSquared(entity.AngularVelocity));
            if (angularSpeed > maximumAngularSpeed)
            {
                const float scale = maximumAngularSpeed / angularSpeed;
                entity.AngularVelocity.X *= scale;
                entity.AngularVelocity.Y *= scale;
                entity.AngularVelocity.Z *= scale;
            }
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
            const float angularSpeed = std::sqrt(
                PhysicsLengthSquared(entity.AngularVelocity));
            const glm::vec3 angularAxis(
                entity.AngularVelocity.X / angularSpeed,
                entity.AngularVelocity.Y / angularSpeed,
                entity.AngularVelocity.Z / angularSpeed);
            const glm::quat deltaRotation = glm::angleAxis(
                angularSpeed * fixedDeltaTime, angularAxis);
            transform.Rotation = glm::normalize(deltaRotation * transform.Rotation);
            const glm::vec3 euler = glm::degrees(glm::eulerAngles(transform.Rotation));
            transform.EulerRotation = Vector3(euler.x, euler.y, euler.z);
        }
    }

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
            !entity.PhysicsEnabled || !entity.ColliderEnabled)
            continue;

        const Vector3 half = PhysicsBoxHalfExtents(entity);
        const float boxRadius = std::sqrt(
            half.X * half.X + half.Y * half.Y + half.Z * half.Z);
        const float radius = world2D
            ? std::max({ half.X, half.Y, PhysicsSphereRadius(entity) })
            : std::max(boxRadius, PhysicsSphereRadius(entity));
        const glm::vec3 center = PhysicsToGlm(PhysicsShapeCenterWorld(entity));
        broadphaseBodies.push_back({
            entityIndex,
            center,
            radius,
            center.x - radius,
            center.x + radius,
            entity.IsStatic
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

    for (int iteration = 0; iteration < solverIterations; ++iteration)
    {
        for (const PhysicsCandidatePair& pair : candidatePairs)
        {
                if (pair.A >= entities.size() || pair.B >= entities.size())
                    continue;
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
                    if (!PhysicsComputeContact(a, b, contact))
                        continue;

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
                        const float inverseMassA = a.IsStatic ? 0.0f : 1.0f / std::max(0.001f, a.Mass);
                        const float inverseMassB = b.IsStatic ? 0.0f : 1.0f / std::max(0.001f, b.Mass);
                        const float inverseMassSum = inverseMassA + inverseMassB;
                        pendingImpulse = inverseMassSum > 0.0f
                            ? closingSpeed / inverseMassSum
                            : 0.0f;
                    }
                    eventContactPoint = contact.Point;
                }
                const Vector3 eventContactNormal = contact.Normal;

                // Preserve collision callback timing while reacquiring entities
                // afterward: a script may instantiate an object and reallocate
                // the scene's entity vector during the callback.
                if (pendingCollisionEvent >= 0)
                {
                    EmitCollisionEvent(
                        entityAID, entityBID, pendingCollisionEvent,
                        eventContactPoint.X, eventContactPoint.Y, eventContactPoint.Z,
                        -eventContactNormal.X, -eventContactNormal.Y, -eventContactNormal.Z,
                        pendingImpulse);
                    EmitCollisionEvent(
                        entityBID, entityAID, pendingCollisionEvent,
                        eventContactPoint.X, eventContactPoint.Y, eventContactPoint.Z,
                        eventContactNormal.X, eventContactNormal.Y, eventContactNormal.Z,
                        pendingImpulse);
                }

                if (pair.A >= entities.size() || pair.B >= entities.size() ||
                    entities[pair.A].GetID() != entityAID ||
                    entities[pair.B].GetID() != entityBID)
                    continue;
                Entity& a = entities[pair.A];
                Entity& b = entities[pair.B];

                if (pendingTrigger || a.IsTrigger || b.IsTrigger)
                    continue;

                const float inverseMassA = a.IsStatic ? 0.0f : 1.0f / std::max(0.001f, a.Mass);
                const float inverseMassB = b.IsStatic ? 0.0f : 1.0f / std::max(0.001f, b.Mass);
                const float inverseMassSum = inverseMassA + inverseMassB;
                if (inverseMassSum > 0.0f)
                {
                    constexpr float penetrationSlop = 0.004f;
                    constexpr float correctionPercent = 0.35f;
                    const float correction =
                        std::max(0.0f, contact.Penetration - penetrationSlop) *
                        correctionPercent / inverseMassSum;

                    if (!a.IsStatic)
                    {
                        a.GetTransform().Position = PhysicsAddScaled(
                            a.GetTransform().Position,
                            contact.Normal,
                            -correction * inverseMassA
                        );
                    }
                    if (!b.IsStatic)
                    {
                        b.GetTransform().Position = PhysicsAddScaled(
                            b.GetTransform().Position,
                            contact.Normal,
                            correction * inverseMassB
                        );
                    }
                }

                const float combinedFriction = std::sqrt(
                    std::clamp(a.Friction, 0.0f, 1.0f) *
                    std::clamp(b.Friction, 0.0f, 1.0f)
                );
                // Em plataformas horizontais, use a resultante da Ã¡rea de
                // apoio: no interior ela passa sob o centro de massa; na borda
                // fica limitada ao contorno real da superfÃ­cie.
                bool centerOfMassInsideSupport = true;
                bool hasHorizontalStaticSupport = false;
                if ((a.IsStatic != b.IsStatic) &&
                    std::abs(contact.Normal.Y) > 0.80f)
                {
                    Entity& dynamicBody = a.IsStatic ? b : a;
                    Entity& staticSurface = a.IsStatic ? a : b;
                    const Vector3 surfaceToBodyNormal = a.IsStatic
                        ? contact.Normal
                        : Vector3(-contact.Normal.X, -contact.Normal.Y, -contact.Normal.Z);
                    Vector3 supportPoint;
                    if (PhysicsStaticSupportPoint(
                            staticSurface, dynamicBody, surfaceToBodyNormal, supportPoint))
                    {
                        contact.Point = supportPoint;
                        hasHorizontalStaticSupport = true;
                        const Vector3& center = dynamicBody.GetTransform().Position;
                        constexpr float supportTolerance = 0.001f;
                        centerOfMassInsideSupport =
                            std::abs(center.X - supportPoint.X) <= supportTolerance &&
                            std::abs(center.Z - supportPoint.Z) <= supportTolerance;
                    }
                }
                PhysicsApplyImpulse(
                    a,
                    b,
                    contact.Normal,
                    iteration == 0
                        ? std::min(a.Restitution, b.Restitution)
                        : 0.0f,
                    combinedFriction,
                    contact.Point
                );
                // ResistÃªncia ao rolamento: uma Ãºnica ponta de contato pode
                // gerar torque num cubo apoiado, mas esse torque nÃ£o deve ser
                // reaplicado indefinidamente quando o corpo jÃ¡ estÃ¡ em repouso.
                // SÃ³ estabiliza repouso sobre piso quase horizontal. Rampa,
                // deslizamento e saÃ­da de borda precisam conservar a velocidade
                // tangencial para que o corpo possa entrar em voo balÃ­stico.
                if ((a.IsStatic || b.IsStatic) &&
                    hasHorizontalStaticSupport &&
                    centerOfMassInsideSupport)
                {
                    const Vector3 relativeVelocity = PhysicsSubtract(
                        b.Velocity, a.Velocity);
                    const float normalSpeed = std::abs(
                        PhysicsDot(relativeVelocity, contact.Normal));
                    if (normalSpeed < 0.15f)
                    {
                        const float rollingDamping = std::exp(
                            -24.0f * fixedDeltaTime /
                            static_cast<float>(solverIterations));
                        auto dampBody = [&](Entity& body)
                        {
                            if (body.IsStatic || body.FreezeRotation)
                                return;
                            body.AngularVelocity.X *= rollingDamping;
                            body.AngularVelocity.Y *= rollingDamping;
                            body.AngularVelocity.Z *= rollingDamping;
                            if (std::abs(body.Velocity.Y) < 0.08f &&
                                std::abs(body.Velocity.X) < 0.08f &&
                                std::abs(body.Velocity.Z) < 0.08f)
                                body.Velocity = Vector3(0.0f, 0.0f, 0.0f);
                            if (std::abs(body.AngularVelocity.X) < 0.02f)
                                body.AngularVelocity.X = 0.0f;
                            if (std::abs(body.AngularVelocity.Y) < 0.02f)
                                body.AngularVelocity.Y = 0.0f;
                            if (std::abs(body.AngularVelocity.Z) < 0.02f)
                                body.AngularVelocity.Z = 0.0f;
                        };
                        dampBody(a);
                        dampBody(b);
                    }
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
                           uint32_t layerMask, bool includeTriggers, RaycastHit& hit)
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
        if (entity.IsEditorOnly() || entity.IsFolder || entity.IsModel || !entity.Active ||
            !entity.ColliderEnabled || (entity.IsTrigger && !includeTriggers))
            continue;
        const uint32_t entityLayer = 1u << static_cast<uint32_t>(std::clamp(entity.PhysicsLayer, 0, 31));
        if ((layerMask & entityLayer) == 0u) continue;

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

        const auto& mesh = entity.GetMeshComponent().MeshData;
        if (entity.Collider == Entity::ColliderShape::ConvexMesh && mesh && mesh->HasCpuGeometry())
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
        glm::vec3 worldNormal = rotation * (candidateNormal / glm::vec3(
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
    // velocidade e deslocar-se para baixo de forma determinÃ­stica.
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

    // A resistÃªncia aerodinÃ¢mica deve crescer com a velocidade: queda longa
    // converge suavemente para uma velocidade terminal, sem clamp brusco.
    m_Scene.Clear();
    Entity& longFall = m_Scene.CreateEntity();
    configureBody(longFall, Vector3(0.0f, 1000.0f, 0.0f), false,
                  Entity::ColliderShape::Sphere);
    longFall.ColliderEnabled = false;
    float previousFallSpeed = 0.0f;
    bool fallSpeedChangedSmoothly = true;
    for (int i = 0; i < 600; ++i)
    {
        previousFallSpeed = longFall.Velocity.Y;
        SimulatePhysicsStep(step);
        fallSpeedChangedSmoothly = fallSpeedChangedSmoothly &&
            std::abs(longFall.Velocity.Y - previousFallSpeed) < 0.5f;
    }
    check(longFall.Velocity.Y < -20.0f && longFall.Velocity.Y > -36.0f,
          "queda longa se aproxima de velocidade terminal moderada");
    check(fallSpeedChangedSmoothly,
          "resistencia do ar reduz a aceleracao progressivamente sem salto de velocidade");

    // Um corpo lanÃ§ado preserva velocidade horizontal, sobe e depois retorna
    // em arco sob aÃ§Ã£o contÃ­nua da gravidade.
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
          "impulso produz trajetÃ³ria balÃ­stica com subida, avanÃ§o e queda");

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
          "corpo deixa a rampa em voo livre sem ser atraÃ­do pelo contato");

    // Contato de Ã¡rea em rampa: um cubo alinhado Ã  superfÃ­cie e com restituiÃ§Ã£o
    // zero nÃ£o deve receber torque de um vÃ©rtice arbitrÃ¡rio nem ser lanÃ§ado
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
        maximumRampSeparationSpeed = std::max(maximumRampSeparationSpeed,
            rampLandingBox.Velocity.X * rampNormal.x +
            rampLandingBox.Velocity.Y * rampNormal.y +
            rampLandingBox.Velocity.Z * rampNormal.z);
    }
    const float rampLandingAngularSpeed = std::sqrt(
        rampLandingBox.AngularVelocity.X * rampLandingBox.AngularVelocity.X +
        rampLandingBox.AngularVelocity.Y * rampLandingBox.AngularVelocity.Y +
        rampLandingBox.AngularVelocity.Z * rampLandingBox.AngularVelocity.Z);
    check(maximumRampSeparationSpeed < 0.20f,
          "impacto sem restituiÃ§Ã£o na rampa nÃ£o lanÃ§a o cubo para longe da superfÃ­cie");
    check(rampLandingAngularSpeed < 0.60f,
          "contato alinhado na rampa nÃ£o injeta rotaÃ§Ã£o artificial persistente");

    // 2) Repouso: a plataforma e o corpo devem terminar sem penetraÃ§Ã£o nem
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
    std::cout << "[PhysicsTest] repouso: posY="
              << restingBox.GetTransform().Position.Y
              << " velY=" << restingBox.Velocity.Y << std::endl;
    check(restingBox.GetTransform().Position.Y >= 0.49f,
          "corpo nao penetra o piso");
    check(std::abs(restingBox.Velocity.Y) < 0.08f,
          "corpo estabiliza em repouso");

    // 3) ColisÃ£o dinÃ¢mica: duas caixas com velocidades opostas devem
    // separar-se apÃ³s o impacto, sem atravessar uma Ã  outra.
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

    // 4) Caso de regressÃ£o: cubo dinÃ¢mico levemente inclinado sobre cubo
    // estÃ¡tico nÃ£o pode conservar torque indefinidamente.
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
    // diferente quando deslizam sobre uma plataforma estÃ¡tica.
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
    // Simula um impulso horizontal idÃªntico: deltaV = impulse / mass
    const float impulse = 10.0f;
    light.Velocity.X += impulse / light.Mass;
    heavy.Velocity.X += impulse / heavy.Mass;
    check(std::abs(light.Velocity.X) > std::abs(heavy.Velocity.X),
          "massa menor recebe maior velocidade apos impulso igual");

    // 7) Cubo dinÃ¢mico sobre estÃ¡tico â€” variaÃ§Ã£o de massa: mesmo com massa
    // grande o estÃ¡tico nÃ£o deve penetrar e o dinÃ¢mico deve estabilizar.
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

    // 8) RegressÃ£o principal: queda sobre um collider estÃ¡tico real. O corpo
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

    // Queda em diagonal significativa: a estabilizaÃ§Ã£o de repouso nÃ£o pode
    // mascarar a rotaÃ§Ã£o inicial nem o impacto pode manter energia acumulada.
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

    // 9) Centro de massa dentro da Ã¡rea de apoio: mesmo com parte da base
    // para fora, um cubo com a maior parte apoiada permanece estÃ¡vel.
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

    // 10) Centro de massa alÃ©m do contorno: a reaÃ§Ã£o no limite deve produzir
    // torque e o corpo comeÃ§a a tombar, em vez de ficar suspenso no ar.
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

    // Apoio mÃ­nimo e centro de massa bem fora da plataforma devem tombar.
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
          "esfera repousa no piso usando raio visÃ­vel de 0.5 m");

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
          "cÃ¡psula mantÃ©m a altura de suporte real ao repousar");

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

    // RegressÃ£o de falso positivo: um cilindro circular nÃ£o pode colidir com
    // o canto de uma caixa quando a distÃ¢ncia radial passa entre as duas.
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
          "cilindro nÃ£o recebe colisÃ£o falsa no canto do collider retangular");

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
          "cilindro colide com parede usando a seÃ§Ã£o circular e nÃ£o a caixa envolvente");

    // Collider Mesh usa os limites e o centro local do mesh, nÃ£o o pivÃ´ como
    // centro da caixa. Um mesh deslocado nÃ£o deve bloquear um corpo no pivÃ´.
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

    // 11) CCD: uma queda muito rÃ¡pida ainda deve terminar apoiada no piso,
    // sem atravessar o collider estÃ¡tico entre dois passos fixos.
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

    // 12) FÃ­sica 2D prÃ³pria: gravidade, repouso em colisor estÃ¡tico e
    // restriÃ§Ã£o de movimento ao plano XY, sem chamar o solver tridimensional.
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
          "gravidade 2D e colisÃ£o de caixa mantÃªm corpo dinÃ¢mico apoiado");
    check(falling2D.GetTransform().Position.Z == 0.0f && falling2D.Velocity.Z == 0.0f,
          "corpo fÃ­sico 2D permanece no plano XY");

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
          "quadrado 2D que cai inclinado assenta a base inteira no chÃ£o");

    // Caixa e chÃ£o inclinados precisam usar as mesmas orientaÃ§Ãµes reais no
    // narrow phase; um AABB horizontal antigo nÃ£o pode continuar colidindo.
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
          "caixa 2D repousa na face inclinada real sem colisÃ£o fantasma horizontal");

    // O centro de massa alÃ©m da borda nÃ£o deve receber um apoio fictÃ­cio no
    // centro do piso: a reaÃ§Ã£o no contato perifÃ©rico precisa tombar a caixa.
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

    // Um cÃ­rculo dinÃ¢mico sobreposto a outro estÃ¡tico deve ser separado, e
    // marcar Gravity nÃ£o move um corpo estÃ¡tico.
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
          "corpo estÃ¡tico 2D ignora a gravidade");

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
          "trigger 2D detecta sobreposiÃ§Ã£o sem corrigir posiÃ§Ã£o");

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
          "trigger 3D detecta sobreposiÃ§Ã£o sem corrigir posiÃ§Ã£o");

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
    check(topStackBox2D && topStackBox2D->GetTransform().Position.Y > 9.2f,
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

    std::cout << "[PhysicsTest] " << (failures == 0 ? "SUITE PASSOU" : "SUITE FALHOU")
              << " (" << failures << " falha(s))" << std::endl;
    return failures == 0 ? 0 : 1;
}

