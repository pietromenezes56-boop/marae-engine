#pragma once

#include <vector>
#include <filesystem>
#include <functional>
#include "../../Engine/Renderer/Material/Material.h"

class MaterialDatabase
{
public:

    static void Initialize();

    static void ScanMaterials();
    static std::vector<Material> BuildScanSnapshot(
        const std::filesystem::path& projectRoot,
        const std::function<bool()>& keepGoing = {});
    static void ApplyScanSnapshot(std::vector<Material>&& materials);

    static void RegisterMaterial(
        const Material& material
    );

    static std::vector<Material>& GetMaterials();

    static Material* GetMaterialByGUID(
        const std::string& guid
    );

    static Material* GetMaterialByName(
        const std::string& name
    );

private:

    static std::vector<Material> s_Materials;
};
