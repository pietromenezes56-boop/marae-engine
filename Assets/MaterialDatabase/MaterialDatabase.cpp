#include "MaterialDatabase.h"
#include <filesystem>
#include <iostream>
#include "../../Engine/Renderer/Material/MaterialSerializer.h"

std::vector<Material> MaterialDatabase::s_Materials;

void MaterialDatabase::Initialize()
{
}


std::vector<Material>& MaterialDatabase::GetMaterials()
{
    return s_Materials;
}

void MaterialDatabase::ScanMaterials()
{
    ApplyScanSnapshot(BuildScanSnapshot(std::filesystem::current_path()));
}

std::vector<Material> MaterialDatabase::BuildScanSnapshot(
    const std::filesystem::path& projectRoot,
    const std::function<bool()>& keepGoing)
{
    std::vector<Material> scanned;
    const std::filesystem::path folder = projectRoot / "Assets" / "Materials";
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error) || error)
        return scanned;

    std::filesystem::directory_iterator it(folder,
        std::filesystem::directory_options::skip_permission_denied, error), end;
    for (; !error && it != end; it.increment(error))
    {
        if (keepGoing && !keepGoing()) break;
        const auto& file = *it;
        if (file.path().extension() == ".mat" || file.path().extension() == ".material")
        {
            Material material =
                MaterialSerializer::Load(
                    file.path().string()
                );

            if (material.GUID.empty())
            {
                continue;
            }

            scanned.push_back(std::move(material));
        }
    }
    return scanned;
}

void MaterialDatabase::ApplyScanSnapshot(std::vector<Material>&& materials)
{
    s_Materials = std::move(materials);
}

void MaterialDatabase::RegisterMaterial(
    const Material& material
)
{
    if (material.GUID.empty())
    {
        return;
    }

    for (auto& existing : s_Materials)
    {
        if (existing.GUID == material.GUID)
        {
            existing = material;
            return;
        }
    }

    s_Materials.push_back(material);
}

Material* MaterialDatabase::GetMaterialByGUID(
    const std::string& guid
)
{
    if (guid.empty())
    {
        return nullptr;
    }

    for (auto& material : s_Materials)
    {
        if (material.GUID == guid)
        {
            return &material;
        }
    }

    return nullptr;
}

Material* MaterialDatabase::GetMaterialByName(
    const std::string& name
)
{
    for (auto& material : s_Materials)
    {
        if (material.Name == name)
        {
            return &material;
        }
    }

    return nullptr;
}
