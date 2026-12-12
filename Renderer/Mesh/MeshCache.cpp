#include "MeshCache.h"
#include "../../Renderer/MeshFactory/MeshFactory.h"
#include "../../Engine/Assets/ModelImporter/ModelImporter.h"
#include <glad/glad.h>

#include <filesystem>
#include <iostream>
#include <utility>


static std::shared_ptr<Mesh> s_CubeMesh = nullptr;
std::shared_ptr<Mesh> MeshCache::s_QuadMesh = nullptr;
static std::shared_ptr<Mesh> s_SphereMesh = nullptr;
static std::shared_ptr<Mesh> s_CylinderMesh = nullptr;
static std::shared_ptr<Mesh> s_ConeMesh = nullptr;

std::unordered_map<std::string, std::weak_ptr<Mesh>> MeshCache::s_Meshes;

std::string MeshCache::NormalizePath(const std::string& path)
{
    std::filesystem::path filesystemPath(path);
    std::error_code error;

    std::filesystem::path normalized =
        std::filesystem::weakly_canonical(filesystemPath, error);

    if (error)
        normalized = filesystemPath.lexically_normal();

    return normalized.generic_string();
}

std::shared_ptr<Mesh> MeshCache::GetCube()
{
    if (!s_CubeMesh)
    {
        s_CubeMesh = std::make_shared<Mesh>();
        s_CubeMesh->Create(
            MeshFactory::CreateCube(),
            GL_TRIANGLES,
            "MeshCache::Cube"
        );
    }

    return s_CubeMesh;
}

std::shared_ptr<Mesh> MeshCache::GetQuad()
{
    if (!s_QuadMesh)
    {
        s_QuadMesh = std::make_shared<Mesh>();
        s_QuadMesh->Create(
            MeshFactory::CreateQuad(), GL_TRIANGLES, "MeshCache::Shared2DQuad");
    }
    return s_QuadMesh;
}

std::shared_ptr<Mesh> MeshCache::GetSphere()
{
    if (!s_SphereMesh)
    {
        s_SphereMesh = std::make_shared<Mesh>();
        s_SphereMesh->Create(
            MeshFactory::CreateSphere(32, 24), GL_TRIANGLES, "MeshCache::Sphere");
    }
    return s_SphereMesh;
}

std::shared_ptr<Mesh> MeshCache::GetCylinder()
{
    if (!s_CylinderMesh)
    {
        s_CylinderMesh = std::make_shared<Mesh>();
        s_CylinderMesh->Create(
            MeshFactory::CreateCylinder(32, 1.0f), GL_TRIANGLES, "MeshCache::Cylinder");
    }
    return s_CylinderMesh;
}

std::shared_ptr<Mesh> MeshCache::GetCone()
{
    if (!s_ConeMesh)
    {
        s_ConeMesh = std::make_shared<Mesh>();
        s_ConeMesh->Create(
            MeshFactory::CreateCone(32, 1.0f), GL_TRIANGLES, "MeshCache::Cone");
    }
    return s_ConeMesh;
}

std::shared_ptr<Mesh> MeshCache::CreateCubeInstance()
{
    // O cubo default é compartilhado para que a cena possa desenhá-lo de
    // forma instanciada. Edições de geometria passam por EnsureUniqueMesh.
    return GetCube();
}

void MeshCache::EnsureUniqueMesh(std::shared_ptr<Mesh>& mesh)
{
    if (!mesh || mesh.use_count() <= 1)
        return;

    auto unique = std::make_shared<Mesh>();
    unique->Create(mesh->GetVertices(), mesh->GetPrimitiveType(), "MeshCache::CopyOnWrite");
    mesh = std::move(unique);
}

std::shared_ptr<Mesh> MeshCache::Load(const std::string& path)
{
    const std::string key = NormalizePath(path);

    auto found = s_Meshes.find(key);
    if (found != s_Meshes.end())
    {
        if (auto cached = found->second.lock())
            return cached;
        s_Meshes.erase(found);
    }

    // Expired entries otherwise leave path strings behind as projects/assets
    // are opened and removed repeatedly in the same editor session.
    static size_t loadsSincePrune = 0;
    if ((++loadsSincePrune & 63u) == 0u)
    {
        for (auto it = s_Meshes.begin(); it != s_Meshes.end();)
        {
            if (it->second.expired())
                it = s_Meshes.erase(it);
            else
                ++it;
        }
    }

    auto mesh = ModelImporter::LoadMesh(path);
    if (!mesh || !mesh->IsValid())
        return nullptr;

    s_Meshes[key] = mesh;
    return mesh;
}

void MeshCache::Invalidate(const std::string& path)
{
    s_Meshes.erase(NormalizePath(path));
}

void MeshCache::Clear()
{
    s_Meshes.clear();
    s_CubeMesh = nullptr;
    s_QuadMesh = nullptr;
    s_SphereMesh = nullptr;
    s_CylinderMesh = nullptr;
    s_ConeMesh = nullptr;
}
