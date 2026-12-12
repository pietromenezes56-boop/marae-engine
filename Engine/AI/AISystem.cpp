#include "AISystem.h"
#include "../../Scene/Entity/Entity.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <limits>
#include <unordered_map>
#include <vector>

namespace
{
    enum class Result
    {
        Failure,
        Running,
        Success
    };

    constexpr float kEpsilon = 0.0001f;
    constexpr float kMaxMovementSpeed = 1000.0f;
    constexpr int kMaxBehaviorDepth = 32;
    constexpr int kBehaviorBudget = 512;

    float SafeNonNegative(float value, float fallback = 0.0f)
    {
        return std::isfinite(value) ? std::max(0.0f, value) : fallback;
    }

    float SafeSpeed(float value)
    {
        return std::isfinite(value)
            ? std::clamp(value, 0.0f, kMaxMovementSpeed)
            : 0.0f;
    }

    bool IsFinite(const glm::vec3& value)
    {
        return std::isfinite(value.x) &&
            std::isfinite(value.y) &&
            std::isfinite(value.z);
    }

    glm::vec3 Position(const Entity& entity)
    {
        // A API atual de Entity exp?e GetTransform() não-const.
        // O cast ? usado somente para leitura da posi??o.
        const Transform& transform =
            const_cast<Entity&>(entity).GetTransform();

        return {
            transform.Position.X,
            transform.Position.Y,
            transform.Position.Z
        };
    }

    Entity* Find(Scene& scene, uint64_t id)
    {
        return id != 0 ? scene.FindEntityByID(id) : nullptr;
    }

    bool HasVisibleTarget(const AIComponent& ai)
    {
        return ai.VisibleTargetID != 0;
    }

    Entity* PerceivedTarget(Scene& scene, const AIComponent& ai, bool allowMemory)
    {
        Entity* target = Find(scene, ai.VisibleTargetID);

        if (target && (!target->Active || target->IsEditorOnly()))
            target = nullptr;

        if (!target && allowMemory)
        {
            target = Find(scene, ai.RememberedTargetID);

            if (target && (!target->Active || target->IsEditorOnly()))
                target = nullptr;
        }

        return target;
    }

    void StopHorizontal(Entity& entity)
    {
        entity.Velocity.X = 0.0f;
        entity.Velocity.Z = 0.0f;
    }

    void Steer(Entity& entity,
        const glm::vec3& direction,
        float speed,
        float deltaTime)
    {
        if (entity.IsStatic || !IsFinite(direction))
            return;

        speed = SafeSpeed(speed);
        deltaTime = SafeNonNegative(deltaTime);

        if (speed <= 0.0f)
        {
            StopHorizontal(entity);
            return;
        }

        if (entity.PhysicsEnabled)
        {
            entity.Velocity.X = direction.x * speed;
            entity.Velocity.Z = direction.z * speed;
        }
        else
        {
            Transform& transform = entity.GetTransform();

            transform.Position.X += direction.x * speed * deltaTime;
            transform.Position.Z += direction.z * speed * deltaTime;

            // Mant?m a posi??o local sincronizada com a posi??o usada
            // pelo restante do sistema de transforma??o da Marae.
            transform.LocalPosition = transform.Position;
        }
    }

    bool MoveToward(Entity& entity,
        const glm::vec3& destination,
        float speed,
        float stopDistance,
        float deltaTime)
    {
        const glm::vec3 currentPosition = Position(entity);

        if (!IsFinite(currentPosition) || !IsFinite(destination))
        {
            StopHorizontal(entity);
            return false;
        }

        const glm::vec3 delta = destination - currentPosition;
        const float distance = glm::length(glm::vec2(delta.x, delta.z));

        if (!std::isfinite(distance))
        {
            StopHorizontal(entity);
            return false;
        }

        stopDistance = std::max(0.01f, SafeNonNegative(stopDistance));
        speed = SafeSpeed(speed);

        if (distance <= stopDistance)
        {
            StopHorizontal(entity);
            return true;
        }

        if (distance <= kEpsilon || speed <= 0.0f)
        {
            StopHorizontal(entity);
            return false;
        }

        const glm::vec3 direction(
            delta.x / distance,
            0.0f,
            delta.z / distance
        );

        Steer(entity, direction, speed, deltaTime);
        return false;
    }

    void UpdatePerception(Scene& scene,
        Entity& observer,
        AIComponent& ai,
        float deltaTime)
    {
        ai.VisibleTargetID = 0;

        const float sightRadius = SafeNonNegative(ai.SightRadius);
        const glm::vec3 origin = Position(observer);

        if (ai.SightEnabled &&
            sightRadius > 0.0f &&
            IsFinite(origin))
        {
            const Transform& transform = observer.GetTransform();

            glm::vec3 forward =
                transform.Rotation * glm::vec3(0.0f, 0.0f, 1.0f);

            forward.y = 0.0f;

            const float forwardLength = glm::length(forward);

            if (!IsFinite(forward) ||
                !std::isfinite(forwardLength) ||
                forwardLength < kEpsilon)
            {
                forward = glm::vec3(0.0f, 0.0f, 1.0f);
            }
            else
            {
                forward /= forwardLength;
            }

            const float fov = std::isfinite(ai.FieldOfViewDegrees)
                ? std::clamp(ai.FieldOfViewDegrees, 1.0f, 360.0f)
                : 90.0f;

            const float cosHalfFov =
                std::cos(glm::radians(fov * 0.5f));

            const float radiusSq = sightRadius * sightRadius;
            float closestSq = radiusSq;

            for (Entity& candidate : scene.GetEntities())
            {
                if (candidate.GetID() == observer.GetID() ||
                    !candidate.Active ||
                    candidate.IsEditorOnly() ||
                    candidate.IsFolder ||
                    candidate.IsModel)
                {
                    continue;
                }

                if (!ai.TargetTag.empty() &&
                    ai.TargetTag != "*" &&
                    candidate.Tag != ai.TargetTag)
                {
                    continue;
                }

                const glm::vec3 candidatePosition = Position(candidate);
                if (!IsFinite(candidatePosition))
                    continue;

                const glm::vec3 offset = candidatePosition - origin;
                const glm::vec3 planar(offset.x, 0.0f, offset.z);

                const float distanceSq = glm::dot(planar, planar);

                if (!std::isfinite(distanceSq) ||
                    distanceSq <= kEpsilon * kEpsilon ||
                    distanceSq > closestSq)
                {
                    continue;
                }

                const float inverseDistance = 1.0f / std::sqrt(distanceSq);
                const glm::vec3 direction = planar * inverseDistance;
                const float facing = glm::dot(forward, direction);

                if (facing < cosHalfFov)
                    continue;

                closestSq = distanceSq;
                ai.VisibleTargetID = candidate.GetID();
            }
        }

        if (ai.VisibleTargetID != 0)
        {
            ai.RememberedTargetID = ai.VisibleTargetID;
            ai.RememberedTargetTime =
                SafeNonNegative(ai.TargetMemorySeconds);
        }
        else if (ai.RememberedTargetID != 0)
        {
            if (!std::isfinite(ai.RememberedTargetTime))
                ai.RememberedTargetTime = 0.0f;

            ai.RememberedTargetTime -= deltaTime;

            Entity* remembered = Find(scene, ai.RememberedTargetID);

            if (ai.RememberedTargetTime <= 0.0f ||
                !remembered ||
                !remembered->Active ||
                remembered->IsEditorOnly())
            {
                ai.RememberedTargetID = 0;
                ai.RememberedTargetTime = 0.0f;
            }
        }
    }

    struct BehaviorTreeIndex
    {
        std::unordered_map<int, const AIComponent::BehaviorNode*> nodes;
        std::unordered_map<int, std::vector<const AIComponent::BehaviorNode*>> children;

        explicit BehaviorTreeIndex(const AIComponent& ai)
        {
            nodes.reserve(ai.Nodes.size());
            children.reserve(ai.Nodes.size());

            for (const auto& node : ai.Nodes)
            {
                // IDs duplicados tornam a árvore ambígua. O primeiro nó
                // mantém a identidade; refer?ncias posteriores não o sobrescrevem.
                nodes.emplace(node.Id, &node);

                if (node.Id != node.ParentId)
                    children[node.ParentId].push_back(&node);
            }
        }

        const AIComponent::BehaviorNode* FindNode(int id) const
        {
            const auto it = nodes.find(id);
            return it != nodes.end() ? it->second : nullptr;
        }

        const std::vector<const AIComponent::BehaviorNode*>&
            ChildrenOf(int parentId) const
        {
            static const std::vector<const AIComponent::BehaviorNode*> empty;

            const auto it = children.find(parentId);
            return it != children.end() ? it->second : empty;
        }
    };

    Result EvaluateNode(Scene& scene,
        Entity& entity,
        AIComponent& ai,
        const BehaviorTreeIndex& tree,
        int nodeId,
        float deltaTime,
        int depth,
        int& budget,
        std::vector<int>& recursionStack)
    {
        if (depth > kMaxBehaviorDepth ||
            budget <= 0 ||
            std::find(recursionStack.begin(), recursionStack.end(), nodeId)
            != recursionStack.end())
        {
            return Result::Failure;
        }

        --budget;

        const AIComponent::BehaviorNode* node = tree.FindNode(nodeId);
        if (!node)
            return Result::Failure;

        recursionStack.push_back(nodeId);

        const auto& children = tree.ChildrenOf(nodeId);
        Result result = Result::Failure;

        switch (node->Type)
        {
        case AIComponent::NodeType::Root:
            result = children.empty()
                ? Result::Failure
                : EvaluateNode(scene, entity, ai, tree,
                    children.front()->Id, deltaTime,
                    depth + 1, budget, recursionStack);
            break;

        case AIComponent::NodeType::Sequence:
            result = Result::Success;

            for (const auto* child : children)
            {
                result = EvaluateNode(scene, entity, ai, tree,
                    child->Id, deltaTime,
                    depth + 1, budget, recursionStack);

                if (result != Result::Success)
                    break;
            }
            break;

        case AIComponent::NodeType::Selector:
            result = Result::Failure;

            for (const auto* child : children)
            {
                result = EvaluateNode(scene, entity, ai, tree,
                    child->Id, deltaTime,
                    depth + 1, budget, recursionStack);

                if (result != Result::Failure)
                    break;
            }
            break;

        case AIComponent::NodeType::Inverter:
            if (children.empty())
            {
                result = Result::Failure;
            }
            else
            {
                result = EvaluateNode(scene, entity, ai, tree,
                    children.front()->Id, deltaTime,
                    depth + 1, budget, recursionStack);

                if (result == Result::Success)
                    result = Result::Failure;
                else if (result == Result::Failure)
                    result = Result::Success;
            }
            break;

        case AIComponent::NodeType::HasVisibleTarget:
            result = HasVisibleTarget(ai)
                ? Result::Success
                : Result::Failure;
            break;

        case AIComponent::NodeType::TargetWithinRange:
        {
            Entity* target = PerceivedTarget(scene, ai, false);

            if (!target)
            {
                result = Result::Failure;
                break;
            }

            const glm::vec3 targetPosition = Position(*target);
            const glm::vec3 ownerPosition = Position(entity);

            const float range = SafeNonNegative(node->Range);
            const float distance = IsFinite(targetPosition) &&
                IsFinite(ownerPosition)
                ? glm::distance(targetPosition, ownerPosition)
                : std::numeric_limits<float>::infinity();

            result = std::isfinite(distance) && distance <= range
                ? Result::Success
                : Result::Failure;
            break;
        }

        case AIComponent::NodeType::ChaseTarget:
        {
            Entity* target = PerceivedTarget(scene, ai, true);

            if (!target)
            {
                result = Result::Failure;
                break;
            }

            result = MoveToward(entity, Position(*target),
                node->Speed, node->Range, deltaTime)
                ? Result::Success
                : Result::Running;
            break;
        }

        case AIComponent::NodeType::FleeTarget:
        {
            Entity* target = PerceivedTarget(scene, ai, true);

            if (!target)
            {
                result = Result::Failure;
                break;
            }

            glm::vec3 away = Position(entity) - Position(*target);
            away.y = 0.0f;

            const float distance = glm::length(away);
            const float desiredDistance = SafeNonNegative(node->Range);
            const float speed = SafeSpeed(node->Speed);

            if (!IsFinite(away) || !std::isfinite(distance))
            {
                StopHorizontal(entity);
                result = Result::Failure;
            }
            else if (distance >= desiredDistance)
            {
                StopHorizontal(entity);
                result = Result::Success;
            }
            else if (distance < kEpsilon || speed <= 0.0f)
            {
                StopHorizontal(entity);
                result = Result::Running;
            }
            else
            {
                Steer(entity, away / distance, speed, deltaTime);
                result = Result::Running;
            }
            break;
        }

        case AIComponent::NodeType::Wait:
        {
            float& elapsed = ai.RuntimeWaitElapsed[node->Id];

            if (!std::isfinite(elapsed) || elapsed < 0.0f)
                elapsed = 0.0f;

            elapsed += deltaTime;

            const float duration = SafeNonNegative(node->Duration);

            if (elapsed >= duration)
            {
                ai.RuntimeWaitElapsed.erase(node->Id);
                result = Result::Success;
            }
            else
            {
                result = Result::Running;
            }
            break;
        }

        case AIComponent::NodeType::Stop:
            StopHorizontal(entity);
            result = Result::Success;
            break;

        default:
            result = Result::Failure;
            break;
        }

        recursionStack.pop_back();
        return result;
    }

    bool TransitionMatches(const AIComponent::Transition& transition,
        const AIComponent& ai,
        Scene& scene,
        Entity& owner)
    {
        const bool allowMemory =
            transition.Condition == AIComponent::TransitionCondition::TargetLost ||
            transition.Condition == AIComponent::TransitionCondition::TargetOutsideRange;

        Entity* target = PerceivedTarget(scene, ai, allowMemory);

        switch (transition.Condition)
        {
        case AIComponent::TransitionCondition::TargetVisible:
            return ai.VisibleTargetID != 0 && target != nullptr;

        case AIComponent::TransitionCondition::TargetLost:
            return ai.VisibleTargetID == 0 && target == nullptr;

        case AIComponent::TransitionCondition::TargetWithinRange:
            if (!ai.VisibleTargetID || !target)
                return false;

            return glm::distance(Position(*target), Position(owner)) <=
                SafeNonNegative(transition.Range);

        case AIComponent::TransitionCondition::TargetOutsideRange:
            if (!target)
                return false;

            return glm::distance(Position(*target), Position(owner)) >=
                SafeNonNegative(transition.Range);

        default:
            return false;
        }
    }

    void RunStateTask(Scene& scene,
        Entity& owner,
        AIComponent& ai,
        const AIComponent::State& state,
        float deltaTime)
    {
        Entity* target = PerceivedTarget(scene, ai, true);

        if (state.Action == AIComponent::Task::Idle ||
            state.Action == AIComponent::Task::Wait)
        {
            StopHorizontal(owner);
            return;
        }

        if (!target)
        {
            StopHorizontal(owner);
            return;
        }

        if (state.Action == AIComponent::Task::ChaseTarget)
        {
            MoveToward(owner, Position(*target),
                state.Speed, state.Range, deltaTime);
        }
        else if (state.Action == AIComponent::Task::FleeTarget)
        {
            glm::vec3 away = Position(owner) - Position(*target);
            away.y = 0.0f;

            const float distance = glm::length(away);
            const float desiredDistance = SafeNonNegative(state.Range);
            const float speed = SafeSpeed(state.Speed);

            if (!IsFinite(away) ||
                !std::isfinite(distance) ||
                distance >= desiredDistance ||
                distance < kEpsilon ||
                speed <= 0.0f)
            {
                StopHorizontal(owner);
            }
            else
            {
                Steer(owner, away / distance, speed, deltaTime);
            }
        }
        else
        {
            StopHorizontal(owner);
        }
    }
}

void AISystem::Update(Scene& scene, float deltaTime)
{
    const float dt = std::clamp(
        std::isfinite(deltaTime) ? deltaTime : 0.0f,
        0.0f,
        0.1f
    );

    for (Entity& entity : scene.GetEntities())
    {
        if (!entity.Active ||
            entity.IsEditorOnly() ||
            !entity.HasAI())
        {
            continue;
        }

        AIComponent& ai = entity.GetAIComponent();

        if (!ai.Enabled)
            continue;

        UpdatePerception(scene, entity, ai, dt);

        if (ai.CurrentMode == AIComponent::Mode::BehaviorTree)
        {
            const BehaviorTreeIndex tree(ai);
            int budget = kBehaviorBudget;

            std::vector<int> recursionStack;
            recursionStack.reserve(kMaxBehaviorDepth + 1);

            EvaluateNode(scene, entity, ai, tree,
                ai.RootNodeId, dt, 0, budget, recursionStack);
        }
        else if (ai.CurrentMode == AIComponent::Mode::StateMachine)
        {
            const auto stateExists = [&ai](const std::string& name)
                {
                    return std::any_of(
                        ai.States.begin(),
                        ai.States.end(),
                        [&name](const AIComponent::State& state)
                        {
                            return state.Name == name;
                        }
                    );
                };

            if (!ai.RuntimeStarted || !stateExists(ai.CurrentState))
            {
                ai.CurrentState = ai.InitialState;
                ai.RuntimeStarted = true;
            }

            if (!stateExists(ai.CurrentState))
            {
                StopHorizontal(entity);
                continue;
            }

            for (const auto& transition : ai.Transitions)
            {
                if (transition.From != ai.CurrentState ||
                    !stateExists(transition.To))
                {
                    continue;
                }

                if (TransitionMatches(transition, ai, scene, entity))
                {
                    ai.CurrentState = transition.To;
                    break;
                }
            }

            const auto state = std::find_if(
                ai.States.begin(),
                ai.States.end(),
                [&ai](const AIComponent::State& value)
                {
                    return value.Name == ai.CurrentState;
                }
            );

            if (state != ai.States.end())
                RunStateTask(scene, entity, ai, *state, dt);
            else
                StopHorizontal(entity);
        }
        else
        {
            StopHorizontal(entity);
        }
    }
}

int AISystem::RunRegressionTests()
{
    int failures = 0;

    const auto check = [&failures](bool passed, const char* name)
        {
            std::cout << (passed ? "[AITest] PASS: " : "[AITest] FAIL: ")
                << name << '\n';

            if (!passed)
                ++failures;
        };

    Scene scene;

    const uint64_t observerId = scene.CreateEntity().GetID();
    Entity* observer = scene.FindEntityByID(observerId);

    if (!observer)
    {
        std::cout << "[AITest] FAIL: não foi possível criar a entidade observadora\n";
        return 1;
    }

    observer->SetName("AI Observer");
    observer->SetEditorOnly(false);
    observer->Tag = "Enemy";
    observer->PhysicsEnabled = true;
    observer->AddAI();

    const uint64_t targetId = scene.CreateEntity().GetID();

    // CreateEntity pode realocar o armazenamento interno da Scene.
    // Por isso, os ponteiros são recuperados depois da cria??o.
    observer = scene.FindEntityByID(observerId);
    Entity* target = scene.FindEntityByID(targetId);

    if (!observer || !target)
    {
        std::cout << "[AITest] FAIL: não foi possível recuperar entidades de teste\n";
        return 1;
    }

    AIComponent& ai = observer->GetAIComponent();

    ai.TargetTag = "Player";
    ai.SightRadius = 10.0f;
    ai.FieldOfViewDegrees = 90.0f;
    ai.TargetMemorySeconds = 2.0f;

    target->SetName("Target");
    target->SetEditorOnly(false);
    target->Tag = "Player";
    target->GetTransform().Position = Vector3(0.0f, 0.0f, 5.0f);

    AISystem::Update(scene, 1.0f / 60.0f);

    check(ai.VisibleTargetID == targetId,
        "visão identifica alvo compat?vel no cone e alcance");

    target->GetTransform().Position = Vector3(5.0f, 0.0f, 0.0f);

    AISystem::Update(scene, 1.0f / 60.0f);

    check(ai.VisibleTargetID == 0 &&
        ai.RememberedTargetID == targetId,
        "alvo fora do campo de visão permanece temporariamente na mem?ria");

    for (int i = 0; i < 40; ++i)
        AISystem::Update(scene, 0.1f);

    check(ai.RememberedTargetID == 0,
        "memória sensorial expira e limpa alvo perdido");

    target->GetTransform().Position = Vector3(0.0f, 0.0f, 5.0f);

    ai.Nodes =
    {
        { 1, 0, AIComponent::NodeType::Root },
        { 2, 1, AIComponent::NodeType::Sequence },
        { 3, 2, AIComponent::NodeType::HasVisibleTarget },
        { 4, 2, AIComponent::NodeType::ChaseTarget, 1.0f, 1.0f, 2.5f }
    };

    ai.RootNodeId = 1;
    ai.CurrentMode = AIComponent::Mode::BehaviorTree;
    observer->Velocity = Vector3(0.0f, 0.0f, 0.0f);

    AISystem::Update(scene, 1.0f / 60.0f);

    check(observer->Velocity.Z > 0.0f &&
        std::abs(observer->Velocity.X) < 0.001f,
        "árvore sequence executa condi??o e direciona a??o de chase");

    // Velocidade negativa não deve inverter a dire??o do movimento.
    ai.Nodes =
    {
        { 10, 0, AIComponent::NodeType::Root },
        { 11, 10, AIComponent::NodeType::FleeTarget, -5.0f, 1.0f, 10.0f }
    };

    observer->Velocity = Vector3(0.0f, 0.0f, 0.0f);

    AISystem::Update(scene, 1.0f / 60.0f);

    check(std::abs(observer->Velocity.Z) < 0.001f,
        "velocidade negativa de fuga é neutralizada com segurança");

    ai.CurrentMode = AIComponent::Mode::StateMachine;
    ai.States =
    {
        { "Idle", AIComponent::Task::Idle },
        { "Chase", AIComponent::Task::ChaseTarget, 4.0f, 0.5f }
    };

    ai.InitialState = "Idle";
    ai.CurrentState = "Idle";
    ai.RuntimeStarted = true;

    ai.Transitions =
    {
        { "Idle", "Chase",
          AIComponent::TransitionCondition::TargetVisible, 0.5f }
    };

    observer->Velocity = Vector3(0.0f, 0.0f, 0.0f);

    AISystem::Update(scene, 1.0f / 60.0f);

    check(ai.CurrentState == "Chase" &&
        observer->Velocity.Z > 0.0f,
        "FSM muda de estado pela condi??o perceptiva e executa a tarefa");

    observer->SetEditorOnly(true);

    const uint64_t oldVisible = ai.VisibleTargetID;
    target->GetTransform().Position = Vector3(0.0f, 0.0f, -5.0f);

    AISystem::Update(scene, 1.0f / 60.0f);

    check(ai.VisibleTargetID == oldVisible,
        "entidades exclusivas do editor não atualizam IA no runtime");

    std::cout << "[AITest] "
        << (failures == 0 ? "SUITE PASSOU" : "SUITE FALHOU")
        << " (" << failures << " falha(s))\n";

    return failures;
}
