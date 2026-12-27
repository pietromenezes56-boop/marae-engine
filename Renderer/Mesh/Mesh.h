#pragma once

#include "../Vertex/Vertex.h"

#include <vector>
#include <cstdint>
#include <glm/glm.hpp>

class Mesh
{
public:
    struct FaceRange
    {
        unsigned int FirstVertex = 0;
        unsigned int VertexCount = 0;
    };

    // Nível de detalhe (LOD). Cada nível aponta para um intervalo de vértices
    // dentro do mesmo VBO. O LOD 0 é a malha original; níveis > 0 são
    // simplificações geradas por meshoptimizer.
    struct LodLevel
    {
        unsigned int FirstVertex = 0;
        unsigned int VertexCount = 0;
        // Razão de triângulos em relação ao LOD 0 (1.0 = original).
        float TriangleRatio = 1.0f;
    };

    Mesh();
    ~Mesh();
    // Prevent copying to avoid duplicate GPU resource ownership
    Mesh(const Mesh& other) = delete;
    Mesh& operator=(const Mesh& other) = delete;
    // Allow moving ownership of GPU resources
    Mesh(Mesh&& other) noexcept;
    Mesh& operator=(Mesh&& other) noexcept;

    // NOTE: Mesh is copyable in this build; be careful with resource ownership.

    void Create(
        const std::vector<Vertex>& vertices,
        unsigned int primitiveType = 0
        , const char* debugTag = nullptr
    );

    void Draw();
    void DrawRange(unsigned int firstVertex, unsigned int vertexCount);

    // Desenha o mesmo mesh 'instanceCount' vezes em uma única chamada,
    // recebendo uma matriz de modelo por instância. Reutiliza um VBO interno
    // de instâncias (GL_DYNAMIC_DRAW) e usa os atributos 5..8 do vertex
    // shader. Não índice o mesh: usa glDrawArraysInstanced.
    void DrawInstanced(const glm::mat4* modelMatrices, unsigned int instanceCount);

    // -----------------------------------------------------------------------
    // LOD (Level of Detail)
    // -----------------------------------------------------------------------
    // Gera níveis de detalhe simplificados usando meshoptimizer.
    // lodCount inclui o LOD 0 (original). Ex.: lodCount=4 gera razões
    // {1.0, 0.5, 0.25, 0.125}. Retorna true se os LODs foram gerados.
    // Só funciona para malhas de triângulos (GL_TRIANGLES) com geometria CPU.
    bool GenerateLods(int lodCount = 4);

    // Desenha um nível de LOD específico. lodIndex fora do intervalo cai para
    // o LOD 0 (original). Usa DrawRange internamente.
    void DrawLod(int lodIndex);

    // Número de níveis de LOD disponíveis (inclui o LOD 0).
    int GetLodCount() const { return static_cast<int>(m_LodLevels.size()); }

    // Retorna o nível de LOD no índice solicitado.
    const LodLevel& GetLodLevel(int index) const;

    // Seleciona o índice de LOD com base na distância da câmera ao centro da
    // malha e no raio da bounding sphere. Distâncias menores usam LODs mais
    // detalhados. Retorna 0 se não houver LODs gerados.
    int SelectLod(float cameraDistance, float boundingRadius) const;

    const std::vector<FaceRange>& GetFaceRanges() const;

    // Cópia CPU usada pelo modo Modelador. O renderer continua desenhando o
    // VBO normalmente, mas o editor pode reconstruí-lo depois de uma edição.
    const std::vector<Vertex>& GetVertices() const { return m_Vertices; }
    unsigned int GetPrimitiveType() const { return m_PrimitiveType; }
    void UpdateVertices(const std::vector<Vertex>& vertices, const char* debugTag = nullptr)
    {
        Create(vertices, m_PrimitiveType, debugTag);
    }
    // Fast path for sculpt strokes. Topology and vertex count must not change.
    bool UpdateDeformedVertices(const std::vector<Vertex>& vertices);

    bool IsValid() const
    {
        return m_VAO != 0 &&
            m_VBO != 0 &&
            m_VertexCount > 0;
    }

    bool HasCpuGeometry() const
    {
        return m_VertexCount > 0 && !m_Vertices.empty();
    }

    // Libera a cópia de geometria em CPU mantendo o VBO na GPU. Usado apenas
    // quando a malha é puramente render-only (sem física/edição/picking) para
    // reduzir a RAM em cenas com muitos assets. Irreversível para a instância
    // atual; Create()/UpdateVertices() reconstroem a geometria.
    bool ReleaseCpuGeometry();

    bool IsCpuGeometryReleased() const { return m_CpuGeometryReleased; }

    unsigned int GetVertexCount() const
    {
        return m_VertexCount;
    }

    uint64_t GetRevision() const
    {
        return m_Revision;
    }

    float GetBoundingRadius() const
    {
        return m_BoundingRadius;
    }

    glm::vec3 GetBoundingCenter() const
    {
        return m_BoundingCenter;
    }

    glm::vec3 GetBoundingHalfExtents() const
    {
        return m_BoundingHalfExtents;
    }

private:
    unsigned int m_VAO;
    unsigned int m_VBO;
    // Vértices do LOD 0 (malha original). É o que Draw()/GetVertexCount()
    // reportam; os níveis de LOD adicionais não entram nesta contagem.
    unsigned int m_VertexCount;
    // Total de vértices efetivamente no VBO (LOD 0 + níveis de LOD extras).
    unsigned int m_UploadedVertexCount = 0;

    // Buffer de matrizes por instância (mat4), criado sob demanda em
    // DrawInstanced. Capacidade em bytes medida em mat4 para evitar
    // realloc a cada frame.
    unsigned int m_InstanceVBO = 0;
    size_t m_InstanceBufferCapacity = 0;

    unsigned int m_PrimitiveType;
    std::vector<Vertex> m_Vertices;
    bool m_CpuGeometryReleased = false;
    float m_BoundingRadius = 0.0f;
    glm::vec3 m_BoundingCenter{ 0.0f };
    glm::vec3 m_BoundingHalfExtents{ 0.5f };
    uint64_t m_Revision = 0;
    mutable uint64_t m_FaceRangesRevision = ~uint64_t{ 0 };
    mutable std::vector<FaceRange> m_FaceRanges;
    // Bytes do VBO já reportados ao GpuMemoryTracker (evita contagem dupla
    // em rebuild/move).
    size_t m_RegisteredGpuBytes = 0;
    void SyncGpuMemoryRegistration();

    // Níveis de detalhe. LOD 0 é a malha original (já no VBO). Os níveis
    // adicionais são concatenados no mesmo VBO após o LOD 0.
    std::vector<LodLevel> m_LodLevels;
};
