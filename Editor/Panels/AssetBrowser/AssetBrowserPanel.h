#pragma once

#include <filesystem>
#include <memory>
#include "../../../Assets/AssetDatabase/AssetDatabase.h"

class Application;
struct AssetRefreshTask;

class AssetBrowserPanel
{
public:

    AssetBrowserPanel();
    ~AssetBrowserPanel();

    void Draw(
        Application& app
    );

    const AssetInfo* GetSelectedAsset() const;

private:

    const AssetInfo* m_SelectedAsset = nullptr;

    std::filesystem::path m_CurrentPath;
    std::string m_ProjectRoot;
    std::unique_ptr<AssetRefreshTask> m_RefreshTask;
};
