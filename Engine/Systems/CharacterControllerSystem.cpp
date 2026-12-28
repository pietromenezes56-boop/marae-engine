#include "CharacterControllerSystem.h"

#include <glad/glad.h>
#include "../../Engine/Input/InputMap.h"
#include "../../Engine/Physics/PhysicsWorld.h"
#include "../../Scene/Components/CharacterControllerComponent.h"
#include "../../Scene/Entity/Entity.h"
#include "../../Scene/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>

void CharacterControllerSystem::Update(Scene& scene, float deltaTime)
{
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f) return;
    const float dt = std::clamp(deltaTime, 0.0f, 0.1f);
    auto& input = MaraeInput::InputMap::Instance();

    glm::vec3 cameraForward(0.0f, 0.0f, -1.0f);
    for (Entity& candidate : scene.GetEntities())
    {
        if (!candidate.Active || !candidate.HasCamera() ||
            !candidate.GetCameraComponent().Enabled) continue;
        cameraForward = candidate.GetTransform().Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
        cameraForward.y = 0.0f;
        if (glm::dot(cameraForward, cameraForward) > 1e-6f)
            cameraForward = glm::normalize(cameraForward);
        else cameraForward = glm::vec3(0.0f, 0.0f, -1.0f);
        break;
    }
    const glm::vec3 cameraRight = glm::normalize(glm::cross(cameraForward, glm::vec3(0.0f, 1.0f, 0.0f)));

    for (Entity& entity : scene.GetEntities())
    {
        if (entity.IsEditorOnly() || !entity.Active || !entity.HasCharacterController()) continue;
        auto& controller = entity.GetCharacterController();
        if (!controller.Enabled || !entity.PhysicsEnabled || !entity.ColliderEnabled ||
            entity.IsStatic || entity.IsTrigger)
        {
            controller.Grounded = false;
            continue;
        }

        Transform& transform = entity.GetTransform();
        const glm::vec3 position(transform.WorldMatrix[3]);
        const float halfHeight = std::max(0.1f, std::abs(transform.Scale.Y));
        const float probeDistance = std::clamp(controller.GroundProbeDistance, 0.01f, 2.0f);
        PhysicsWorld::RaycastHit groundHit;
        const bool hasGround = PhysicsWorld::Raycast(
            scene,
            Vector3(position.x, position.y, position.z),
            Vector3(0.0f, -1.0f, 0.0f),
            halfHeight + probeDistance,
            entity.PhysicsCollisionMask,
            false,
            groundHit,
            entity.GetID(),
            entity.PhysicsLayer);
        const float slopeCosine = std::cos(glm::radians(
            std::clamp(controller.MaxSlopeDegrees, 0.0f, 89.0f)));
        controller.Grounded = hasGround && groundHit.Normal.Y >= slopeCosine &&
            groundHit.Distance <= halfHeight + probeDistance;

        float horizontal = std::clamp(input.GetAxis(controller.HorizontalAxis, true), -1.0f, 1.0f);
        float vertical = std::clamp(input.GetAxis(controller.VerticalAxis, true), -1.0f, 1.0f);
        glm::vec3 forward = controller.CameraRelative ? cameraForward : glm::vec3(0.0f, 0.0f, -1.0f);
        glm::vec3 right = controller.CameraRelative ? cameraRight : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 direction = right * horizontal + forward * vertical;
        if (glm::dot(direction, direction) > 1.0f)
            direction = glm::normalize(direction);

        const float speed = std::clamp(controller.MoveSpeed, 0.0f, 100.0f);
        const glm::vec3 targetVelocity = direction * speed;
        const float control = controller.Grounded ? 1.0f :
            std::clamp(std::clamp(controller.AirControl, 0.0f, 1.0f) * dt * 10.0f, 0.0f, 1.0f);
        entity.Velocity.X += (targetVelocity.x - entity.Velocity.X) * control;
        entity.Velocity.Z += (targetVelocity.z - entity.Velocity.Z) * control;
        if (controller.Grounded && entity.Velocity.Y < 0.0f)
            entity.Velocity.Y = 0.0f;

        if (controller.Grounded && input.GetActionDown(controller.JumpAction))
        {
            entity.Velocity.Y = std::clamp(controller.JumpSpeed, 0.0f, 100.0f);
            controller.Grounded = false;
        }
    }
}
