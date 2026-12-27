#include "Mesh.h"
#include <cstddef>
#include <glad/glad.h>
#include <atomic>
#include <iostream>
#include <algorithm>
#include <array>
#include <unordered_map>
#include "../../Core/Diagnostics/PerformanceMonitor.h"
#include "../../Core/Diagnostics/GpuMemoryTracker.h"
#include <chrono>
#include <cmath>
#include <meshoptimizer.h>

static std::atomic<int> s_VAOCount{ 0 };
static std::atomic<int> s_VBOCount{ 0 };

namespace
{
    struct QuantizedPoint
    {
        int x = 0;
        int y = 0;
        int z = 0;

        bool operator==(const QuantizedPoint& other) const
        {
            return x == other.x && y == other.y && z == other.z;
        }
    };

    struct FaceKey
    {
        std::array<QuantizedPoint, 3> points{};

        bool operator==(const FaceKey& other) const
        {
            return points == other.points;
        }
    };

    struct FaceKeyHash
    {
        std::size_t operator()(const FaceKey& key) const
        {
            std::size_t hash = 0;
            for (const QuantizedPoint& point : key.points)
            {
                hash ^= static_cast<std::size_t>(point.x) * 73856093u;
                hash ^= static_cast<std::size_t>(point.y) * 19349663u;
                hash ^= static_cast<std::size_t>(point.z) * 83492791u;
                hash = (hash << 5u) | (hash >> (sizeof(std::size_t) * 8u - 5u));
            }
            return hash;
        }
    };

    QuantizedPoint Quantize(const Vertex& vertex)
    {
        constexpr float scale = 100000.0f;
        return {
            static_cast<int>(std::lround(vertex.X * scale)),
            static_cast<int>(std::lround(vertex.Y * scale)),
            static_cast<int>(std::lround(vertex.Z * scale))
        };
    }

    FaceKey MakeFaceKey(const Vertex& a, const Vertex& b, const Vertex& c)
    {
        FaceKey key{ { Quantize(a), Quantize(b), Quantize(c) } };
        std::sort(key.points.begin(), key.points.end(), [](const QuantizedPoint& left,
                                                            const QuantizedPoint& right)
        {
            if (left.x != right.x) return left.x < right.x;
            if (left.y != right.y) return left.y < right.y;
            return left.z < right.z;
        });
        return key;
    }

    glm::vec3 FaceNormal(const Vertex& a, const Vertex& b, const Vertex& c)
    {
        return glm::cross(
            glm::vec3(b.X - a.X, b.Y - a.Y, b.Z - a.Z),
            glm::vec3(c.X - a.X, c.Y - a.Y, c.Z - a.Z));
    }

    bool IsOppositeFace(const Vertex& a, const Vertex& b, const Vertex& c,
                        const Vertex& x, const Vertex& y, const Vertex& z)
    {
        const glm::vec3 first = FaceNormal(a, b, c);
        const glm::vec3 second = FaceNormal(x, y, z);
        const float firstLength = glm::length(first);
        const float secondLength = glm::length(second);
        return firstLength > 0.000001f && secondLength > 0.000001f &&
            glm::dot(first / firstLength, second / secondLength) < -0.999f;
    }

    std::vector<Vertex> RemoveInternalDuplicateFaces(const std::vector<Vertex>& vertices)
    {
        const size_t triangleCount = vertices.size() / 3;
        std::vector<bool> removed(triangleCount, false);
        std::unordered_map<FaceKey, std::vector<size_t>, FaceKeyHash> faces;

        for (size_t triangle = 0; triangle < triangleCount; ++triangle)
        {
            const size_t base = triangle * 3;
            const FaceKey key = MakeFaceKey(vertices[base], vertices[base + 1], vertices[base + 2]);
            auto& matches = faces[key];
            for (const size_t previous : matches)
            {
                const size_t previousBase = previous * 3;
                if (IsOppositeFace(vertices[previousBase], vertices[previousBase + 1], vertices[previousBase + 2],
                                   vertices[base], vertices[base + 1], vertices[base + 2]))
                {
                    removed[previous] = true;
                    removed[triangle] = true;
                    break;
                }
            }
            matches.push_back(triangle);
        }

        std::vector<Vertex> cleaned;
        cleaned.reserve(vertices.size());
        for (size_t triangle = 0; triangle < triangleCount; ++triangle)
        {
            if (removed[triangle])
                continue;
            const size_t base = triangle * 3;
            cleaned.push_back(vertices[base]);
            cleaned.push_back(vertices[base + 1]);
            cleaned.push_back(vertices[base + 2]);
        }
        if (vertices.size() % 3 != 0)
            cleaned.insert(cleaned.end(), vertices.end() - (vertices.size() % 3), vertices.end());
        return cleaned;
    }
}

Mesh::Mesh()
    : m_VAO(0),
    m_VBO(0),
    m_VertexCount(0),
    m_PrimitiveType(GL_TRIANGLES)
{
}

// Copy operations are deleted in the header to avoid shallow copying GPU handles.

// Note: move operations removed to match header (Mesh is non-copyable in this build)
Mesh::Mesh(Mesh&& other) noexcept
    : m_VAO(other.m_VAO),
      m_VBO(other.m_VBO),
      m_VertexCount(other.m_VertexCount),
      m_UploadedVertexCount(other.m_UploadedVertexCount),
      m_InstanceVBO(other.m_InstanceVBO),
      m_InstanceBufferCapacity(other.m_InstanceBufferCapacity),
      m_PrimitiveType(other.m_PrimitiveType),
      m_Vertices(std::move(other.m_Vertices)),
      m_CpuGeometryReleased(other.m_CpuGeometryReleased),
      m_BoundingRadius(other.m_BoundingRadius),
      m_BoundingCenter(other.m_BoundingCenter),
      m_BoundingHalfExtents(other.m_BoundingHalfExtents),
      m_Revision(other.m_Revision),
      m_LodLevels(std::move(other.m_LodLevels)),
      m_RegisteredGpuBytes(other.m_RegisteredGpuBytes)
{
    // Transfer ownership of GPU handles; the counters remain unchanged because
    // the actual GPU resources are not created or destroyed by a move.
    other.m_VAO = 0;
    other.m_VBO = 0;
    other.m_VertexCount = 0;
    other.m_UploadedVertexCount = 0;
    other.m_InstanceVBO = 0;
    other.m_InstanceBufferCapacity = 0;
    other.m_PrimitiveType = 0;
    other.m_BoundingRadius = 0.0f;
    other.m_BoundingCenter = glm::vec3(0.0f);
    other.m_BoundingHalfExtents = glm::vec3(0.5f);
    other.m_Revision = 0;
    other.m_LodLevels.clear();
    other.m_RegisteredGpuBytes = 0;
    other.m_CpuGeometryReleased = false;
}

Mesh& Mesh::operator=(Mesh&& other) noexcept
{
    if (this != &other)
    {
        // Destroy current resources (if any) before taking ownership of other's.
        if (m_VBO != 0)
        {
            glDeleteBuffers(1, &m_VBO);
            --s_VBOCount;
            m_VBO = 0;
        }
        if (m_InstanceVBO != 0)
        {
            glDeleteBuffers(1, &m_InstanceVBO);
            m_InstanceVBO = 0;
        }
        m_InstanceBufferCapacity = 0;
        GpuMemoryTracker::Remove(static_cast<int64_t>(m_RegisteredGpuBytes));
        m_RegisteredGpuBytes = 0;

        if (m_VAO != 0)
        {
            glDeleteVertexArrays(1, &m_VAO);
            --s_VAOCount;
            m_VAO = 0;
        }

        // Steal resources from other
        m_VAO = other.m_VAO;
        m_VBO = other.m_VBO;
        m_VertexCount = other.m_VertexCount;
        m_UploadedVertexCount = other.m_UploadedVertexCount;
        m_InstanceVBO = other.m_InstanceVBO;
        m_InstanceBufferCapacity = other.m_InstanceBufferCapacity;
        m_PrimitiveType = other.m_PrimitiveType;
        m_Vertices = std::move(other.m_Vertices);
        m_CpuGeometryReleased = other.m_CpuGeometryReleased;
        m_BoundingRadius = other.m_BoundingRadius;
        m_BoundingCenter = other.m_BoundingCenter;
        m_BoundingHalfExtents = other.m_BoundingHalfExtents;
        m_Revision = other.m_Revision;
        m_LodLevels = std::move(other.m_LodLevels);
        m_RegisteredGpuBytes = other.m_RegisteredGpuBytes;
        m_FaceRangesRevision = ~uint64_t{ 0 };
        m_FaceRanges.clear();

        // Leave other in a safe-to-destroy state
        other.m_VAO = 0;
        other.m_VBO = 0;
        other.m_VertexCount = 0;
        other.m_UploadedVertexCount = 0;
        other.m_InstanceVBO = 0;
        other.m_InstanceBufferCapacity = 0;
        other.m_PrimitiveType = 0;
        other.m_BoundingRadius = 0.0f;
        other.m_BoundingCenter = glm::vec3(0.0f);
        other.m_BoundingHalfExtents = glm::vec3(0.5f);
        other.m_Revision = 0;
        other.m_LodLevels.clear();
        other.m_RegisteredGpuBytes = 0;
        other.m_CpuGeometryReleased = false;
    }
    return *this;

}


Mesh::~Mesh()
{
    GpuMemoryTracker::Remove(static_cast<int64_t>(m_RegisteredGpuBytes));
    m_RegisteredGpuBytes = 0;

    if (m_VBO != 0)
    {
        glDeleteBuffers(1, &m_VBO);
        --s_VBOCount;
        m_VBO = 0;
    }

    if (m_InstanceVBO != 0)
    {
        glDeleteBuffers(1, &m_InstanceVBO);
        m_InstanceVBO = 0;
    }

    if (m_VAO != 0)
    {
        glDeleteVertexArrays(1, &m_VAO);
        --s_VAOCount;
        m_VAO = 0;
    }
}


void Mesh::Draw()
{
    glBindVertexArray(m_VAO);

    glDrawArrays(
        m_PrimitiveType,
        0,
        m_VertexCount
    );
}

void Mesh::DrawRange(unsigned int firstVertex, unsigned int vertexCount)
{
    // O intervalo pode tocar os vértices de LOD concatenados no VBO, então o
    // limite é o total uploadado (não apenas os vértices do LOD 0).
    const unsigned int uploaded = m_UploadedVertexCount > 0 ? m_UploadedVertexCount : m_VertexCount;
    if (m_VAO == 0 || vertexCount == 0 || firstVertex >= uploaded)
        return;
    const unsigned int safeCount = std::min(vertexCount, uploaded - firstVertex);
    glBindVertexArray(m_VAO);
    glDrawArrays(m_PrimitiveType, static_cast<GLint>(firstVertex), static_cast<GLsizei>(safeCount));
}

void Mesh::DrawInstanced(const glm::mat4* modelMatrices, unsigned int instanceCount)
{
    if (m_VAO == 0 || m_VertexCount == 0 || modelMatrices == nullptr || instanceCount == 0)
        return;

    if (m_InstanceVBO == 0)
        glGenBuffers(1, &m_InstanceVBO);

    glBindVertexArray(m_VAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_InstanceVBO);

    const size_t requiredBytes = static_cast<size_t>(instanceCount) * sizeof(glm::mat4);
    if (requiredBytes > m_InstanceBufferCapacity)
    {
        glBufferData(GL_ARRAY_BUFFER, requiredBytes, modelMatrices, GL_STREAM_DRAW);
        m_InstanceBufferCapacity = requiredBytes;
    }
    else
    {
        // Buffer orphaning evita stall de sincronização CPU/GPU quando o driver
        // ainda está consumindo as matrizes do frame anterior.
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_InstanceBufferCapacity), nullptr, GL_STREAM_DRAW);
        glBufferSubData(GL_ARRAY_BUFFER, 0, requiredBytes, modelMatrices);
    }

    for (int column = 0; column < 4; ++column)
    {
        const unsigned int location = 5u + static_cast<unsigned int>(column);
        glEnableVertexAttribArray(location);
        glVertexAttribPointer(
            location,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(glm::mat4),
            reinterpret_cast<void*>(sizeof(glm::vec4) * static_cast<size_t>(column)));
        glVertexAttribDivisor(location, 1);
    }

    glDrawArraysInstanced(
        m_PrimitiveType,
        0,
        static_cast<GLsizei>(m_VertexCount),
        static_cast<GLsizei>(instanceCount));

    // Restaura o VAO para o caminho não instanciado usado por Draw().
    for (int column = 0; column < 4; ++column)
    {
        const unsigned int location = 5u + static_cast<unsigned int>(column);
        glVertexAttribDivisor(location, 0);
        glDisableVertexAttribArray(location);
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

bool Mesh::UpdateDeformedVertices(const std::vector<Vertex>& vertices)
{
    if (!IsValid() || vertices.size() != m_VertexCount || vertices.empty())
        return false;

    m_Vertices = vertices;
    m_CpuGeometryReleased = false;
    glm::vec3 minimum(vertices[0].X, vertices[0].Y, vertices[0].Z);
    glm::vec3 maximum = minimum;
    for (const Vertex& v : vertices)
    {
        const glm::vec3 p(v.X, v.Y, v.Z);
        minimum = glm::min(minimum, p);
        maximum = glm::max(maximum, p);
    }
    m_BoundingCenter = (minimum + maximum) * 0.5f;
    m_BoundingHalfExtents = (maximum - minimum) * 0.5f;
    m_BoundingRadius = 0.0f;
    for (const Vertex& v : vertices)
        m_BoundingRadius = std::max(m_BoundingRadius,
            glm::length(glm::vec3(v.X, v.Y, v.Z) - m_BoundingCenter));

    ++m_Revision;
    m_FaceRangesRevision = ~uint64_t{ 0 };
    m_FaceRanges.clear();
    m_LodLevels.clear(); // Existing LODs describe the old geometry.
    m_LodLevels.push_back({ 0u, m_VertexCount, 1.0f });
    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, vertices.size() * sizeof(Vertex), vertices.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

const std::vector<Mesh::FaceRange>& Mesh::GetFaceRanges() const
{
    if (m_FaceRangesRevision == m_Revision)
        return m_FaceRanges;

    m_FaceRanges.clear();
    m_FaceRangesRevision = m_Revision;
    if (m_PrimitiveType != GL_TRIANGLES || m_Vertices.size() < 3)
        return m_FaceRanges;

    constexpr float coplanarThreshold = 0.9995f;
    glm::vec3 previousNormal(0.0f);
    float previousPlane = 0.0f;
    unsigned int rangeStart = 0;
    unsigned int rangeCount = 0;
    for (size_t i = 0; i + 2 < m_Vertices.size(); i += 3)
    {
        const Vertex& a = m_Vertices[i];
        const Vertex& b = m_Vertices[i + 1];
        const Vertex& c = m_Vertices[i + 2];
        const glm::vec3 p0(a.X, a.Y, a.Z);
        const glm::vec3 p1(b.X, b.Y, b.Z);
        const glm::vec3 p2(c.X, c.Y, c.Z);
        const glm::vec3 cross = glm::cross(p1 - p0, p2 - p0);
        const float length = glm::length(cross);
        const glm::vec3 normal = length > 1e-8f ? cross / length : glm::vec3(0.0f);
        const float plane = glm::dot(normal, p0);
        const bool sameFace = rangeCount > 0 && glm::dot(previousNormal, normal) >= coplanarThreshold &&
            std::abs(previousPlane - plane) <= 1e-4f;
        if (!sameFace && rangeCount > 0)
        {
            m_FaceRanges.push_back({ rangeStart, rangeCount });
            rangeCount = 0;
        }
        if (rangeCount == 0)
        {
            rangeStart = static_cast<unsigned int>(i);
            previousNormal = normal;
            previousPlane = plane;
        }
        rangeCount += 3;
    }
    if (rangeCount > 0)
        m_FaceRanges.push_back({ rangeStart, rangeCount });
    return m_FaceRanges;
}

bool Mesh::ReleaseCpuGeometry()
{
    // Já liberada (ou nunca houve geometria CPU): nada a fazer.
    if (m_CpuGeometryReleased || m_Vertices.empty())
        return false;

    // O VBO permanece intacto na GPU; apenas a cópia de CPU deixa de existir
    // para reduzir a RAM em cenas com muitos assets.
    m_Vertices.clear();
    m_Vertices.shrink_to_fit();
    m_CpuGeometryReleased = true;
    return true;
}

void Mesh::Create(
    const std::vector<Vertex>& vertices,
    unsigned int primitiveType,
    const char* debugTag
)
{
    auto meshCreateStart =
        std::chrono::high_resolution_clock::now();

    // Se já existe um mesh, destrói os recursos antigos
    if (m_VBO != 0)
    {
        glDeleteBuffers(1, &m_VBO);
        --s_VBOCount;
        m_VBO = 0;
    }

    if (m_VAO != 0)
    {
        glDeleteVertexArrays(1, &m_VAO);
        --s_VAOCount;
        m_VAO = 0;
    }

    m_PrimitiveType =
        primitiveType == 0
        ? GL_TRIANGLES
        : primitiveType;

    const std::vector<Vertex> cleanedVertices = RemoveInternalDuplicateFaces(vertices);

    m_VertexCount =
        static_cast<unsigned int>(
            cleanedVertices.size()
            );
    m_Vertices = cleanedVertices;
    // Create()/UpdateVertices() reconstroem a geometria CPU, então a flag de
    // liberação volta ao estado inicial.
    m_CpuGeometryReleased = false;
    // Antes de gerar LODs o VBO contém apenas o LOD 0.
    m_UploadedVertexCount = m_VertexCount;
    ++m_Revision;
    m_FaceRangesRevision = ~uint64_t{ 0 };
    m_FaceRanges.clear();
    // LOD 0 é sempre a malha original. GenerateLods() adiciona níveis extras.
    m_LodLevels.clear();
    m_LodLevels.push_back({ 0u, m_VertexCount, 1.0f });
    if (!cleanedVertices.empty())
    {
        glm::vec3 minimum(cleanedVertices.front().X, cleanedVertices.front().Y, cleanedVertices.front().Z);
        glm::vec3 maximum = minimum;
        for (const Vertex& vertex : cleanedVertices)
        {
            const glm::vec3 position(vertex.X, vertex.Y, vertex.Z);
            minimum = glm::min(minimum, position);
            maximum = glm::max(maximum, position);
        }
        m_BoundingCenter = (minimum + maximum) * 0.5f;
        m_BoundingHalfExtents = (maximum - minimum) * 0.5f;
    }
    else
    {
        m_BoundingCenter = glm::vec3(0.0f);
        m_BoundingHalfExtents = glm::vec3(0.5f);
    }
    m_BoundingRadius = 0.0f;
    for (const Vertex& vertex : cleanedVertices)
    {
        const glm::vec3 position(vertex.X, vertex.Y, vertex.Z);
        m_BoundingRadius = std::max(
            m_BoundingRadius, glm::length(position - m_BoundingCenter));
    }

    // Assets e prefabs também podem ser lidos por testes, importadores e
    // ferramentas antes da criação do contexto OpenGL. Nesse estágio os
    // dados CPU continuam válidos; a parte GPU será criada quando o renderer
    // reconstruir o mesh com um contexto disponível.
    if (glGenVertexArrays == nullptr || glGenBuffers == nullptr)
    {
        SyncGpuMemoryRegistration();
        return;
    }

    glGenVertexArrays(
        1,
        &m_VAO
    );

    glGenBuffers(
        1,
        &m_VBO
    );

    ++s_VAOCount;
    ++s_VBOCount;

    glBindVertexArray(m_VAO);

    glBindBuffer(
        GL_ARRAY_BUFFER,
        m_VBO
    );

    glBufferData(
        GL_ARRAY_BUFFER,
        cleanedVertices.size() * sizeof(Vertex),
        cleanedVertices.data(),
        GL_STATIC_DRAW
    );

    // Position
    glVertexAttribPointer(
        0,
        3,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        (void*)offsetof(Vertex, X)
    );

    glEnableVertexAttribArray(0);

    // Normal
    glVertexAttribPointer(
        1,
        3,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        (void*)offsetof(Vertex, NX)
    );

    glEnableVertexAttribArray(1);

    // UV
    glVertexAttribPointer(
        2,
        2,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        (void*)offsetof(Vertex, U)
    );

    glEnableVertexAttribArray(2);

    // Four weighted bone influences used by imported glTF/FBX meshes.
    glVertexAttribIPointer(
        3,
        4,
        GL_UNSIGNED_SHORT,
        sizeof(Vertex),
        reinterpret_cast<void*>(offsetof(Vertex, JointIndices))
    );
    glEnableVertexAttribArray(3);

    glVertexAttribPointer(
        4,
        4,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        reinterpret_cast<void*>(offsetof(Vertex, JointWeights))
    );
    glEnableVertexAttribArray(4);

    glBindBuffer(
        GL_ARRAY_BUFFER,
        0
    );

    glBindVertexArray(0);

    auto meshCreateEnd =
        std::chrono::high_resolution_clock::now();

    double meshCreateTime =
        std::chrono::duration<double, std::milli>(
            meshCreateEnd - meshCreateStart
        ).count();

    PerformanceMonitor::SetLastMeshCreateTimeMs(
        meshCreateTime
    );

    SyncGpuMemoryRegistration();

    // Gera níveis de LOD automaticamente apenas para malhas de triângulos com
    // geometria suficiente. Malhas pequenas (primitivas, quads, sprites) não se
    // beneficiam de LOD e gerariam trabalho/overhead desnecessários.
    constexpr unsigned int kMinVerticesForLod = 512;
    if (m_PrimitiveType == GL_TRIANGLES && m_VertexCount >= kMinVerticesForLod && m_VAO != 0)
    {
        GenerateLods(4);
    }
}

void Mesh::SyncGpuMemoryRegistration()
{
    // O VBO contém o LOD 0 mais quaisquer níveis de LOD concatenados.
    const size_t desired = (m_VBO != 0)
        ? static_cast<size_t>(m_UploadedVertexCount) * sizeof(Vertex)
        : 0;
    if (desired == m_RegisteredGpuBytes)
        return;
    if (desired > m_RegisteredGpuBytes)
        GpuMemoryTracker::Add(static_cast<int64_t>(desired - m_RegisteredGpuBytes));
    else
        GpuMemoryTracker::Remove(static_cast<int64_t>(m_RegisteredGpuBytes - desired));
    m_RegisteredGpuBytes = desired;
}

// ===========================================================================
// LOD (Level of Detail)
// ===========================================================================

bool Mesh::GenerateLods(int lodCount)
{
    if (lodCount < 1)
        lodCount = 1;

    // Só funcionamos com malhas de triângulos que têm cópia CPU.
    if (m_PrimitiveType != GL_TRIANGLES || m_Vertices.size() < 3)
        return false;

    // O mesh precisa estar uploadado para podermos reconstruir o VBO.
    if (m_VAO == 0 || m_VBO == 0)
        return false;

    const size_t originalVertexCount = m_Vertices.size();
    const size_t originalIndexCount = originalVertexCount; // não indexado

    // índices triviais (0, 1, 2, ...) já que a malha original não é indexada.
    std::vector<unsigned int> indices(originalIndexCount);
    for (size_t i = 0; i < originalIndexCount; ++i)
        indices[i] = static_cast<unsigned int>(i);

    // Passo 1: indexar a malha - funde vértices com posição idêntica.
    std::vector<unsigned int> remap(originalVertexCount);
    const size_t uniqueVertexCount = meshopt_generateVertexRemap(
        remap.data(),
        indices.data(),
        originalIndexCount,
        &m_Vertices[0].X,
        originalVertexCount,
        sizeof(Vertex));

    std::vector<Vertex> uniqueVertices(uniqueVertexCount);
    meshopt_remapVertexBuffer(
        uniqueVertices.data(),
        m_Vertices.data(),
        originalVertexCount,
        sizeof(Vertex),
        remap.data());

    std::vector<unsigned int> uniqueIndices(originalIndexCount);
    meshopt_remapIndexBuffer(
        uniqueIndices.data(),
        indices.data(),
        originalIndexCount,
        remap.data());

    // Razões de triângulos para cada nível de LOD.
    // LOD 0 = 1.0 (original), LOD 1 = 0.5, LOD 2 = 0.25, ...
    std::vector<float> lodRatios(static_cast<size_t>(lodCount));
    for (int i = 0; i < lodCount; ++i)
        lodRatios[static_cast<size_t>(i)] = std::pow(0.5f, static_cast<float>(i));

    // Construir a lista final de vértices: LOD 0 (original) + LODs simplificados.
    std::vector<Vertex> allLodVertices;
    allLodVertices.reserve(originalVertexCount * 2);
    allLodVertices.insert(allLodVertices.end(), m_Vertices.begin(), m_Vertices.end());

    m_LodLevels.clear();
    m_LodLevels.push_back({ 0u, static_cast<unsigned int>(originalVertexCount), 1.0f });

    // Gerar cada nível de LOD simplificado.
    for (int lod = 1; lod < lodCount; ++lod)
    {
        const float ratio = lodRatios[static_cast<size_t>(lod)];
        const size_t targetIndexCount = std::max(
            static_cast<size_t>(3),
            static_cast<size_t>(static_cast<float>(uniqueIndices.size()) * ratio));

        // Simplificar os índices.
        std::vector<unsigned int> simplifiedIndices(uniqueIndices.size());
        const size_t resultIndexCount = meshopt_simplify(
            simplifiedIndices.data(),
            uniqueIndices.data(),
            uniqueIndices.size(),
            &uniqueVertices[0].X,
            uniqueVertices.size(),
            sizeof(Vertex),
            targetIndexCount,
            0.0f,
            meshopt_SimplifyLockBorder);

        simplifiedIndices.resize(resultIndexCount);

        if (simplifiedIndices.size() < 3)
            continue;

        // De-indexar: converter índices de volta para array de vértices.
        const unsigned int firstVertex = static_cast<unsigned int>(allLodVertices.size());
        for (unsigned int idx : simplifiedIndices)
            allLodVertices.push_back(uniqueVertices[idx]);
        const unsigned int vertexCount = static_cast<unsigned int>(simplifiedIndices.size());

        m_LodLevels.push_back({
            firstVertex,
            vertexCount,
            static_cast<float>(vertexCount) / static_cast<float>(originalVertexCount)
            });
    }

    // Passo 2: reconstruir o VBO com todos os níveis de LOD concatenados.
    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
    glBufferData(
        GL_ARRAY_BUFFER,
        allLodVertices.size() * sizeof(Vertex),
        allLodVertices.data(),
        GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // m_Vertices/m_VertexCount continuam representando apenas o LOD 0 (malha
    // original) para não quebrar Draw(), GetFaceRanges() e o modo Modelador.
    // O total de vértices efetivamente no VBO vai para m_UploadedVertexCount.
    m_UploadedVertexCount = static_cast<unsigned int>(allLodVertices.size());

    SyncGpuMemoryRegistration();
    return true;
}

void Mesh::DrawLod(int lodIndex)
{
    if (lodIndex < 0 || lodIndex >= static_cast<int>(m_LodLevels.size()))
        lodIndex = 0;

    const LodLevel& lod = m_LodLevels[static_cast<size_t>(lodIndex)];
    DrawRange(lod.FirstVertex, lod.VertexCount);
}

const Mesh::LodLevel& Mesh::GetLodLevel(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_LodLevels.size()))
        index = 0;
    return m_LodLevels[static_cast<size_t>(index)];
}

int Mesh::SelectLod(float cameraDistance, float boundingRadius) const
{
    const int lodCount = static_cast<int>(m_LodLevels.size());
    if (lodCount <= 1)
        return 0;

    // Sem raio definido, usa o LOD mais detalhado.
    if (boundingRadius <= 0.0f)
        return 0;

    // Razão entre a distância da câmera e o tamanho aparente do objeto.
    // Objetos mais distantes ou menores usam LODs mais simplificados.
    const float distanceRatio = cameraDistance / boundingRadius;

    // Mapeia a distância para índices de LOD.
    // distanceRatio ~ 5   -> LOD 0
    // distanceRatio ~ 15  -> LOD 1
    // distanceRatio ~ 30  -> LOD 2
    // distanceRatio ~ 60+ -> LOD máximo
    const float lodFloat = std::log2(distanceRatio / 5.0f);
    int lod = static_cast<int>(std::floor(lodFloat));

    lod = std::clamp(lod, 0, lodCount - 1);
    return lod;
}
