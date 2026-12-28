#include "AnimationSystem.h"
#include "../../Scene/Scene/Scene.h"
#include "../../Scene/Entity/Entity.h"
#include "../../Scene/Components/AnimationComponent.h"
#include "../../Renderer/Shader/Shader.h"
#include "../Physics/PhysicsWorld.h"
#include <glm/gtx/quaternion.hpp>
#include <glm/glm.hpp>
#include <cmath>
#include <algorithm>
#include <unordered_map>
#include <cstdint>
#include <glm/gtc/matrix_transform.hpp>

namespace
{
    struct SkinningScratch
    {
        std::vector<glm::vec3> translations;
        std::vector<glm::quat> rotations;
        std::vector<glm::vec3> scales;
        std::vector<glm::mat4> local;
        std::vector<glm::mat4> global;
        std::vector<uint8_t> visit;
    };

    float ApplyEasing(float t, AnimationComponent::EasingType type)
    {
        t = std::clamp(t, 0.0f, 1.0f);
        switch (type)
        {
        case AnimationComponent::EasingType::SmoothStep:
            return t * t * (3.0f - 2.0f * t);
        case AnimationComponent::EasingType::EaseIn:
            return t * t;
        case AnimationComponent::EasingType::EaseOut:
            return 1.0f - (1.0f - t) * (1.0f - t);
        case AnimationComponent::EasingType::EaseInOut:
            return t < 0.5f ? 2.0f * t * t : 1.0f - 2.0f * (1.0f - t) * (1.0f - t);
        case AnimationComponent::EasingType::Brake:
            // "Frear": começa rápido e desacelera forte perto do alvo, para o
            // movimento/escala assentar suave ao trocar de estado.
            return 1.0f - std::pow(1.0f - t, 3.0f);
        case AnimationComponent::EasingType::Linear:
        default:
            return t;
        }
    }

    void UpdateImportedSkin(AnimationComponent& animation, float time,
                            Scene* scene = nullptr, Entity* owner = nullptr,
                            float deltaTime = 0.0f)
    {
        const auto& asset = animation.ImportedAsset;
        if (!asset || asset->Nodes.empty() || asset->JointNodeIndices.empty()) return;
        if ((!animation.Clip || animation.Clip->NodeTracks.empty()) && !asset->Clips.empty())
        {
            auto selected = std::find_if(asset->Clips.begin(), asset->Clips.end(), [&](const auto& clip)
                { return clip && clip->Name == animation.ImportedClipName; });
            animation.Clip = selected != asset->Clips.end() ? *selected : asset->Clips.front();
            animation.ImportedClipName = animation.Clip->Name;
        }

        const auto& nodes = asset->Nodes;
        const float duration = animation.Clip ? animation.Clip->Duration : 0.0f;
        float sampleTime = time;
        if (duration > 0.0f)
        {
            if (animation.Clip->Loop) { sampleTime = std::fmod(sampleTime, duration); if (sampleTime < 0.0f) sampleTime += duration; }
            else sampleTime = std::clamp(sampleTime, 0.0f, duration);
        }
        const size_t jointCount = std::min<size_t>(asset->JointNodeIndices.size(), Shader::MAX_SKIN_JOINTS);
        const float cacheTime = animation.Clip && !animation.Clip->NodeTracks.empty() ? sampleTime : 0.0f;
        const bool isTransitionBlending = animation.TransitionBlending &&
            animation.TransitionBlendDuration > 0.0f &&
            animation.TransitionSourceNodeTranslations.size() == nodes.size() &&
            animation.TransitionSourceNodeRotations.size() == nodes.size() &&
            animation.TransitionSourceNodeScales.size() == nodes.size();
        const bool simulateRagdoll = animation.RagdollEnabled &&
            animation.RagdollSimulating && scene && owner && !animation.RagdollBodies.empty();
        if (!simulateRagdoll && !isTransitionBlending &&
            animation.CachedSkinAsset == asset.get() && animation.CachedSkinClip == animation.Clip.get() &&
            animation.CachedSkinSampleTime == cacheTime && animation.SkinMatrices.size() == jointCount)
            return;

        // UpdateImportedSkin roda serialmente no loop da engine. Um scratch
        // reutilizado por thread elimina seis alocações por personagem/quadro
        // sem manter buffers grandes duplicados em cada componente.
        thread_local SkinningScratch scratch;
        auto& translations = scratch.translations;
        auto& rotations = scratch.rotations;
        auto& scales = scratch.scales;
        auto& local = scratch.local;
        auto& global = scratch.global;
        auto& visit = scratch.visit;
        translations.resize(nodes.size());
        rotations.resize(nodes.size());
        scales.resize(nodes.size());
        local.resize(nodes.size());
        global.resize(nodes.size());
        visit.resize(nodes.size());
        std::fill(visit.begin(), visit.end(), uint8_t{ 0 });
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            translations[i] = nodes[i].BindTranslation;
            rotations[i] = nodes[i].BindRotation;
            scales[i] = nodes[i].BindScale;
        }
        if (animation.Clip)
        {
            for (const AnimationNodeTrack& track : animation.Clip->NodeTracks)
            {
                if (track.NodeIndex < 0 || static_cast<size_t>(track.NodeIndex) >= nodes.size()) continue;
                const size_t i = static_cast<size_t>(track.NodeIndex);
                if (!track.Translation.Keys.empty()) translations[i] = track.Translation.Evaluate(sampleTime);
                if (!track.Rotation.Keys.empty()) rotations[i] = track.Rotation.Evaluate(sampleTime);
                if (!track.Scale.Keys.empty()) scales[i] = track.Scale.Evaluate(sampleTime);
            }
        }
        if (isTransitionBlending)
        {
            const float rawAlpha = std::clamp(
                animation.TransitionBlendElapsed / animation.TransitionBlendDuration, 0.0f, 1.0f);
            const float blendAlpha = ApplyEasing(rawAlpha, animation.TransitionEasing);
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                translations[i] = glm::mix(animation.TransitionSourceNodeTranslations[i], translations[i], blendAlpha);
                glm::quat qSrc = animation.TransitionSourceNodeRotations[i];
                glm::quat qDst = rotations[i];
                if (glm::dot(qSrc, qDst) < 0.0f)
                    qDst = -qDst;
                rotations[i] = glm::slerp(qSrc, qDst, blendAlpha);
                scales[i] = glm::mix(animation.TransitionSourceNodeScales[i], scales[i], blendAlpha);
            }
        }
        for (size_t i = 0; i < nodes.size(); ++i)
            local[i] = glm::translate(glm::mat4(1.0f), translations[i]) * glm::mat4_cast(rotations[i]) * glm::scale(glm::mat4(1.0f), scales[i]);

        auto resolveGlobal = [&](auto&& self, size_t i) -> const glm::mat4& {
            if (visit[i] == 2) return global[i];
            if (visit[i] == 1) { global[i] = local[i]; visit[i] = 2; return global[i]; }
            visit[i] = 1;
            const int parent = nodes[i].Parent;
            global[i] = parent >= 0 && static_cast<size_t>(parent) < nodes.size()
                ? self(self, static_cast<size_t>(parent)) * local[i] : local[i];
            visit[i] = 2;
            return global[i];
        };
        for (size_t i = 0; i < nodes.size(); ++i) resolveGlobal(resolveGlobal, i);

        // Position-based articulated ragdoll: bone origins are integrated at a
        // fixed rate, parent/child distances and swing limits are solved with
        // a small PBD loop, then bone poses are blended back into the skin.
        if (simulateRagdoll)
        {
            glm::mat4 entityWorld = owner->GetTransform().WorldMatrix;
            const glm::mat4 inverseEntityWorld = glm::inverse(entityWorld);
            const bool validWorld = std::isfinite(entityWorld[3].x) &&
                std::isfinite(entityWorld[3].y) && std::isfinite(entityWorld[3].z);
            if (validWorld)
            {
                if (!animation.RagdollRuntimeInitialized)
                {
                    for (auto& body : animation.RagdollBodies)
                    {
                        if (body.NodeIndex < 0 || static_cast<size_t>(body.NodeIndex) >= global.size())
                            continue;
                        const glm::vec3 skeletonPosition(global[static_cast<size_t>(body.NodeIndex)][3]);
                        body.WorldPosition = glm::vec3(entityWorld * glm::vec4(skeletonPosition, 1.0f));
                        body.Velocity = glm::vec3(0.0f);
                    }
                    animation.RagdollRuntimeInitialized = true;
                    animation.RagdollAccumulator = 0.0f;
                }

                constexpr float ragdollStep = 1.0f / 60.0f;
                constexpr int maximumCatchupSteps = 6;
                animation.RagdollAccumulator = std::min(
                    animation.RagdollAccumulator + std::clamp(deltaTime, 0.0f, 0.1f),
                    ragdollStep * static_cast<float>(maximumCatchupSteps));
                int stepCount = 0;
                const uint32_t collisionMask = owner->PhysicsCollisionMask;
                auto resolveWorldCollision = [&](AnimationComponent::RagdollBody& body,
                                                 const glm::vec3& previousPosition,
                                                 glm::vec3& contactNormal)
                {
                    const glm::vec3 displacement = body.WorldPosition - previousPosition;
                    const float distance = glm::length(displacement);
                    PhysicsWorld::RaycastHit hit;
                    bool collided = false;
                    if (distance > 1e-5f && PhysicsWorld::Raycast(*scene,
                        Vector3(previousPosition.x, previousPosition.y, previousPosition.z),
                        Vector3(displacement.x / distance, displacement.y / distance, displacement.z / distance),
                        distance + body.Radius, collisionMask, false, hit, owner->GetID(), owner->PhysicsLayer))
                    {
                        const glm::vec3 normal(hit.Normal.X, hit.Normal.Y, hit.Normal.Z);
                        contactNormal = normal;
                        body.WorldPosition = glm::vec3(hit.Point.X, hit.Point.Y, hit.Point.Z) +
                            normal * (body.Radius + 0.002f);
                        collided = true;
                    }
                    if (!collided)
                    {
                        if (PhysicsWorld::Raycast(*scene,
                            Vector3(body.WorldPosition.x, body.WorldPosition.y, body.WorldPosition.z),
                            Vector3(0.0f, -1.0f, 0.0f), body.Radius + 0.01f,
                            collisionMask, false, hit, owner->GetID(), owner->PhysicsLayer) &&
                            hit.Distance <= body.Radius + 0.01f)
                        {
                            const glm::vec3 normal(hit.Normal.X, hit.Normal.Y, hit.Normal.Z);
                            contactNormal = normal;
                            body.WorldPosition = glm::vec3(hit.Point.X, hit.Point.Y, hit.Point.Z) +
                                normal * (body.Radius + 0.002f);
                        }
                    }
                };

                while (animation.RagdollAccumulator >= ragdollStep && stepCount++ < maximumCatchupSteps)
                {
                    std::vector<glm::vec3> previousPositions(animation.RagdollBodies.size());
                    std::vector<glm::vec3> contactNormals(animation.RagdollBodies.size(), glm::vec3(0.0f));
                    for (size_t i = 0; i < animation.RagdollBodies.size(); ++i)
                    {
                        auto& body = animation.RagdollBodies[i];
                        previousPositions[i] = body.WorldPosition;
                        if (!body.Enabled) continue;
                        body.Velocity.y -= 9.81f * std::clamp(animation.RagdollGravityScale, 0.0f, 8.0f) * ragdollStep;
                        body.Velocity *= std::exp(-0.08f * ragdollStep);
                        body.WorldPosition += body.Velocity * ragdollStep;
                        resolveWorldCollision(body, previousPositions[i], contactNormals[i]);
                    }

                    const int iterations = std::clamp(animation.RagdollSolverIterations, 2, 12);
                    for (int iteration = 0; iteration < iterations; ++iteration)
                    {
                        for (size_t i = 0; i < animation.RagdollBodies.size(); ++i)
                        {
                            auto& child = animation.RagdollBodies[i];
                            const int parentIndex = child.ParentBodyIndex;
                            if (!child.Enabled || parentIndex < 0 ||
                                static_cast<size_t>(parentIndex) >= animation.RagdollBodies.size()) continue;
                            auto& parent = animation.RagdollBodies[static_cast<size_t>(parentIndex)];
                            if (!parent.Enabled || child.RestLength <= 1e-5f) continue;
                            glm::vec3 delta = child.WorldPosition - parent.WorldPosition;
                            float length = glm::length(delta);
                            if (length < 1e-6f) continue;
                            glm::vec3 direction = delta / length;
                            const glm::vec3 restDirection = glm::normalize(glm::mat3(entityWorld) * child.RestDirection);
                            const float maxAngle = glm::radians(std::clamp(child.MaxSwingDegrees, 0.0f, 180.0f));
                            const float angle = std::acos(std::clamp(glm::dot(restDirection, direction), -1.0f, 1.0f));
                            if (angle > maxAngle)
                            {
                                glm::vec3 axis = glm::cross(restDirection, direction);
                                if (glm::dot(axis, axis) < 1e-8f)
                                    axis = glm::cross(restDirection, glm::vec3(0.0f, 0.0f, 1.0f));
                                if (glm::dot(axis, axis) < 1e-8f)
                                    axis = glm::cross(restDirection, glm::vec3(0.0f, 1.0f, 0.0f));
                                direction = glm::normalize(glm::angleAxis(maxAngle, glm::normalize(axis)) * restDirection);
                            }
                            const float inverseChildMass = 1.0f / std::max(child.Mass, 0.001f);
                            const float inverseParentMass = 1.0f / std::max(parent.Mass, 0.001f);
                            const float inverseMassSum = inverseChildMass + inverseParentMass;
                            const glm::vec3 error = child.WorldPosition -
                                (parent.WorldPosition + direction * child.RestLength);
                            child.WorldPosition -= error * (inverseChildMass / inverseMassSum);
                            parent.WorldPosition += error * (inverseParentMass / inverseMassSum);
                        }
                        // Non-adjacent body spheres cannot pass through each other.
                        for (size_t a = 0; a < animation.RagdollBodies.size(); ++a)
                            for (size_t b = a + 1; b < animation.RagdollBodies.size(); ++b)
                            {
                                auto& bodyA = animation.RagdollBodies[a];
                                auto& bodyB = animation.RagdollBodies[b];
                                if (!bodyA.Enabled || !bodyB.Enabled ||
                                    bodyA.ParentBodyIndex == static_cast<int>(b) ||
                                    bodyB.ParentBodyIndex == static_cast<int>(a)) continue;
                                glm::vec3 delta = bodyB.WorldPosition - bodyA.WorldPosition;
                                const float distance = glm::length(delta);
                                const float minimum = bodyA.Radius + bodyB.Radius;
                                if (distance >= minimum || minimum <= 1e-5f) continue;
                                const glm::vec3 normal = distance > 1e-6f
                                    ? delta / distance : glm::vec3(0.0f, 1.0f, 0.0f);
                                const float correction = minimum - distance;
                                const float inverseMassA = 1.0f / std::max(bodyA.Mass, 0.001f);
                                const float inverseMassB = 1.0f / std::max(bodyB.Mass, 0.001f);
                                const float inverseMassSum = inverseMassA + inverseMassB;
                                bodyA.WorldPosition -= normal * (correction * inverseMassA / inverseMassSum);
                                bodyB.WorldPosition += normal * (correction * inverseMassB / inverseMassSum);
                            }
                    }
                    for (auto& body : animation.RagdollBodies)
                    {
                        const size_t index = static_cast<size_t>(&body - animation.RagdollBodies.data());
                        if (body.Enabled)
                            resolveWorldCollision(body, body.WorldPosition, contactNormals[index]);
                    }
                    for (size_t i = 0; i < animation.RagdollBodies.size(); ++i)
                    {
                        auto& body = animation.RagdollBodies[i];
                        if (!body.Enabled) continue;
                        body.Velocity = (body.WorldPosition - previousPositions[i]) / ragdollStep;
                        const glm::vec3 normal = contactNormals[i];
                        if (glm::dot(normal, normal) > 1e-8f)
                        {
                            const float normalSpeed = glm::dot(body.Velocity, normal);
                            if (normalSpeed < 0.0f)
                                body.Velocity -= normal * ((1.0f + std::clamp(body.Restitution, 0.0f, 1.0f)) * normalSpeed);
                            const float remainingNormalSpeed = glm::dot(body.Velocity, normal);
                            const glm::vec3 tangentVelocity = body.Velocity - normal * remainingNormalSpeed;
                            const float frictionStep = std::clamp(body.Friction * 8.0f * ragdollStep, 0.0f, 1.0f);
                            body.Velocity -= tangentVelocity * frictionStep;
                        }
                        if (!std::isfinite(body.Velocity.x) || !std::isfinite(body.Velocity.y) ||
                            !std::isfinite(body.Velocity.z)) body.Velocity = glm::vec3(0.0f);
                    }
                    animation.RagdollAccumulator -= ragdollStep;
                }

                const float blend = std::clamp(animation.RagdollBlend, 0.0f, 1.0f);
                std::vector<glm::vec3> sampledPositions(global.size());
                std::vector<glm::quat> sampledRotations(global.size());
                for (size_t i = 0; i < global.size(); ++i)
                {
                    sampledPositions[i] = glm::vec3(global[i][3]);
                    sampledRotations[i] = glm::normalize(glm::quat_cast(global[i]));
                }
                for (const auto& body : animation.RagdollBodies)
                {
                    if (!body.Enabled || body.NodeIndex < 0 || static_cast<size_t>(body.NodeIndex) >= global.size())
                        continue;
                    const size_t nodeIndex = static_cast<size_t>(body.NodeIndex);
                    const glm::vec3 simulatedPosition = glm::vec3(inverseEntityWorld *
                        glm::vec4(body.WorldPosition, 1.0f));
                    glm::quat simulatedRotation = sampledRotations[nodeIndex];
                    if (body.ParentBodyIndex >= 0 &&
                        static_cast<size_t>(body.ParentBodyIndex) < animation.RagdollBodies.size())
                    {
                        const auto& parentBody = animation.RagdollBodies[static_cast<size_t>(body.ParentBodyIndex)];
                        if (parentBody.NodeIndex >= 0 && static_cast<size_t>(parentBody.NodeIndex) < global.size())
                        {
                            const glm::vec3 sourceSegment = sampledPositions[nodeIndex] -
                                sampledPositions[static_cast<size_t>(parentBody.NodeIndex)];
                            const glm::vec3 physicalSegment = simulatedPosition - glm::vec3(inverseEntityWorld *
                                glm::vec4(parentBody.WorldPosition, 1.0f));
                            if (glm::dot(sourceSegment, sourceSegment) > 1e-8f &&
                                glm::dot(physicalSegment, physicalSegment) > 1e-8f)
                                simulatedRotation = glm::rotation(glm::normalize(sourceSegment),
                                    glm::normalize(physicalSegment)) * simulatedRotation;
                        }
                    }
                    const glm::vec3 position = glm::mix(sampledPositions[nodeIndex], simulatedPosition, blend);
                    glm::quat sourceRotation = sampledRotations[nodeIndex];
                    if (glm::dot(sourceRotation, simulatedRotation) < 0.0f) simulatedRotation = -simulatedRotation;
                    const glm::quat rotation = glm::normalize(glm::slerp(sourceRotation, simulatedRotation, blend));
                    const glm::vec3 c0(global[nodeIndex][0]), c1(global[nodeIndex][1]), c2(global[nodeIndex][2]);
                    const glm::vec3 scale(glm::length(c0), glm::length(c1), glm::length(c2));
                    global[nodeIndex] = glm::translate(glm::mat4(1.0f), position) *
                        glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
                }
            }
        }

        glm::mat4 inverseMesh(1.0f);
        if (asset->MeshNodeIndex >= 0 && static_cast<size_t>(asset->MeshNodeIndex) < global.size())
            inverseMesh = glm::inverse(global[static_cast<size_t>(asset->MeshNodeIndex)]);
        animation.SkinMatrices.resize(jointCount);
        for (size_t i = 0; i < jointCount; ++i)
        {
            const int node = asset->JointNodeIndices[i];
            if (node < 0 || static_cast<size_t>(node) >= global.size()) continue;
            const glm::mat4 inverseBind = i < asset->InverseBindMatrices.size()
                ? asset->InverseBindMatrices[i] : glm::mat4(1.0f);
            animation.SkinMatrices[i] = inverseMesh * global[static_cast<size_t>(node)] * inverseBind;
        }
        animation.CachedSkinAsset = asset.get();
        animation.CachedSkinClip = animation.Clip.get();
        animation.CachedSkinSampleTime = isTransitionBlending ? -1.0f : cacheTime;
    }

    void CaptureSourceNodePose(AnimationComponent& animation)
    {
        const auto& asset = animation.ImportedAsset;
        if (!asset || asset->Nodes.empty())
        {
            animation.TransitionSourceNodeTranslations.clear();
            animation.TransitionSourceNodeRotations.clear();
            animation.TransitionSourceNodeScales.clear();
            return;
        }
        const auto& nodes = asset->Nodes;
        animation.TransitionSourceNodeTranslations.resize(nodes.size());
        animation.TransitionSourceNodeRotations.resize(nodes.size());
        animation.TransitionSourceNodeScales.resize(nodes.size());
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            animation.TransitionSourceNodeTranslations[i] = nodes[i].BindTranslation;
            animation.TransitionSourceNodeRotations[i] = nodes[i].BindRotation;
            animation.TransitionSourceNodeScales[i] = nodes[i].BindScale;
        }
        if (animation.Clip && !animation.Clip->NodeTracks.empty())
        {
            float sampleTime = animation.Time;
            const float duration = animation.Clip->Duration;
            if (duration > 0.0f)
            {
                if (animation.Clip->Loop)
                {
                    sampleTime = std::fmod(sampleTime, duration);
                    if (sampleTime < 0.0f) sampleTime += duration;
                }
                else
                {
                    sampleTime = std::clamp(sampleTime, 0.0f, duration);
                }
            }
            for (const AnimationNodeTrack& track : animation.Clip->NodeTracks)
            {
                if (track.NodeIndex < 0 || static_cast<size_t>(track.NodeIndex) >= nodes.size()) continue;
                const size_t i = static_cast<size_t>(track.NodeIndex);
                if (!track.Translation.Keys.empty())
                    animation.TransitionSourceNodeTranslations[i] = track.Translation.Evaluate(sampleTime);
                if (!track.Rotation.Keys.empty())
                    animation.TransitionSourceNodeRotations[i] = track.Rotation.Evaluate(sampleTime);
                if (!track.Scale.Keys.empty())
                    animation.TransitionSourceNodeScales[i] = track.Scale.Evaluate(sampleTime);
            }
        }
    }

    bool EnterState(Entity& entity, const std::string& stateName, float blendDuration = 0.0f,
        AnimationComponent::EasingType blendEasing = AnimationComponent::EasingType::SmoothStep)
    {
        AnimationComponent& animation = entity.GetAnimationComponent();
        const auto state = std::find_if(animation.States.begin(), animation.States.end(),
            [&](const AnimationComponent::State& candidate) { return candidate.Name == stateName; });
        if (state == animation.States.end() || !state->Clip) return false;
        const Transform& source = entity.GetTransform();
        animation.TransitionSourcePosition = glm::vec3(source.Position.X, source.Position.Y, source.Position.Z);
        animation.TransitionSourceRotation = source.Rotation;
        animation.TransitionSourceScale = glm::vec3(source.Scale.X, source.Scale.Y, source.Scale.Z);
        if (blendDuration > 0.0f && animation.ImportedAsset)
            CaptureSourceNodePose(animation);
        animation.TransitionBlendElapsed = 0.0f;
        animation.TransitionBlendDuration = std::max(0.0f, blendDuration);
        animation.TransitionBlending = animation.TransitionBlendDuration > 0.0f;
        animation.TransitionEasing = blendEasing;
        animation.CurrentState = state->Name;
        animation.SetClip(state->Clip);
        animation.RuntimeBlend = 0.0f;
        animation.Play();
        return true;
    }
}

bool AnimationSystem::BuildDefaultRagdoll(Entity& entity)
{
    AnimationComponent& animation = entity.GetAnimationComponent();
    const auto& asset = animation.ImportedAsset;
    if (!asset || asset->Nodes.empty() || asset->JointNodeIndices.empty()) return false;

    const size_t count = std::min<size_t>(asset->JointNodeIndices.size(), Shader::MAX_SKIN_JOINTS);
    std::vector<glm::mat4> bindGlobal(asset->Nodes.size(), glm::mat4(1.0f));
    std::vector<uint8_t> visit(asset->Nodes.size(), 0);
    auto resolveBind = [&](auto&& self, size_t index) -> const glm::mat4&
    {
        if (visit[index] == 2) return bindGlobal[index];
        if (visit[index] == 1) return bindGlobal[index];
        visit[index] = 1;
        const auto& node = asset->Nodes[index];
        const glm::mat4 local = glm::translate(glm::mat4(1.0f), node.BindTranslation) *
            glm::mat4_cast(node.BindRotation) * glm::scale(glm::mat4(1.0f), node.BindScale);
        bindGlobal[index] = node.Parent >= 0 && static_cast<size_t>(node.Parent) < asset->Nodes.size()
            ? self(self, static_cast<size_t>(node.Parent)) * local : local;
        visit[index] = 2;
        return bindGlobal[index];
    };
    for (size_t i = 0; i < asset->Nodes.size(); ++i) resolveBind(resolveBind, i);

    std::unordered_map<int, int> bodyByNode;
    animation.RagdollBodies.clear();
    animation.RagdollBodies.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        const int nodeIndex = asset->JointNodeIndices[i];
        if (nodeIndex < 0 || static_cast<size_t>(nodeIndex) >= asset->Nodes.size()) continue;
        AnimationComponent::RagdollBody body;
        body.NodeIndex = nodeIndex;
        bodyByNode[nodeIndex] = static_cast<int>(animation.RagdollBodies.size());
        animation.RagdollBodies.push_back(body);
    }
    for (size_t i = 0; i < animation.RagdollBodies.size(); ++i)
    {
        auto& body = animation.RagdollBodies[i];
        int parentNode = asset->Nodes[static_cast<size_t>(body.NodeIndex)].Parent;
        while (parentNode >= 0 && static_cast<size_t>(parentNode) < asset->Nodes.size())
        {
            const auto found = bodyByNode.find(parentNode);
            if (found != bodyByNode.end())
            {
                body.ParentBodyIndex = found->second;
                break;
            }
            parentNode = asset->Nodes[static_cast<size_t>(parentNode)].Parent;
        }
        if (body.ParentBodyIndex >= 0)
        {
            const auto& parent = animation.RagdollBodies[static_cast<size_t>(body.ParentBodyIndex)];
            const glm::vec3 parentPosition(bindGlobal[static_cast<size_t>(parent.NodeIndex)][3]);
            const glm::vec3 position(bindGlobal[static_cast<size_t>(body.NodeIndex)][3]);
            const glm::vec3 segment = position - parentPosition;
            body.RestLength = glm::length(segment);
            if (body.RestLength > 1e-5f) body.RestDirection = segment / body.RestLength;
            body.Radius = std::clamp(body.RestLength * 0.22f, 0.025f, 0.18f);
        }
        else
        {
            body.Radius = 0.12f;
            body.RestLength = 0.0f;
        }
        body.BindPosition = glm::vec3(bindGlobal[static_cast<size_t>(body.NodeIndex)][3]);
        body.BindPoseValid = true;
        body.Mass = body.ParentBodyIndex < 0 ? 2.5f : 1.0f;
        body.Friction = 0.65f;
        body.Restitution = 0.05f;
        body.MaxSwingDegrees = 150.0f;
    }
    animation.RagdollEnabled = true;
    animation.RagdollSimulating = false;
    animation.RagdollRuntimeInitialized = false;
    animation.RagdollAccumulator = 0.0f;
    animation.CachedSkinSampleTime = -1.0f;
    return !animation.RagdollBodies.empty();
}

bool AnimationSystem::RefreshRagdollBindPose(Entity& entity)
{
    AnimationComponent& animation = entity.GetAnimationComponent();
    const auto& asset = animation.ImportedAsset;
    if (!asset || asset->Nodes.empty() || animation.RagdollBodies.empty()) return false;

    std::vector<glm::mat4> bindGlobal(asset->Nodes.size(), glm::mat4(1.0f));
    std::vector<uint8_t> visit(asset->Nodes.size(), 0);
    auto resolveBind = [&](auto&& self, size_t index) -> const glm::mat4&
    {
        if (visit[index] == 2) return bindGlobal[index];
        if (visit[index] == 1) return bindGlobal[index];
        visit[index] = 1;
        const auto& node = asset->Nodes[index];
        const glm::mat4 local = glm::translate(glm::mat4(1.0f), node.BindTranslation) *
            glm::mat4_cast(node.BindRotation) * glm::scale(glm::mat4(1.0f), node.BindScale);
        bindGlobal[index] = node.Parent >= 0 && static_cast<size_t>(node.Parent) < asset->Nodes.size()
            ? self(self, static_cast<size_t>(node.Parent)) * local : local;
        visit[index] = 2;
        return bindGlobal[index];
    };
    for (size_t i = 0; i < asset->Nodes.size(); ++i) resolveBind(resolveBind, i);

    bool refreshed = false;
    const glm::mat4 entityWorld = entity.GetTransform().WorldMatrix;
    for (auto& body : animation.RagdollBodies)
    {
        if (body.NodeIndex < 0 || static_cast<size_t>(body.NodeIndex) >= bindGlobal.size())
            continue;
        body.BindPosition = glm::vec3(bindGlobal[static_cast<size_t>(body.NodeIndex)][3]);
        body.BindPoseValid = true;
        body.WorldPosition = glm::vec3(entityWorld * glm::vec4(body.BindPosition, 1.0f));
        body.Velocity = glm::vec3(0.0f);
        refreshed = true;
    }
    return refreshed;
}

bool AnimationSystem::StartRagdoll(Entity& entity)
{
    AnimationComponent& animation = entity.GetAnimationComponent();
    if (animation.RagdollBodies.empty() && !BuildDefaultRagdoll(entity)) return false;
    animation.RagdollEnabled = true;
    animation.RagdollSimulating = true;
    animation.RagdollRuntimeInitialized = false;
    animation.RagdollAccumulator = 0.0f;
    animation.Playing = false;
    animation.CachedSkinSampleTime = -1.0f;
    return true;
}

void AnimationSystem::StopRagdoll(Entity& entity)
{
    AnimationComponent& animation = entity.GetAnimationComponent();
    animation.RagdollSimulating = false;
    animation.RagdollRuntimeInitialized = false;
    animation.RagdollAccumulator = 0.0f;
    for (auto& body : animation.RagdollBodies) body.Velocity = glm::vec3(0.0f);
    animation.CachedSkinSampleTime = -1.0f;
}

static void DecomposeTransform(const glm::mat4& m, glm::vec3& outPos, glm::quat& outRot, glm::vec3& outScale)
{
    // translation
    outPos = glm::vec3(m[3]);

    // extract scale from columns
    glm::vec3 col0 = glm::vec3(m[0]);
    glm::vec3 col1 = glm::vec3(m[1]);
    glm::vec3 col2 = glm::vec3(m[2]);
    outScale.x = glm::length(col0);
    outScale.y = glm::length(col1);
    outScale.z = glm::length(col2);

    // remove scale from matrix to get pure rotation
    glm::mat4 rotMat = m;
    if (outScale.x != 0.0f) { rotMat[0] /= outScale.x; }
    if (outScale.y != 0.0f) { rotMat[1] /= outScale.y; }
    if (outScale.z != 0.0f) { rotMat[2] /= outScale.z; }

    outRot = glm::quat_cast(rotMat);
}

void AnimationSystem::BeginPlay(Scene& scene)
{
    for (Entity& entity : scene.GetEntities())
    {
        AnimationComponent& animation = entity.GetAnimationComponent();
        if (!entity.IsEditorOnly() && animation.Enabled && animation.StateMachineEnabled &&
            !animation.States.empty())
        {
            const std::string initial = animation.InitialState.empty()
                ? animation.States.front().Name : animation.InitialState;
            animation.TransitionBlending = false;
            if (EnterState(entity, initial))
            {
                if (!animation.PlayOnStart) animation.Pause();
                continue;
            }
        }
        if (!entity.IsEditorOnly() && animation.Clip && animation.Enabled && animation.PlayOnStart)
        {
            animation.Time = 0.0f;
            animation.RuntimeBlend = 1.0f;
            animation.Play();
        }
        else
        {
            animation.Pause();
        }
        if (animation.ImportedAsset)
            UpdateImportedSkin(animation, animation.Time, &scene, &entity, 0.0f);
    }
}

void AnimationSystem::ApplyPoseAtTime(Entity& entity, float time, float deltaTime)
{
    AnimationComponent& ac = entity.GetAnimationComponent();
    if (!ac.Enabled || !ac.Clip) return;
    if (ac.ImportedAsset && !ac.Clip->NodeTracks.empty())
    {
        UpdateImportedSkin(ac, time, nullptr, &entity, 0.0f);
        return;
    }

    // wrap time in loop mode and apply easing to time sampling (so ease in/out affects clip progression)
    float t = time;
    float dur = ac.Clip->Duration;
    if (dur > 0.0f) {
        if (ac.Clip->Loop) {
            t = fmod(t, dur);
            if (t < 0.0f) t += dur;
        } else {
            t = std::clamp(t, 0.0f, dur);
        }
    }

    // apply easing to the normalized time so easing changes the motion curve across the clip
    float sampleT = t;
    if (dur > 0.0f && ac.Easing != AnimationComponent::EasingType::Linear)
    {
        float tn = std::clamp(t / dur, 0.0f, 1.0f);
        tn = ApplyEasing(tn, ac.Easing);
        sampleT = tn * dur;
    }

    // Avalia diretamente as curvas TRS (evita montar e decompor mat4 e preserva escalas negativas).
    const glm::vec3 pos = ac.Clip->Position.Keys.empty()
        ? glm::vec3(entity.GetTransform().Position.X, entity.GetTransform().Position.Y, entity.GetTransform().Position.Z)
        : ac.Clip->Position.Evaluate(sampleT);
    const glm::quat rot = ac.Clip->Rotation.Keys.empty()
        ? entity.GetTransform().Rotation
        : ac.Clip->Rotation.Evaluate(sampleT);
    const glm::vec3 scl = ac.Clip->Scale.Keys.empty()
        ? glm::vec3(entity.GetTransform().Scale.X, entity.GetTransform().Scale.Y, entity.GetTransform().Scale.Z)
        : ac.Clip->Scale.Evaluate(sampleT);

    Transform& tr = entity.GetTransform();
    // Calculate eased weight (used to blend from current pose towards sampled pose)
    const float easedWeight = ApplyEasing(std::clamp(ac.Weight, 0.0f, 1.0f), ac.Easing);

    glm::vec3 targetPos(pos.x, pos.y, pos.z);
    glm::quat targetRot = rot;
    glm::vec3 targetScl(scl.x, scl.y, scl.z);

    glm::vec3 curPos(tr.Position.X, tr.Position.Y, tr.Position.Z);
    glm::quat curRot = tr.Rotation;
    glm::vec3 curScl(tr.Scale.X, tr.Scale.Y, tr.Scale.Z);

    // compute the intended new pose based on easing/blend (shortest-path slerp)
    glm::vec3 newPos = glm::mix(curPos, targetPos, easedWeight);
    glm::quat slerpTargetRot = glm::dot(curRot, targetRot) < 0.0f ? -targetRot : targetRot;
    glm::quat newRot = glm::slerp(curRot, slerpTargetRot, easedWeight);
    glm::vec3 newScl = glm::mix(curScl, targetScl, easedWeight);

    // If smoothing enabled, further smooth from the *current* towards the *intended new* using an
    // exponential factor independent of frame rate. This ensures smoothing still applies even when
    // easedWeight == 1.0 (full blend) because smoothing is separate from blending.
    if (ac.UseSmoothing && deltaTime > 0.0f)
    {
        const float alpha = 1.0f - std::exp(-ac.Smoothness * deltaTime);
        glm::vec3 smoothPos = glm::mix(curPos, newPos, alpha);
        glm::quat smoothTargetRot = glm::dot(curRot, newRot) < 0.0f ? -newRot : newRot;
        glm::quat smoothRot = glm::slerp(curRot, smoothTargetRot, alpha);
        glm::vec3 smoothScl = glm::mix(curScl, newScl, alpha);
        tr.Position = Vector3(smoothPos.x, smoothPos.y, smoothPos.z);
        tr.Rotation = smoothRot;
        tr.Scale = Vector3(smoothScl.x, smoothScl.y, smoothScl.z);
    }
    else
    {
        tr.Position = Vector3(newPos.x, newPos.y, newPos.z);
        tr.Rotation = newRot;
        tr.Scale = Vector3(newScl.x, newScl.y, newScl.z);
    }
    glm::vec3 euler = glm::degrees(glm::eulerAngles(tr.Rotation));
    tr.EulerRotation.X = euler.x;
    tr.EulerRotation.Y = euler.y;
    tr.EulerRotation.Z = euler.z;
}

void AnimationSystem::Update(Scene& scene, float deltaTime)
{
    auto& entities = scene.GetEntities();
    for (Entity& ent : entities)
    {
        if (!ent.Active || ent.IsEditorOnly()) continue;
        AnimationComponent& ac = ent.GetAnimationComponent();
        if (!ac.Enabled || (!ac.Clip && !ac.ImportedAsset)) continue;
        if (!ac.Clip && ac.ImportedAsset && !ac.ImportedAsset->Clips.empty())
        {
            auto selected = std::find_if(ac.ImportedAsset->Clips.begin(), ac.ImportedAsset->Clips.end(),
                [&](const auto& clip) { return clip && clip->Name == ac.ImportedClipName; });
            ac.Clip = selected != ac.ImportedAsset->Clips.end() ? *selected : ac.ImportedAsset->Clips.front();
        }
        if (!ac.Clip) { UpdateImportedSkin(ac, ac.Time, &scene, &ent, deltaTime); continue; }

        if (ac.Playing && ac.StateMachineEnabled && !ac.CurrentState.empty())
        {
            for (const AnimationComponent::Transition& transition : ac.Transitions)
            {
                if (transition.From != ac.CurrentState) continue;
                const auto parameter = ac.BoolParameters.find(transition.BoolParameter);
                const bool value = parameter != ac.BoolParameters.end() && parameter->second;
                if (value != transition.ExpectedValue) continue;
                const float normalizedTime = ac.Clip->Duration > 0.0f
                    ? ac.Time / ac.Clip->Duration : 0.0f;
                if (normalizedTime + 1e-5f < transition.ExitTimeNormalized) continue;
                if (EnterState(ent, transition.To, transition.BlendDuration, transition.BlendEasing)) break;
            }
        }

        if (ac.Playing)
        {
            ac.Time += deltaTime * ac.Speed;
            bool finishedNonLoop = false;
            if (ac.Clip->Duration > 0.0f && !ac.Clip->Loop)
            {
                if (ac.Speed >= 0.0f && ac.Time >= ac.Clip->Duration)
                {
                    ac.Time = ac.Clip->Duration;
                    finishedNonLoop = true;
                }
                else if (ac.Speed < 0.0f && ac.Time <= 0.0f)
                {
                    ac.Time = 0.0f;
                    finishedNonLoop = true;
                }
            }
            // manage runtime blend (simple linear blend-in/out; BlendOut only applies on non-looping clips)
            if (ac.BlendIn > 0.0f && ac.Time < ac.BlendIn)
                ac.RuntimeBlend = std::clamp(ac.Time / ac.BlendIn, 0.0f, 1.0f);
            else if (!ac.Clip->Loop && ac.BlendOut > 0.0f && (ac.Clip->Duration - ac.Time) < ac.BlendOut)
                ac.RuntimeBlend = std::clamp((ac.Clip->Duration - ac.Time) / ac.BlendOut, 0.0f, 1.0f);
            else
                ac.RuntimeBlend = 1.0f;

            // multiply weight by runtime blend
            // Clipes glTF controlam ossos da malha; não devem sobrescrever a
            // posição/escala da entidade com curvas de transform vazias.
            if (ac.Clip->NodeTracks.empty())
            {
                const float prevWeight = ac.Weight;
                ac.Weight = ac.Weight * ac.RuntimeBlend;
                ApplyPoseAtTime(ent, ac.Time, deltaTime);
                ac.Weight = prevWeight; // restore
            }

            if (ac.TransitionBlending)
            {
                ac.TransitionBlendElapsed += std::max(0.0f, deltaTime);
                const float alpha = ac.TransitionBlendDuration > 0.0f
                    ? std::clamp(ac.TransitionBlendElapsed / ac.TransitionBlendDuration, 0.0f, 1.0f)
                    : 1.0f;
                // Curva do cruzamento (ex.: "Frear") aplicada à posição, rotação
                // e escala para o estado novo chegar com suavidade.
                const float blendAlpha = ApplyEasing(alpha, ac.TransitionEasing);
                if (ac.Clip->NodeTracks.empty())
                {
                    Transform& transform = ent.GetTransform();
                    const glm::vec3 targetPosition(transform.Position.X, transform.Position.Y, transform.Position.Z);
                    const glm::vec3 targetScale(transform.Scale.X, transform.Scale.Y, transform.Scale.Z);
                    const glm::vec3 blendedPosition = glm::mix(ac.TransitionSourcePosition, targetPosition, blendAlpha);
                    glm::quat targetRot = transform.Rotation;
                    if (glm::dot(ac.TransitionSourceRotation, targetRot) < 0.0f)
                        targetRot = -targetRot;
                    const glm::quat blendedRotation = glm::slerp(ac.TransitionSourceRotation, targetRot, blendAlpha);
                    const glm::vec3 blendedScale = glm::mix(ac.TransitionSourceScale, targetScale, blendAlpha);
                    transform.Position = Vector3(blendedPosition.x, blendedPosition.y, blendedPosition.z);
                    transform.Rotation = blendedRotation;
                    transform.Scale = Vector3(blendedScale.x, blendedScale.y, blendedScale.z);
                    const glm::vec3 euler = glm::degrees(glm::eulerAngles(transform.Rotation));
                    transform.EulerRotation = Vector3(euler.x, euler.y, euler.z);
                }
                if (alpha >= 1.0f) ac.TransitionBlending = false;
            }
            if (finishedNonLoop)
                ac.Playing = false;
        }
        if (ac.ImportedAsset)
            UpdateImportedSkin(ac, ac.Time, &scene, &ent, deltaTime);
    }
}
