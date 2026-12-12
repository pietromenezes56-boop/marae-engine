#include "Transform.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/quaternion.hpp>

Transform::Transform()
{
    LocalPosition =
        Vector3(0.0f, 0.0f, 0.0f);

    LocalRotation =
        glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

    LocalScale =
        Vector3(1.0f, 1.0f, 1.0f);

    LocalEulerRotation =
        Vector3(0.0f, 0.0f, 0.0f);

    // Compatibilidade
    Position = LocalPosition;
    Rotation = LocalRotation;
    Scale = LocalScale;
    EulerRotation = LocalEulerRotation;
}

bool Transform::UpdateLocalMatrix()
{
    // Os campos de compatibilidade são usados pelo Inspector, gizmos e f?sica.
    // Mantemos os campos Local* sincronizados antes de montar a matriz.
    LocalPosition = Position;
    LocalRotation = Rotation;
    LocalScale = Scale;
    LocalEulerRotation = EulerRotation;

    // Em cenas paradas nada muda; comparamos com a última entrada usada e
    // evitamos reconstruir a matriz (translacao * rotacao * escala).
    const bool changed =
        Position.X != m_BuiltPosition.x ||
        Position.Y != m_BuiltPosition.y ||
        Position.Z != m_BuiltPosition.z ||
        Rotation != m_BuiltRotation ||
        Scale.X != m_BuiltScale.x ||
        Scale.Y != m_BuiltScale.y ||
        Scale.Z != m_BuiltScale.z;

    if (!changed)
        return false;

    glm::mat4 translation =
        glm::translate(
            glm::mat4(1.0f),
            glm::vec3(
                LocalPosition.X,
                LocalPosition.Y,
                LocalPosition.Z
            )
        );

    glm::mat4 rotation =
        glm::toMat4(
            LocalRotation
        );

    glm::mat4 scale =
        glm::scale(
            glm::mat4(1.0f),
            glm::vec3(
                LocalScale.X,
                LocalScale.Y,
                LocalScale.Z
            )
        );

    LocalMatrix =
        translation *
        rotation *
        scale;

    m_BuiltPosition = glm::vec3(Position.X, Position.Y, Position.Z);
    m_BuiltRotation = Rotation;
    m_BuiltScale = glm::vec3(Scale.X, Scale.Y, Scale.Z);
    m_WorldDirty = true;
    return true;
}

bool Transform::UpdateWorldMatrix(
    const glm::mat4& parentMatrix
)
{
    // Só recalcula quando a matriz local ou a matriz do pai mudou.
    if (!m_WorldDirty && parentMatrix == m_BuiltParentMatrix)
        return false;

    WorldMatrix =
        parentMatrix *
        LocalMatrix;

    m_BuiltParentMatrix = parentMatrix;
    m_WorldDirty = false;
    return true;
}
