#include "OcclusionCuller.h"

#include "JobSystem.h"
#include "../Vertex/Vertex.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>

namespace
{
    // Valor de profundidade que representa "nenhum oclusor" (plano distante).
    constexpr float kNoOccluder = 1.0f;
    // Margem de segurança (em NDC) que torna o teste conservador: só oclui
    // quando o oclusor está comprovadamente bem à frente do objeto.
    constexpr float kDepthBias = 0.001f;
    // Objetos com pegada muito grande em tela não são candidatos a oclusão:
    // um erro de borda seria perceptível.
    constexpr float kMaxFootprintFraction = 0.40f;

}

void OcclusionCuller::SetResolution(int width, int height)
{
    m_Width = std::clamp(width, 32, 1024);
    m_Height = std::clamp(height, 32, 1024);
    m_Depth.clear();
    m_ThreadDepth.clear();
}

void OcclusionCuller::EnsureBuffers()
{
    const size_t pixels = static_cast<size_t>(m_Width) * static_cast<size_t>(m_Height);
    if (m_Depth.size() != pixels)
    {
        m_Depth.assign(pixels, kNoOccluder);
    }

    const size_t workerCount = static_cast<size_t>(JobSystem::Get().TotalWorkers());
    if (m_ThreadDepth.size() != workerCount)
    {
        m_ThreadDepth.resize(workerCount);
        for (std::vector<float>& buffer : m_ThreadDepth)
            buffer.assign(pixels, kNoOccluder);
    }
    else
    {
        for (std::vector<float>& buffer : m_ThreadDepth)
        {
            if (buffer.size() != pixels)
                buffer.assign(pixels, kNoOccluder);
        }
    }
}

void OcclusionCuller::BeginFrame(const glm::mat4& viewProjection)
{
    m_ViewProjection = viewProjection;
    m_Triangles.clear();
    m_TriangleCount = 0;
}

void OcclusionCuller::AddOccluderMesh(const std::vector<Vertex>& vertices,
                                      const glm::mat4& model, size_t maxTriangles)
{
    if (!m_Enabled)
        return;

    const size_t triangleCount = vertices.size() / 3;
    if (triangleCount == 0)
        return;

    const size_t limit = std::min(triangleCount, maxTriangles);
    m_Triangles.reserve(m_Triangles.size() + limit);

    for (size_t t = 0; t < limit; ++t)
    {
        ScreenTriangle tri{};
        bool valid = true;
        for (int v = 0; v < 3; ++v)
        {
            const Vertex& vert = vertices[t * 3 + static_cast<size_t>(v)];
            const glm::vec4 world = model * glm::vec4(vert.X, vert.Y, vert.Z, 1.0f);
            const glm::vec4 clip = m_ViewProjection * world;
            // vértices atrás do plano próximo são descartados: reduz a pegada
            // do oclusor (nunca aumenta), o que mantém o resultado seguro.
            if (clip.w <= 0.0001f || clip.z <= -clip.w || clip.z >= clip.w)
            {
                valid = false;
                break;
            }
            const float invW = 1.0f / clip.w;
            const float ndcX = clip.x * invW;
            const float ndcY = clip.y * invW;
            const float ndcZ = clip.z * invW;
            tri.x[v] = (ndcX * 0.5f + 0.5f) * static_cast<float>(m_Width);
            tri.y[v] = (0.5f - ndcY * 0.5f) * static_cast<float>(m_Height);
            // NDC depth is already linear in screen-space barycentric coordinates.
            tri.depthNum[v] = ndcZ;
            tri.depthDen[v] = 1.0f;
        }
        if (!valid)
            continue;

        tri.minX = std::min({ tri.x[0], tri.x[1], tri.x[2] });
        tri.maxX = std::max({ tri.x[0], tri.x[1], tri.x[2] });
        tri.minY = std::min({ tri.y[0], tri.y[1], tri.y[2] });
        tri.maxY = std::max({ tri.y[0], tri.y[1], tri.y[2] });

        if (tri.maxX < 0.0f || tri.minX >= static_cast<float>(m_Width) ||
            tri.maxY < 0.0f || tri.minY >= static_cast<float>(m_Height))
        {
            continue;
        }
        m_Triangles.push_back(tri);
    }
}

void OcclusionCuller::RasterizeTriangle(const ScreenTriangle& tri, std::vector<float>& target) const
{
    const int minX = std::max(0, static_cast<int>(std::floor(tri.minX)));
    const int maxX = std::min(m_Width - 1, static_cast<int>(std::ceil(tri.maxX)));
    const int minY = std::max(0, static_cast<int>(std::floor(tri.minY)));
    const int maxY = std::min(m_Height - 1, static_cast<int>(std::ceil(tri.maxY)));
    if (minX > maxX || minY > maxY)
        return;

    const float x0 = tri.x[0], y0 = tri.y[0];
    const float x1 = tri.x[1], y1 = tri.y[1];
    const float x2 = tri.x[2], y2 = tri.y[2];
    const float denom = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    // Screen Y is inverted. Back faces are not drawn by the 3D renderer.
    if (denom >= -1e-6f)
        return;
    const float invDenom = 1.0f / denom;

    for (int py = minY; py <= maxY; ++py)
    {
        const float pixY = static_cast<float>(py) + 0.5f;
        for (int px = minX; px <= maxX; ++px)
        {
            // Only mark cells fully covered by this triangle. Store the farthest
            // corner depth so a partial edge can never hide visible geometry.
            float depth = -1.0f;
            bool covered = true;
            for (int corner = 0; corner < 4; ++corner)
            {
                const float cx = static_cast<float>(px + (corner & 1));
                const float cy = pixY - 0.5f + static_cast<float>((corner >> 1) & 1);
                const float l0 = ((y1 - y2) * (cx - x2) + (x2 - x1) * (cy - y2)) * invDenom;
                const float l1 = ((y2 - y0) * (cx - x2) + (x0 - x2) * (cy - y2)) * invDenom;
                const float l2 = 1.0f - l0 - l1;
                if (l0 < 0.00001f || l1 < 0.00001f || l2 < 0.00001f)
                {
                    covered = false;
                    break;
                }
                depth = std::max(depth, l0 * tri.depthNum[0] +
                    l1 * tri.depthNum[1] + l2 * tri.depthNum[2]);
            }
            if (!covered) continue;

            float& slot = target[static_cast<size_t>(py) * static_cast<size_t>(m_Width) + static_cast<size_t>(px)];
            if (depth < slot)
                slot = depth;
        }
    }
}

void OcclusionCuller::EndOccluders()
{
    m_TriangleCount = static_cast<unsigned int>(m_Triangles.size());
    if (!m_Enabled || m_Triangles.empty())
    {
        m_Triangles.clear();
        return;
    }

    EnsureBuffers();
    std::fill(m_Depth.begin(), m_Depth.end(), kNoOccluder);

    JobSystem& jobs = JobSystem::Get();
    const int slotCount = jobs.TotalWorkers();
    for (int i = 0; i < slotCount; ++i)
        std::fill(m_ThreadDepth[static_cast<size_t>(i)].begin(),
                  m_ThreadDepth[static_cast<size_t>(i)].end(), kNoOccluder);

    const size_t triangleCount = m_Triangles.size();
    // Each job owns one buffer, independent of which worker executes it.
    jobs.ParallelFor(static_cast<size_t>(slotCount), 1,
        [this, slotCount, triangleCount](size_t slot)
        {
            for (size_t index = slot; index < triangleCount; index += static_cast<size_t>(slotCount))
                RasterizeTriangle(m_Triangles[index], m_ThreadDepth[slot]);
        });

    // Mescla os buffers por thread tomando a profundidade mais próxima (mínimo).
    for (const std::vector<float>& buffer : m_ThreadDepth)
    {
        for (size_t p = 0; p < m_Depth.size(); ++p)
        {
            if (buffer[p] < m_Depth[p])
                m_Depth[p] = buffer[p];
        }
    }

    m_Triangles.clear();
}

bool OcclusionCuller::IsSphereOccluded(const glm::vec3& center, float radius) const
{
    if (!m_Enabled || m_TriangleCount == 0 || m_Depth.empty())
        return false;

    const float r = std::max(radius, 1e-4f);
    float minSx = 1e30f, minSy = 1e30f, maxSx = -1e30f, maxSy = -1e30f;
    float nearestNdcZ = 1e30f;
    for (int c = 0; c < 8; ++c)
    {
        const glm::vec3 corner = center + glm::vec3(
            (c & 1) ? r : -r,
            (c & 2) ? r : -r,
            (c & 4) ? r : -r);
        const glm::vec4 clip = m_ViewProjection * glm::vec4(corner, 1.0f);
        if (clip.w <= 1e-4f)
            return false;
        const float invW = 1.0f / clip.w;
        const float ndcX = clip.x * invW;
        const float ndcY = clip.y * invW;
        const float ndcZ = clip.z * invW;
        const float sx = (ndcX * 0.5f + 0.5f) * static_cast<float>(m_Width);
        const float sy = (0.5f - ndcY * 0.5f) * static_cast<float>(m_Height);
        minSx = std::min(minSx, sx);
        maxSx = std::max(maxSx, sx);
        minSy = std::min(minSy, sy);
        maxSy = std::max(maxSy, sy);
        nearestNdcZ = std::min(nearestNdcZ, ndcZ);
    }

    if (maxSx < 0.0f || minSx >= static_cast<float>(m_Width) ||
        maxSy < 0.0f || minSy >= static_cast<float>(m_Height))
    {
        return false;
    }
    // Objetos atravessando o near plane (ndcZ perto de -1) não são ocluídos:
    // a projeção fica instável na borda e a pegada pode subestimar o volume.
    if (nearestNdcZ <= -0.999f)
        return false;

    const float spanX = maxSx - minSx;
    const float spanY = maxSy - minSy;
    if (spanX < 1.0f || spanY < 1.0f)
        return false;

    const float bufferArea = static_cast<float>(m_Width) * static_cast<float>(m_Height);
    if (spanX * spanY > kMaxFootprintFraction * bufferArea)
        return false;

    // Test every covered cell, including the boundary. Sparse samples can miss
    // a window or gap and incorrectly remove a visible object.
    const int minX = static_cast<int>(std::floor(minSx));
    const int maxX = static_cast<int>(std::ceil(maxSx));
    const int minY = static_cast<int>(std::floor(minSy));
    const int maxY = static_cast<int>(std::ceil(maxSy));
    if (minX < 0 || minY < 0 || maxX >= m_Width || maxY >= m_Height)
        return false;
    for (int py = minY; py <= maxY; ++py)
    {
        for (int px = minX; px <= maxX; ++px)
        {
            const float occluderDepth =
                m_Depth[static_cast<size_t>(py) * static_cast<size_t>(m_Width) + static_cast<size_t>(px)];
            if (occluderDepth >= kNoOccluder - 1e-6f)
                return false; // sem oclusor neste ponto -> visível
            if (occluderDepth + kDepthBias >= nearestNdcZ)
                return false; // dúvida -> mantém visível
        }
    }

    return true;
}

int OcclusionCuller::RunRegressionTests()
{
    int failures = 0;
    const auto check = [&failures](bool condition, const char* name)
    {
        std::cout << (condition ? "[OcclusionTest] PASS: " : "[OcclusionTest] FAIL: ")
                  << name << '\n';
        if (!condition)
            ++failures;
    };

    // JobSystem: cada índice deve ser visitado exatamente uma vez.
    {
        const size_t count = 1000;
        std::vector<std::atomic<int>> visits(count);
        for (std::atomic<int>& v : visits)
            v.store(0);
        JobSystem::Get().ParallelFor(count, 8, [&visits](size_t i)
        {
            visits[i].fetch_add(1, std::memory_order_relaxed);
        });
        bool ok = true;
        for (size_t i = 0; i < count; ++i)
        {
            if (visits[i].load() != 1)
                ok = false;
        }
        check(ok, "JobSystem.ParallelFor cobre cada indice exatamente uma vez");
        check(JobSystem::Get().TotalWorkers() >= 1, "JobSystem tem ao menos um trabalhador");
    }

    // OcclusionCuller: quad grande esconde esfera atrás; mantém quem está na
    // frente ou fora da pegada.
    {
        OcclusionCuller culler;
        culler.SetResolution(64, 64);

        const glm::mat4 view = glm::lookAt(glm::vec3(0.0f, 0.0f, 5.0f),
                                           glm::vec3(0.0f, 0.0f, 0.0f),
                                           glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::mat4 proj = glm::ortho(-2.0f, 2.0f, -2.0f, 2.0f, 0.1f, 20.0f);
        const glm::mat4 vp = proj * view;

        std::vector<Vertex> quad;
        quad.emplace_back(-1.5f, -1.5f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
        quad.emplace_back( 1.5f, -1.5f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
        quad.emplace_back( 1.5f,  1.5f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        quad.emplace_back(-1.5f, -1.5f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f);
        quad.emplace_back( 1.5f,  1.5f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        quad.emplace_back(-1.5f,  1.5f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f);

        culler.BeginFrame(vp);
        culler.AddOccluderMesh(quad, glm::mat4(1.0f), 100);
        culler.EndOccluders();

        check(culler.GetRasterizedTriangles() == 2, "OcclusionCuller rasteriza os 2 triangulos do quad");
        check(culler.IsSphereOccluded(glm::vec3(-0.6f, 0.6f, -1.0f), 0.1f),
              "Esfera atras do oclusor e considerada ocluida");
        check(!culler.IsSphereOccluded(glm::vec3(0.0f, 0.0f, -1.0f), 0.2f),
              "Borda sem cobertura completa permanece visivel");
        check(!culler.IsSphereOccluded(glm::vec3(0.0f, 0.0f, 1.0f), 0.2f),
              "Esfera na frente do oclusor permanece visivel");
        check(!culler.IsSphereOccluded(glm::vec3(1.9f, 0.0f, -1.0f), 0.05f),
              "Esfera fora da pegada do oclusor permanece visivel");

        const glm::mat4 perspective = glm::perspective(glm::radians(60.0f), 1.0f, 0.1f, 30.0f);
        for (int frame = 0; frame < 4; ++frame)
        {
            const glm::vec3 eye(0.05f * static_cast<float>(frame), 0.0f, 5.0f);
            culler.BeginFrame(perspective * glm::lookAt(eye, glm::vec3(0.0f), glm::vec3(0, 1, 0)));
            culler.AddOccluderMesh(quad, glm::mat4(1.0f), 100);
            culler.EndOccluders();
            check(!culler.IsSphereOccluded(glm::vec3(-0.6f, 0.6f, 1.0f), 0.1f),
                  "Objeto na frente permanece visivel com camera em movimento");
            check(!culler.IsSphereOccluded(glm::vec3(1.9f, 0.0f, -1.0f), 0.05f),
                  "Objeto fora do oclusor permanece visivel com camera em movimento");
        }
    }

    return failures;
}
