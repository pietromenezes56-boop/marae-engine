#pragma once

#include <vector>
#include <glm/glm.hpp>
#include "../../Renderer/Vertex/Vertex.h"

// Sculpting operates on welded positions while retaining each corner's UVs.
class SculptBrush
{
public:
    enum class Tool { Draw, Inflate, Smooth, Flatten, Pinch, Crease };
    struct Settings
    {
        bool Active = false;
        Tool Mode = Tool::Draw;
        float Radius = 0.35f; // world units
        float Strength = 0.35f;
        float Hardness = 0.25f;
        bool Invert = false;
        bool FrontOnly = true;
        int InitialLevels = 3;
    };

    static SculptBrush& Get();
    Settings& Options() { return m_Settings; }
    bool Begin(const std::vector<Vertex>& vertices);
    bool Stamp(std::vector<Vertex>& vertices, const glm::mat4& model,
               const glm::vec3& worldHit, const glm::vec3& worldNormal,
               float seconds, bool invert);
    void End();
    bool IsStroking() const { return m_Stroking; }

private:
    Settings m_Settings;
    bool m_Stroking = false;
    std::vector<glm::vec3> m_Positions;
    std::vector<glm::vec3> m_Normals;
    std::vector<size_t> m_Corners;
    std::vector<std::vector<size_t>> m_Neighbors;
    std::vector<std::vector<size_t>> m_IncidentFaces;
};
