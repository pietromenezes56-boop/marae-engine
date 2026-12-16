#pragma once

#include <cstddef>
#include <glm/glm.hpp>
#include <vector>

struct Vertex;

// Occlusion culling por software (buffer de profundidade reduzido em CPU).
//
// Escolha de projeto (leveza):
//  - CPU: nenhuma leitura de profundidade da GPU (evita stalls/sync de driver);
//         a rasterização dos oclusores é paralelizada pelo JobSystem.
//  - RAM: um buffer de profundidade persistente e reutilizado a cada frame
//         (não realoca por quadro); buffers por thread só enquanto o pool existir.
//  - Armazenamento: nenhum dado novo em disco; usa apenas as malhas já carregadas.
//
// O teste é conservador: uma esfera só é considerada ocluída quando todos os
// pontos amostrados da sua pegada em tela estão comprovadamente atrás de um
// oclusor. Em dúvida, o objeto é mantido visível, preservando o realismo.
class OcclusionCuller
{
public:
    void SetEnabled(bool enabled) { m_Enabled = enabled; }
    bool IsEnabled() const { return m_Enabled; }

    // Resolução do buffer de profundidade interno (baixa resolução de propósito).
    void SetResolution(int width, int height);

    // Inicia o frame: guarda a matriz de visão-projeção e zera a lista de triângulos.
    void BeginFrame(const glm::mat4& viewProjection);

    // Projeta uma malha como oclusor. Vértices em espaço local; convertidos para
    // tela por 'model'. 'maxTriangles' limita o custo por oclusor.
    void AddOccluderMesh(const std::vector<Vertex>& vertices, const glm::mat4& model,
                         size_t maxTriangles);

    // Rasteriza em paralelo e mescla os buffers. Chamar após os AddOccluderMesh.
    void EndOccluders();

    // Teste conservador: true se a esfera está totalmente escondida.
    bool IsSphereOccluded(const glm::vec3& center, float radius) const;

    bool HasOccluders() const { return m_TriangleCount > 0; }
    unsigned int GetRasterizedTriangles() const { return m_TriangleCount; }
    int GetWidth() const { return m_Width; }
    int GetHeight() const { return m_Height; }

    static int RunRegressionTests();

private:
    struct ScreenTriangle
    {
        // Coordenadas de tela (pixels) e termos de profundidade por vértice.
        float x[3];
        float y[3];
        float depthNum[3];   // ndcZ / w
        float depthDen[3];   // 1 / w
        float minX;
        float minY;
        float maxX;
        float maxY;
    };

    void EnsureBuffers();
    void RasterizeTriangle(const ScreenTriangle& tri, std::vector<float>& target) const;

    bool m_Enabled = true;
    int m_Width = 192;
    int m_Height = 108;

    glm::mat4 m_ViewProjection{ 1.0f };
    std::vector<float> m_Depth;                 // profundidade mesclada (1.0 = livre)
    std::vector<std::vector<float>> m_ThreadDepth;
    std::vector<ScreenTriangle> m_Triangles;
    unsigned int m_TriangleCount = 0;
};
