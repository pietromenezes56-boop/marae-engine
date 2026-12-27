#include "SculptBrush.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace
{
    struct PointKey
    {
        int64_t X, Y, Z;
        bool operator==(const PointKey& b) const
        { return X == b.X && Y == b.Y && Z == b.Z; }
    };
    struct PointHash
    {
        size_t operator()(const PointKey& p) const
        {
            return static_cast<size_t>(p.X) * 73856093u ^
                   static_cast<size_t>(p.Y) * 19349663u ^
                   static_cast<size_t>(p.Z) * 83492791u;
        }
    };
    glm::vec3 SafeNormal(glm::vec3 v, glm::vec3 fallback)
    {
        const float length = glm::length(v);
        return length > 0.000001f ? v / length : fallback;
    }
}

SculptBrush& SculptBrush::Get()
{
    static SculptBrush brush;
    return brush;
}

bool SculptBrush::Begin(const std::vector<Vertex>& vertices)
{
    End();
    if (vertices.empty() || vertices.size() % 3 != 0 || vertices.size() > 250000)
        return false;
    std::unordered_map<PointKey, size_t, PointHash> lookup;
    m_Corners.reserve(vertices.size());
    for (const Vertex& v : vertices)
    {
        constexpr double scale = 100000.0;
        PointKey key{ std::llround(v.X * scale), std::llround(v.Y * scale), std::llround(v.Z * scale) };
        auto result = lookup.emplace(key, m_Positions.size());
        if (result.second)
            m_Positions.emplace_back(v.X, v.Y, v.Z);
        m_Corners.push_back(result.first->second);
    }
    m_Normals.resize(m_Positions.size(), glm::vec3(0.0f));
    m_Neighbors.resize(m_Positions.size());
    m_IncidentFaces.resize(m_Positions.size());
    for (size_t i = 0; i < m_Corners.size(); i += 3)
    {
        size_t a = m_Corners[i], b = m_Corners[i + 1], c = m_Corners[i + 2];
        const glm::vec3 normal = glm::cross(m_Positions[b] - m_Positions[a], m_Positions[c] - m_Positions[a]);
        for (size_t index : { a, b, c }) m_Normals[index] += normal;
        for (size_t index : { a, b, c }) m_IncidentFaces[index].push_back(i / 3);
        m_Neighbors[a].insert(m_Neighbors[a].end(), { b, c });
        m_Neighbors[b].insert(m_Neighbors[b].end(), { a, c });
        m_Neighbors[c].insert(m_Neighbors[c].end(), { a, b });
    }
    for (auto& neighbors : m_Neighbors)
    {
        std::sort(neighbors.begin(), neighbors.end());
        neighbors.erase(std::unique(neighbors.begin(), neighbors.end()), neighbors.end());
    }
    for (auto& normal : m_Normals)
        normal = SafeNormal(normal, glm::vec3(0, 1, 0));
    m_Stroking = true;
    return true;
}

bool SculptBrush::Stamp(std::vector<Vertex>& vertices, const glm::mat4& model,
                        const glm::vec3& worldHit, const glm::vec3& worldNormal,
                        float seconds, bool invert)
{
    if (!m_Stroking || vertices.size() != m_Corners.size() ||
        std::abs(glm::determinant(glm::mat3(model))) < 0.000001f)
        return false;
    const float radius = std::max(0.001f, m_Settings.Radius);
    const float amount = std::clamp(m_Settings.Strength, 0.0f, 2.0f) *
                         std::clamp(seconds, 0.0f, 0.05f);
    if (amount <= 0.0f) return false;
    const glm::mat4 inverse = glm::inverse(model);
    const glm::mat3 normalMatrix = glm::transpose(glm::mat3(inverse));
    const glm::vec3 hitNormal = SafeNormal(worldNormal, glm::vec3(0, 1, 0));
    const float sign = (m_Settings.Invert != invert) ? -1.0f : 1.0f;
    std::vector<glm::vec3> next = m_Positions;
    bool changed = false;
    for (size_t i = 0; i < m_Positions.size(); ++i)
    {
        const glm::vec3 world = glm::vec3(model * glm::vec4(m_Positions[i], 1.0f));
        const glm::vec3 normal = SafeNormal(normalMatrix * m_Normals[i], hitNormal);
        if (m_Settings.FrontOnly && glm::dot(normal, hitNormal) <= 0.05f) continue;
        const glm::vec3 offset = world - worldHit;
        const float distance = glm::length(offset);
        if (distance >= radius) continue;
        const float t = distance / radius;
        const float edge = std::clamp(m_Settings.Hardness, 0.0f, 0.99f);
        float falloff = std::clamp((1.0f - t) / (1.0f - edge), 0.0f, 1.0f);
        falloff = falloff * falloff * (3.0f - 2.0f * falloff);
        glm::vec3 delta(0.0f);
        switch (m_Settings.Mode)
        {
        case Tool::Draw: delta = hitNormal * (radius * amount * sign); break;
        case Tool::Inflate: delta = normal * (radius * amount * sign); break;
        case Tool::Flatten:
            delta = -hitNormal * glm::dot(offset, hitNormal) * std::min(1.0f, amount * 5.0f);
            break;
        case Tool::Smooth:
            if (!m_Neighbors[i].empty())
            {
                glm::vec3 average(0.0f);
                for (size_t neighbor : m_Neighbors[i]) average += m_Positions[neighbor];
                average /= static_cast<float>(m_Neighbors[i].size());
                delta = glm::mat3(model) * (average - m_Positions[i]) * std::min(1.0f, amount * 5.0f);
            }
            break;
        case Tool::Pinch:
        case Tool::Crease:
            delta = -(offset - hitNormal * glm::dot(offset, hitNormal)) * (amount * sign);
            if (m_Settings.Mode == Tool::Crease)
                delta -= hitNormal * (radius * amount * sign * 0.5f);
            break;
        }
        next[i] += glm::mat3(inverse) * (delta * falloff);
        changed = changed || glm::dot(delta, delta) > 1e-14f;
    }
    if (!changed) return false;
    m_Positions.swap(next);
    std::fill(m_Normals.begin(), m_Normals.end(), glm::vec3(0.0f));
    std::vector<glm::vec3> faceNormals(m_Corners.size() / 3);
    for (size_t i = 0; i < m_Corners.size(); i += 3)
    {
        const size_t a = m_Corners[i], b = m_Corners[i + 1], c = m_Corners[i + 2];
        const glm::vec3 n = glm::cross(m_Positions[b] - m_Positions[a], m_Positions[c] - m_Positions[a]);
        faceNormals[i / 3] = SafeNormal(n, glm::vec3(0, 1, 0));
        for (size_t index : { a, b, c }) m_Normals[index] += n;
    }
    for (auto& normal : m_Normals) normal = SafeNormal(normal, hitNormal);
    for (size_t i = 0; i < vertices.size(); ++i)
    {
        const size_t index = m_Corners[i];
        const glm::vec3 p = m_Positions[index];
        const glm::vec3 face = faceNormals[i / 3];
        // Average only adjacent faces within the same smoothing angle.
        // This keeps cube edges sharp while smoothing curved surfaces.
        glm::vec3 sum(0.0f);
        for (size_t adjacent : m_IncidentFaces[index])
            if (glm::dot(faceNormals[adjacent], face) > 0.7f)
                sum += faceNormals[adjacent];
        const glm::vec3 n = SafeNormal(sum, face);
        vertices[i].X = p.x; vertices[i].Y = p.y; vertices[i].Z = p.z;
        vertices[i].NX = n.x; vertices[i].NY = n.y; vertices[i].NZ = n.z;
    }
    return true;
}

void SculptBrush::End()
{
    m_Stroking = false;
    m_Positions.clear();
    m_Normals.clear();
    m_Corners.clear();
    m_Neighbors.clear();
    m_IncidentFaces.clear();
}
