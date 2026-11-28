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

#include "../../Scene/Scene/Scene.h"
#include "../../Math/Vector3.h"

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
            if (mesh && mesh->IsValid())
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
            entity.Collider == Entity::ColliderShape::ConvexMesh)
        {
            const auto& mesh = const_cast<Entity&>(entity).GetMeshComponent().MeshData;
            if (mesh && mesh->IsValid())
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
        // collider (PickingRadius é de seleção/editor, não escala física).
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
            if (mesh && mesh->IsValid() && !mesh->GetVertices().empty())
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
            if (mesh && mesh->IsValid())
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
            if (!mesh || !mesh->IsValid() || mesh->GetVertices().empty())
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
                if (mesh && mesh->IsValid())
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
                // GJK confirmou interseção, mas o EPA pode degenerar em
                // contatos coplanares; cai no SAT de contingência abaixo.
                break;
            }
        }

        // GJK pode ficar degenerado em contatos coplanares grandes (p.ex. um
        // cilindro inclinado sobre um chão muito maior). Só nesse caso limite,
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
    // estática finita. Enquanto o centro de massa está dentro da área, a força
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

        // Só tratamos a base inteira como área de apoio quando uma face/eixo
        // do corpo está paralelo ao piso. Um objeto inclinado que toca numa
        // aresta não pode receber uma força fictícia sob o centro de massa.
        const Transform& bodyTransform = const_cast<Entity&>(body).GetTransform();
        const glm::mat3 bodyRotation = glm::mat3_cast(
            glm::normalize(bodyTransform.Rotation));
        float bestFaceAlignment = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
            bestFaceAlignment = std::max(bestFaceAlignment,
                std::abs(glm::dot(glm::normalize(bodyRotation[axis]), surfaceUp)));
        // Só absorve erro angular residual muito pequeno. Tolerâncias largas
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
            if (mesh && mesh->IsValid())
            {
                const Transform& transform = const_cast<Entity&>(entity).GetTransform();
                const glm::vec3 offset = mesh->GetBoundingCenter() * glm::vec3(
                    std::abs(transform.Scale.X),
                    std::abs(transform.Scale.Y),
                    std::abs(transform.Scale.Z));
                // Teorema dos eixos paralelos: o collider pode estar deslocado
                // do pivô/centro de massa usado pelo rigid body.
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
        return rotation * inverseInertia * glm::transpose(rotation);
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

        // Evita quiques perpétuos/jitter quando a velocidade relativa normal for baixa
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
    constexpr int solverIterations = 8;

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
                std::abs(broadB.Y - broadA.Y) > broadA.BroadHalfY + broadB.BroadHalfY)
                continue;
            candidatePairs.emplace_back(i, j);
        }
    }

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

                // Triggeres informam scripts sem alterar velocidade, posição,
                // atrito ou repouso dos corpos que se sobrepõem.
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
                constexpr float correctionPercent = 0.20f;
                const float correction = std::max(0.0f, contact.Penetration - penetrationSlop) *
                    correctionPercent / inverseMassSum;
                if (broadA.Dynamic)
                {
                    a.GetTransform().Position.X -= contact.NormalX * correction * inverseMassA;
                    a.GetTransform().Position.Y -= contact.NormalY * correction * inverseMassA;
                }
                if (broadB.Dynamic)
                {
                    b.GetTransform().Position.X += contact.NormalX * correction * inverseMassB;
                    b.GetTransform().Position.Y += contact.NormalY * correction * inverseMassB;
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
            // Arrasto quadrático do ar. Em velocidades baixas quase não altera
            // a gravidade terrestre; em quedas longas sua força cresce até
            // equilibrar g próximo à velocidade terminal configurada.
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

        // Clamp de velocidade linear para evitar tunneling catastrófico
        constexpr float maximumLinearSpeed = 120.0f;
        const float currentSpeedSq = PhysicsLengthSquared(entity.Velocity);
        if (currentSpeedSq > maximumLinearSpeed * maximumLinearSpeed)
        {
            const float speedScale = maximumLinearSpeed / std::sqrt(currentSpeedSq);
            entity.Velocity.X *= speedScale;
            entity.Velocity.Y *= speedScale;
            entity.Velocity.Z *= speedScale;
        }

        // Contatos fora do centro aplicam torque. Amortecimento angular configurável
        // protege contra giro perpétuo e acúmulo de energia em contatos sucessivos.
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
                // Em plataformas horizontais, use a resultante da área de
                // apoio: no interior ela passa sob o centro de massa; na borda
                // fica limitada ao contorno real da superfície.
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

                // Resistência ao rolamento: uma única ponta de contato pode
                // gerar torque num cubo apoiado, mas esse torque não deve ser
                // reaplicado indefinidamente quando o corpo já está em repouso.
                // Só estabiliza repouso sobre piso quase horizontal. Rampa,
                // deslizamento e saída de borda precisam conservar a velocidade
                // tangencial para que o corpo possa entrar em voo balístico.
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
