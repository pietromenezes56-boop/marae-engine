#pragma once

#include "../../Math/Vector3.h"

class Camera
{
public:
    Camera();

    Vector3 Position;
    Vector3 Rotation;

    float MoveSpeed = 0.03f;

    // Par?metros da proje??o usados quando a c?mera representa uma c?mera de
    // cena. A c?mera fly mantém estes valores padr?o.
    float FieldOfView = 60.0f;
    float NearClip = 0.1f;
    float FarClip = 10000.0f;
    bool Orthographic = false;
    float OrthographicSize = 10.0f;
};
