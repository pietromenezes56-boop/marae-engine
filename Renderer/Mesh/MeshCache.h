#pragma once

#include "Mesh.h"
#include <memory>
#include <string>
#include <unordered_map>

class MeshCache
{
public:
    static std::shared_ptr<Mesh> GetCube();
    // Quad imutável compartilhado por sprites 2D; o Modelador usa copy-on-write.
    static std::shared_ptr<Mesh> GetQuad();
    static std::shared_ptr<Mesh> GetSphere();
    static std::shared_ptr<Mesh> GetCylinder();
    static std::shared_ptr<Mesh> GetCone();

    // Retorna o cubo compartilhado do cache. Vários cubos default apontam
    // para a mesma malha, o que permite desenhá-los em uma única chamada
    // instanciada. Como a posse deixa de ser exclusiva, todo caminho de
    // edição precisa chamar EnsureUniqueMesh antes de alterar os vértices.
    static std::shared_ptr<Mesh> CreateCubeInstance();

    // Garante posse exclusiva da malha antes de editá-la. Malhas
    // compartilhadas (cubo/quad padrão, assets em cache) são clonadas para
    // que a edição não se propague às demais entidades.
    static void EnsureUniqueMesh(std::shared_ptr<Mesh>& mesh);

    static std::shared_ptr<Mesh> Load(const std::string& path);

    // Remove uma entrada regravada pelo Modelador para que o próximo Load
    // leia o arquivo atualizado, inclusive ao reabrir a cena na mesma sessão.
    static void Invalidate(const std::string& path);

    static void Clear();

private:
    static std::string NormalizePath(const std::string& path);

    // Cache entries do not own imported geometry; scene entities/prefabs keep
    // shared ownership while a mesh is actually in use.
    static std::unordered_map<std::string, std::weak_ptr<Mesh>> s_Meshes;
    static std::shared_ptr<Mesh> s_QuadMesh;
};
