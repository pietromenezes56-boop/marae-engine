#pragma once

#include "../../Math/Vector3.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/glm.hpp>
#include <glm/mat4x4.hpp>

class Transform
{
public:

    Transform();

    // Local Transform
    Vector3 LocalPosition;

    glm::quat LocalRotation;

    Vector3 LocalScale;

    Vector3 LocalEulerRotation;

    // Compatibilidade (serão removidos no futuro)
    Vector3 Position;

    glm::quat Rotation;

    Vector3 Scale;

    Vector3 EulerRotation;

    // Matrizes (vamos usar depois)
    glm::mat4 LocalMatrix =
        glm::mat4(1.0f);

    glm::mat4 WorldMatrix =
        glm::mat4(1.0f);

    // Update local matrix from Position/Rotation/Scale.
    // Retorna true se a matriz local foi reconstruída (houve mudança nos
    // campos). Quando nada mudou, o trabalho é pulado.
    bool UpdateLocalMatrix();

    // Update world matrix using parent matrix.
    // Retorna true se a matriz de mundo foi reconstruída (matriz local ou
    // matriz do pai mudou). Quando nada mudou, o trabalho é pulado.
    bool UpdateWorldMatrix(const glm::mat4& parentMatrix);

private:
    // Cache da última entrada usada para construir LocalMatrix. Em cenas
    // paradas os transforms não mudam; comparar com este cache evita
    // reconstruir a matriz a cada frame.
    glm::vec3 m_BuiltPosition{ 0.0f };
    glm::quat m_BuiltRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 m_BuiltScale{ 1.0f };

    // Cache da última matriz de pai usada para construir WorldMatrix.
    glm::mat4 m_BuiltParentMatrix{ 1.0f };
    bool m_WorldDirty = true;
};
