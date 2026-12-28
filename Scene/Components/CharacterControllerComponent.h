#pragma once

#include <string>

// High-level 3D character movement layered over the scene's existing physics
// body. Runtime grounding is transient and is recalculated while the game runs.
struct CharacterControllerComponent
{
    bool Enabled = true;
    bool CameraRelative = true;
    float MoveSpeed = 5.0f;
    float JumpSpeed = 5.0f;
    float AirControl = 0.35f;
    float MaxSlopeDegrees = 50.0f;
    float GroundProbeDistance = 0.18f;
    std::string HorizontalAxis = "Horizontal";
    std::string VerticalAxis = "Vertical";
    std::string JumpAction = "Jump";

    bool Grounded = false;
};
