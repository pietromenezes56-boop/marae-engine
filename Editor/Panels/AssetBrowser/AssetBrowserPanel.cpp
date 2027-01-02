#include "../../../Engine/Localization/Localization.h"
#include "AssetBrowserPanel.h"
#include "../../../Engine/Localization/Localization.h"
#include "../../../Core/Application.h"
#include "../../../Scene/Entity/Entity.h"
#include "../../Thumbnails/ThumbnailManager.h"
#include "../../UI/EditorIcons.h"
#include "../../../Assets/AssetDatabase/AssetDatabase.h"
#include "../../../Assets/MaterialDatabase/MaterialDatabase.h"
#include "../../../Engine/Assets/GUID/GUID.h"
#include "../../../Engine/Assets/ModelImporter/ModelImporter.h"
#include "../../../Engine/Audio/Clip/AudioAssetLibrary.h"
#include "../../../Engine/Audio/Clip/AudioClip.h"
#include "../../../Engine/Renderer/Material/MaterialSerializer.h"
#include "../../../Core/Diagnostics/DiagnosticLog.h"
#include <imgui.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <vector>
#ifndef _WIN32
#include "../../../Platform/Linux/FileDialogs.h"
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define GUID Windows_SDK_GUID
#include <windows.h>
#include <commdlg.h>
#undef GUID
#endif

namespace fs = std::filesystem;

struct AssetRefreshTask
{
    std::atomic<bool> CancelRequested{ false };
    std::atomic<bool> IndexReady{ false };
    std::atomic<bool> AudioReady{ false };
    std::atomic<bool> Failed{ false };
    std::atomic<bool> ImportReady{ false };
    std::atomic<bool> ImportSucceeded{ false };
    std::atomic<uintmax_t> ImportBytes{ 0 };
    uintmax_t ImportTotalBytes = 0;
    std::atomic<int> Stage{ 0 }; // 0 walking, 1 indexing, 2 audio, 3 complete
    std::atomic<size_t> Visited{ 0 };
    std::atomic<size_t> Processed{ 0 };
    std::atomic<float> Progress{ 0.0f };
    std::string Root;
    std::string Error;
    fs::path ImportSource;
    fs::path ImportDestination;
    fs::path ImportTemporary;
    std::thread Worker;
    AssetScanSnapshot Assets;
    std::vector<Material> Materials;
    std::vector<fs::path> Folders;
    std::vector<std::shared_ptr<AudioClip>> Audio;
};

namespace
{
    enum class AssetFilter
    {
        All = 0,
        Texture,
        Mesh3D,
        Mesh2D,
        Material,
        Audio,
        Scene,
        Prefab,
        Script
    };

    const char* FilterName(AssetFilter filter)
    {
        switch (filter)
        {
        case AssetFilter::Texture: return "Texturas";
        case AssetFilter::Mesh3D: return "Modelos 3D";
        case AssetFilter::Mesh2D: return "Meshes 2D";
        case AssetFilter::Material: return "Materiais";
        case AssetFilter::Audio: return "Sons";
        case AssetFilter::Scene: return "Cenas";
        case AssetFilter::Prefab: return "Prefabs";
        case AssetFilter::Script: return "Scripts";
        default: return "Todos";
        }
    }

    std::string LowerExtension(const fs::path& path);

    bool HasExtension(const std::string& path, std::string_view extension)
    {
        const size_t dot = path.find_last_of('.');
        if (dot == std::string::npos || path.size() - dot != extension.size())
            return false;
        for (size_t i = 0; i < extension.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(path[dot + i])) != extension[i])
                return false;
        return true;
    }

    bool MatchesFilter(const AssetInfo& asset, AssetFilter filter)
    {
        if (filter == AssetFilter::All)
            return true;
        if (filter == AssetFilter::Mesh3D)
        {
            return asset.Type == AssetType::Mesh && !HasExtension(asset.Path, ".mesh2d");
        }
        if (filter == AssetFilter::Mesh2D)
        {
            return asset.Type == AssetType::Mesh && HasExtension(asset.Path, ".mesh2d");
        }
        switch (filter)
        {
        case AssetFilter::Texture: return asset.Type == AssetType::Texture;
        case AssetFilter::Material: return asset.Type == AssetType::Material;
        case AssetFilter::Audio: return asset.Type == AssetType::Audio;
        case AssetFilter::Scene: return asset.Type == AssetType::Scene;
        case AssetFilter::Prefab: return asset.Type == AssetType::Prefab;
        case AssetFilter::Script: return asset.Type == AssetType::Script;
        default: return false;
        }
    }

    std::string LowerExtension(const fs::path& path)
    {
        std::string extension = path.extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return extension;
    }

    const char* AssetTypeLabel(const AssetInfo& asset)
    {
        if (asset.Type == AssetType::Mesh)
            return HasExtension(asset.Path, ".mesh2d") ? "Meshes 2D" : "Modelo 3D";
        switch (asset.Type)
        {
        case AssetType::Texture: return "Textura";
        case AssetType::Material: return "Material";
        case AssetType::Audio: return "Som";
        case AssetType::Scene: return "Cena";
        case AssetType::Prefab: return "Prefab";
        case AssetType::Script: return "Script";
        default: return "Arquivo";
        }
    }

    fs::path ImportFolder(AssetFilter filter, const fs::path& projectRoot, const fs::path& source)
    {
        std::string folder;
        switch (filter)
        {
        case AssetFilter::Texture: folder = "Textures"; break;
        case AssetFilter::Mesh2D: folder = "Meshes2D"; break;
        case AssetFilter::Mesh3D: folder = "Models"; break;
        case AssetFilter::Material: folder = "Materials"; break;
        case AssetFilter::Audio: folder = "Audio"; break;
        case AssetFilter::Scene: folder = "Scenes"; break;
        case AssetFilter::Prefab: folder = "Prefabs"; break;
        case AssetFilter::Script: folder = "Scripts"; break;
        default:
        {
            const std::string ext = LowerExtension(source);
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".tga" || ext == ".hdr" || ext == ".dds" || ext == ".webp") folder = "Textures";
            else if (ext == ".mesh2d") folder = "Meshes2D";
            else if (ext == ".obj" || ext == ".fbx" || ext == ".gltf" || ext == ".glb") folder = "Models";
            else if (ext == ".mat" || ext == ".material") folder = "Materials";
            else if (ext == ".wav" || ext == ".mp3" || ext == ".ogg" || ext == ".flac") folder = "Audio";
            else if (ext == ".scene") folder = "Scenes";
            else if (ext == ".prefab") folder = "Prefabs";
            else folder = "Imported";
            break;
        }
        }
        return projectRoot / "Assets" / folder;
    }

    struct AssetImportRequest
    {
        fs::path Source;
        fs::path Destination;
    };

    bool ChooseAssetImport(AssetFilter filter, const std::string& projectRoot,
                           AssetImportRequest& request, std::string* errorMessage = nullptr)
    {
        const fs::path root = projectRoot.empty() ? fs::current_path() : fs::path(projectRoot);
        std::string filename;
#ifdef _WIN32
        const char* dialogFilter =
            "Todos suportados\0*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.hdr;*.dds;*.webp;*.obj;*.fbx;*.gltf;*.glb;*.mesh2d;*.mat;*.material;*.wav;*.mp3;*.ogg;*.flac;*.scene;*.prefab;*.cs;*.liodas;*.lua;*.py\0"
            "Todos os arquivos\0*.*\0\0";
        switch (filter)
        {
        case AssetFilter::Texture: dialogFilter = "Texturas\0*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.hdr;*.dds;*.webp\0\0"; break;
        case AssetFilter::Mesh3D: dialogFilter = "Modelos 3D\0*.obj;*.fbx;*.gltf;*.glb\0\0"; break;
        case AssetFilter::Mesh2D: dialogFilter = "Meshes 2D Marae\0*.mesh2d\0\0"; break;
        case AssetFilter::Material: dialogFilter = "Materiais\0*.mat;*.material\0\0"; break;
        case AssetFilter::Audio: dialogFilter = "Áudio\0*.wav;*.mp3;*.ogg;*.flac\0\0"; break;
        case AssetFilter::Scene: dialogFilter = "Cenas\0*.scene\0\0"; break;
        case AssetFilter::Prefab: dialogFilter = "Prefabs\0*.prefab\0\0"; break;
        case AssetFilter::Script: dialogFilter = "Scripts\0*.cs;*.liodas;*.lua;*.py\0\0"; break;
        default: break;
        }

        char selectedFile[32768] = {};
        OPENFILENAMEA dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.lpstrFilter = dialogFilter;
        dialog.lpstrFile = selectedFile;
        dialog.nMaxFile = static_cast<DWORD>(sizeof(selectedFile));
        dialog.lpstrTitle = "Importar asset para a categoria selecionada";
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
        if (!GetOpenFileNameA(&dialog)) return false;
        filename = selectedFile;
#else
        const char* patterns = "*";
        switch (filter)
        {
        case AssetFilter::Texture: patterns = "*.png *.jpg *.jpeg *.bmp *.tga *.hdr *.dds *.webp"; break;
        case AssetFilter::Mesh3D: patterns = "*.obj *.fbx *.gltf *.glb"; break;
        case AssetFilter::Mesh2D: patterns = "*.mesh2d"; break;
        case AssetFilter::Material: patterns = "*.mat *.material"; break;
        case AssetFilter::Audio: patterns = "*.wav *.mp3 *.ogg *.flac"; break;
        case AssetFilter::Scene: patterns = "*.scene"; break;
        case AssetFilter::Prefab: patterns = "*.prefab"; break;
        case AssetFilter::Script: patterns = "*.cs *.liodas *.lua *.py"; break;
        default: patterns = "*.png *.jpg *.jpeg *.bmp *.tga *.hdr *.dds *.webp *.obj *.fbx *.gltf *.glb *.mesh2d *.mat *.material *.wav *.mp3 *.ogg *.flac *.scene *.prefab *.cs *.liodas *.lua *.py"; break;
        }
        filename = MaraeLinux::SelectFile("Import asset", patterns,
            (root / "Assets").string());
#endif
        if (filename.empty()) return false;
        const fs::path source(filename);
        const fs::path destinationFolder = ImportFolder(filter, root, source);
        std::error_code error;
        fs::create_directories(destinationFolder, error);
        if (error)
        {
            if (errorMessage) *errorMessage = error.message();
            return false;
        }
        fs::path destination = destinationFolder / source.filename();
        int suffix = 1;
        while (fs::exists(destination))
            destination = destinationFolder / (source.stem().string() + "_" + std::to_string(suffix++) + source.extension().string());
        request.Source = source;
        request.Destination = destination;
        return true;
    }

    bool ContainsInsensitive(std::string_view value, std::string_view lowerQuery)
    {
        if (lowerQuery.empty())
            return true;
        if (lowerQuery.size() > value.size())
            return false;

        for (size_t start = 0; start <= value.size() - lowerQuery.size(); ++start)
        {
            size_t i = 0;
            for (; i < lowerQuery.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(value[start + i])) != lowerQuery[i])
                    break;
            if (i == lowerQuery.size())
                return true;
        }
        return false;
    }

    const char* AssetIcon(AssetType type)
    {
        switch (type)
        {
        case AssetType::Texture: return "IMG";
        case AssetType::Mesh: return "MESH";
        case AssetType::Material: return "MAT";
        case AssetType::Audio: return "SND";
        case AssetType::Scene: return "SCN";
        case AssetType::Prefab: return "PFB";
        case AssetType::Script: return "CS";
        default: return "FILE";
        }
    }

    void DrawAssetDetails(Application& app, const AssetInfo* asset)
    {
        if (!asset)
            return;

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.45f, 0.80f, 1.0f, 1.0f), "Selected asset");
        ImGui::Text(UI("Nome: %s"), asset->Name.c_str());
        ImGui::Text(UI("Tipo: %s"), AssetTypeLabel(*asset));
        ImGui::TextWrapped(UI("Caminho: %s"), asset->Path.c_str());
        ImGui::Text(UI("Tamanho: %llu bytes"),
                    static_cast<unsigned long long>(asset->FileSize));
        ImGui::Text(UI("Dependências: %zu"), asset->Dependencies.size());
        if (!asset->GUID.empty())
            ImGui::TextWrapped(UI("GUID: %s"), asset->GUID.c_str());

        if (app.GetWindow().GetGraphicsAPI() == GraphicsAPI::OpenGL &&
            (asset->Type == AssetType::Texture || asset->Type == AssetType::Mesh ||
             asset->Type == AssetType::Material))
        {
            const GLuint preview = ThumbnailManager::GetAssetThumbnail(*asset);
            if (preview)
            {
                ImGui::SeparatorText("Preview");
                ImGui::Image((ImTextureID)(intptr_t)preview, ImVec2(144, 144), ImVec2(0, 1), ImVec2(1, 0));
            }
        }

        if (asset->Type == AssetType::Material)
        {
            Material* material = MaterialDatabase::GetMaterialByGUID(asset->GUID);
            if (!material)
                material = MaterialDatabase::GetMaterialByName(asset->Name);
            if (material)
            {
                ImGui::Separator();
                ImGui::Text(UI("Material nativo"));
                ImGui::Text(UI("Shader/Tipo: %d"), static_cast<int>(material->Type));
                ImGui::ColorButton("##AssetMaterialColor", ImVec4(
                    material->Color[0], material->Color[1], material->Color[2], material->Color[3]),
                    ImGuiColorEditFlags_NoTooltip, ImVec2(34.0f, 20.0f));
                ImGui::SameLine();
                ImGui::Text(UI("Cor base"));
                if (!material->TexturePath.empty())
                    ImGui::TextWrapped(UI("Textura: %s"), material->TexturePath.c_str());
            }
        }
        else if (asset->Type == AssetType::Audio)
        {
            auto clip = AudioAssetLibrary::Get().FindByPath(asset->Path);
            if (clip)
            {
                const auto& meta = clip->GetMetadata();
                ImGui::Separator();
                ImGui::Text(UI("Som nativo"));
                ImGui::Text(UI("Formato: %s | %.2f s"), AudioClip::FormatName(meta.Format), meta.DurationSeconds);
                ImGui::Text(UI("Canais: %u | Sample rate: %u Hz"), meta.Channels, meta.SampleRate);
            }
            if (ImGui::Button(UI("Reproduzir preview##AssetAudioPreview")))
                app.GetAudioSystem().PlayPreviewClip(asset->Path);
            ImGui::SameLine();
            if (ImGui::Button(UI("Parar##AssetAudioStop")))
                app.StopAudioPreview();
        }
    }
}

AssetBrowserPanel::AssetBrowserPanel() = default;

AssetBrowserPanel::~AssetBrowserPanel()
{
    if (m_RefreshTask)
    {
        m_RefreshTask->CancelRequested.store(true, std::memory_order_relaxed);
        if (m_RefreshTask->Worker.joinable())
            m_RefreshTask->Worker.join();
    }
}

void AssetBrowserPanel::Draw(Application& app)
{
    std::string title = std::string(L("panel.assets")) + "###Assets";
    ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoCollapse);

    static AssetFilter filter = AssetFilter::All;
    static char searchBuffer[128] = {};
    static std::string scannedProjectRoot;
    static bool refreshRequested = false;
    static bool validateRequested = false;
    static bool includeSubfolders = false;
    static float thumbnailSize = 112.0f;
    static std::vector<fs::path> folderCache;
    static std::map<fs::path, std::vector<fs::path>> folderChildren;
    static std::string actionMessage;
    static bool actionMessageIsError = false;

    const std::string projectRoot = app.GetProjectConfig().ProjectPath;
    if (m_ProjectRoot != projectRoot)
    {
        if (m_RefreshTask)
        {
            m_RefreshTask->CancelRequested.store(true, std::memory_order_relaxed);
            if (m_RefreshTask->Worker.joinable())
                m_RefreshTask->Worker.join();
            m_RefreshTask.reset();
        }
        m_ProjectRoot = projectRoot;
        m_CurrentPath.clear();
        m_SelectedAsset = nullptr;
        app.SetSelectedAsset(nullptr);
        actionMessage.clear();
        actionMessageIsError = false;
    }
    bool createCSharpScript = false;
    bool createLiodasScript = false;
    bool createMaterial = false;

    if (m_RefreshTask) ImGui::BeginDisabled();
    const bool importClicked = ImGui::Button(UI("Import##AssetImport"));
    if (m_RefreshTask) ImGui::EndDisabled();
    if (importClicked)
    {
        std::string importError;
        AssetImportRequest request;
        if (ChooseAssetImport(filter, projectRoot, request, &importError))
        {
            auto task = std::make_unique<AssetRefreshTask>();
            task->Root = projectRoot;
            task->Stage.store(4, std::memory_order_relaxed);
            task->ImportSource = request.Source;
            task->ImportDestination = request.Destination;
            task->ImportTemporary = request.Destination.string() +
                ".marae-importing-" + GUID::Generate();
            std::error_code sizeError;
            task->ImportTotalBytes = fs::file_size(request.Source, sizeError);
            AssetRefreshTask* rawTask = task.get();
            task->Worker = std::thread([rawTask]()
            {
                const fs::path temporaryPath = rawTask->ImportTemporary;
                try
                {
                    std::ifstream input(rawTask->ImportSource, std::ios::binary);
                    std::ofstream output(temporaryPath, std::ios::binary | std::ios::trunc);
                    if (!input || !output)
                        throw std::runtime_error("Could not open the source or temporary destination.");

                    std::vector<char> buffer(1024 * 1024);
                    while (input && !rawTask->CancelRequested.load(std::memory_order_relaxed))
                    {
                        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
                        const std::streamsize count = input.gcount();
                        if (count > 0)
                        {
                            output.write(buffer.data(), count);
                            if (!output) throw std::runtime_error("Could not write the imported file.");
                            const uintmax_t copied = rawTask->ImportBytes.fetch_add(
                                static_cast<uintmax_t>(count), std::memory_order_relaxed) +
                                static_cast<uintmax_t>(count);
                            rawTask->Progress.store(rawTask->ImportTotalBytes == 0 ? 0.0f
                                : std::min(1.0f, static_cast<float>(copied) /
                                    static_cast<float>(rawTask->ImportTotalBytes)),
                                std::memory_order_relaxed);
                        }
                    }
                    output.flush();
                    if (!output) throw std::runtime_error("Could not finish writing the imported file.");
                    output.close();
                    if (rawTask->CancelRequested.load(std::memory_order_relaxed))
                    {
                        std::error_code removeError;
                        fs::remove(temporaryPath, removeError);
                    }
                    else
                    {
                        std::error_code moveError;
                        fs::rename(temporaryPath, rawTask->ImportDestination, moveError);
                        if (moveError) throw std::system_error(moveError, "Could not publish imported file");
                        rawTask->ImportSucceeded.store(true, std::memory_order_relaxed);
                    }
                }
                catch (const std::exception& error)
                {
                    rawTask->Error = error.what();
                    rawTask->Failed.store(true, std::memory_order_relaxed);
                    std::error_code removeError;
                    fs::remove(temporaryPath, removeError);
                }
                rawTask->ImportReady.store(true, std::memory_order_release);
            });
            m_RefreshTask = std::move(task);
            actionMessage = UI("Import started. You can cancel it while it is copying.");
            actionMessageIsError = false;
        }
        else if (!importError.empty())
        {
            actionMessage = UI("Could not import this asset.");
            actionMessage += " ";
            actionMessage += importError;
            actionMessageIsError = true;
        }
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(UI("Import a file into Assets/%s, based on the selected category."), FilterName(filter));
    ImGui::SameLine();
    if (ImGui::BeginMenu("+ Add##AssetActions"))
    {
        createCSharpScript = ImGui::MenuItem(UI("C# Script"));
        createLiodasScript = ImGui::MenuItem(UI("Liodas Script"));
        createMaterial = ImGui::MenuItem(UI("Material"));
        ImGui::Separator();
        if (ImGui::MenuItem(UI("Refresh library"))) refreshRequested = true;
        if (ImGui::MenuItem(UI("Validate assets"))) validateRequested = true;
        ImGui::Separator();
        ImGui::MenuItem(UI("Include subfolders"), nullptr, &includeSubfolders);
        ImGui::EndMenu();
    }

    ImGui::SameLine();
    if (m_RefreshTask)
    {
        if (ImGui::SmallButton(UI("Cancel##AssetRefresh")))
            m_RefreshTask->CancelRequested.store(true, std::memory_order_relaxed);
    }
    else if (ImGui::SmallButton(UI("Refresh##AssetRefresh")))
        refreshRequested = true;
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(UI("Rescan project assets and rebuild the folder tree."));
    ImGui::SameLine();
    if (ImGui::SmallButton("View##AssetViewOptions"))
        ImGui::OpenPopup("##AssetViewOptionsPopup");
    if (ImGui::BeginPopup("##AssetViewOptionsPopup"))
    {
        ImGui::TextUnformatted("Thumbnail size");
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderFloat("##AssetThumbnailSize", &thumbnailSize, 72.0f, 160.0f, "%.0f px");
        ImGui::EndPopup();
    }

    if (createCSharpScript)
    {
        const fs::path scriptFolder = projectRoot.empty()
            ? fs::path("Assets") / "Scripts"
            : fs::path(projectRoot) / "Assets" / "Scripts";
        std::error_code createError;
        fs::create_directories(scriptFolder, createError);
        if (!createError)
        {
            std::string className = "CarController";
            fs::path scriptPath = scriptFolder / (className + ".cs");
            for (int suffix = 1; fs::exists(scriptPath); ++suffix)
            {
                className = "CarController_" + std::to_string(suffix);
                scriptPath = scriptFolder / (className + ".cs");
            }

            std::ofstream scriptFile(scriptPath, std::ios::binary);
            if (!scriptFile)
                createError = std::make_error_code(std::errc::io_error);
            else
            {
                scriptFile << "using MaraeEngine;\n\n"
                    << "// Anexe este script ao chassi. W/S aceleram e freiam; A/D viram.\n"
                    << "public sealed class " << className << " : ScriptBehaviour\n"
                    << "{\n"
                    << "    public float Speed = 8f;\n"
                    << "    public float TurnSpeed = 90f;\n\n"
                    << "    public override void OnUpdate(float deltaTime)\n"
                    << "    {\n"
                    << "        if (transform is null) return;\n"
                    << "        float throttle = 0f;\n"
                    << "        if (Input.IsKeyDown(KeyCode.W)) throttle += 1f;\n"
                    << "        if (Input.IsKeyDown(KeyCode.S)) throttle -= 1f;\n"
                    << "        float steering = 0f;\n"
                    << "        if (Input.IsKeyDown(KeyCode.A)) steering -= 1f;\n"
                    << "        if (Input.IsKeyDown(KeyCode.D)) steering += 1f;\n\n"
                    << "        if (throttle != 0f)\n"
                    << "            transform.Translate(0f, 0f, throttle * Speed * deltaTime, Space.Self);\n"
                    << "        if (steering != 0f)\n"
                    << "            transform.Rotate(0f, steering * TurnSpeed * deltaTime, 0f, Space.World);\n"
                    << "    }\n"
                    << "}\n";
                scriptFile.flush();
                if (!scriptFile)
                    createError = std::make_error_code(std::errc::io_error);
                scriptFile.close();
                if (scriptFile.fail() && !createError)
                    createError = std::make_error_code(std::errc::io_error);
                if (!createError)
                {
                    refreshRequested = true;
                    const fs::path projectPath = projectRoot.empty()
                        ? fs::current_path() : fs::path(projectRoot);
                    const fs::path relativePath = scriptPath.lexically_relative(projectPath);
                    app.OpenScriptInInternalEditor(relativePath.empty()
                        ? fs::absolute(scriptPath).string() : relativePath.generic_string());
                    actionMessage = UI("C# script saved and opened in the internal editor.");
                    actionMessageIsError = false;
                }
            }
        }
        if (createError)
        {
            actionMessage = UI("Could not create or save the C# script.");
            actionMessage += " ";
            actionMessage += createError.message();
            actionMessageIsError = true;
        }
    }
    if (createLiodasScript)
    {
        const fs::path scriptFolder = projectRoot.empty()
            ? fs::path("Assets") / "Scripts"
            : fs::path(projectRoot) / "Assets" / "Scripts";
        std::error_code createError;
        fs::create_directories(scriptFolder, createError);
        if (!createError)
        {
            std::string baseName = "NewScript";
            fs::path scriptPath = scriptFolder / (baseName + ".liodas");
            for (int suffix = 1; fs::exists(scriptPath); ++suffix)
            {
                baseName = "NewScript_" + std::to_string(suffix);
                scriptPath = scriptFolder / (baseName + ".liodas");
            }

            std::ofstream scriptFile(scriptPath, std::ios::binary);
            if (!scriptFile)
                createError = std::make_error_code(std::errc::io_error);
            else
            {
                scriptFile << "import \"marae\" for Engine\n\n"
                    << "// Script Liodas - documentacao completa em Docs/Scripting/LIODAS.md\n\n"
                    << "var speed = 4.0\n\n"
                    << "var onStart = fn() {\n"
                    << "  Engine.log(\"onStart\")\n"
                    << "}\n\n"
                    << "var onUpdate = fn(dt) {\n"
                    << "  var pos = Engine.getPosition(Engine.entityId)\n"
                    << "  Engine.setPosition(Engine.entityId, pos[0], pos[1] + speed * dt, pos[2])\n"
                    << "}\n";
                scriptFile.flush();
                if (!scriptFile)
                    createError = std::make_error_code(std::errc::io_error);
                scriptFile.close();
                if (scriptFile.fail() && !createError)
                    createError = std::make_error_code(std::errc::io_error);
                if (!createError)
                {
                    refreshRequested = true;
                    const fs::path projectPath = projectRoot.empty()
                        ? fs::current_path() : fs::path(projectRoot);
                    const fs::path relativePath = scriptPath.lexically_relative(projectPath);
                    app.OpenScriptInInternalEditor(relativePath.empty()
                        ? fs::absolute(scriptPath).string() : relativePath.generic_string());
                    actionMessage = UI("Liodas script saved and opened in the internal editor.");
                    actionMessageIsError = false;
                }
            }
        }
        if (createError)
        {
            actionMessage = UI("Could not create or save the Liodas script.");
            actionMessage += " ";
            actionMessage += createError.message();
            actionMessageIsError = true;
        }
    }
    if (createMaterial)
    {
        const fs::path materialFolder = projectRoot.empty()
            ? fs::path("Assets") / "Materials"
            : fs::path(projectRoot) / "Assets" / "Materials";
        std::error_code materialError;
        fs::create_directories(materialFolder, materialError);
        if (!materialError)
        {
            fs::path materialPath = materialFolder / "NewMaterial.mat";
            int suffix = 1;
            while (fs::exists(materialPath))
                materialPath = materialFolder / ("NewMaterial_" + std::to_string(suffix++) + ".mat");

            Material material;
            material.Name = materialPath.stem().string();
            material.GUID = GUID::Generate();
            material.Color[0] = material.Color[1] = material.Color[2] = material.Color[3] = 1.0f;
            MaterialSerializer::Save(material, materialPath.string());
            if (fs::is_regular_file(materialPath, materialError) && !materialError &&
                fs::file_size(materialPath, materialError) > 0 && !materialError)
            {
                MaterialDatabase::RegisterMaterial(material);
                refreshRequested = true;
                actionMessage = UI("Material created in Assets/Materials.");
                actionMessageIsError = false;
            }
            else if (!materialError)
                materialError = std::make_error_code(std::errc::io_error);
        }
        if (materialError)
        {
            actionMessage = UI("Could not create the material.");
            actionMessage += " ";
            actionMessage += materialError.message();
            actionMessageIsError = true;
        }
    }

    if (!actionMessage.empty())
    {
        if (actionMessageIsError)
            ImGui::TextColored(ImVec4(1.0f, 0.40f, 0.35f, 1.0f), "%s", actionMessage.c_str());
        else
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.55f, 1.0f), "%s", actionMessage.c_str());
    }

    if (m_RefreshTask && m_RefreshTask->ImportReady.load(std::memory_order_acquire))
    {
        AssetRefreshTask& task = *m_RefreshTask;
        if (task.Worker.joinable()) task.Worker.join();
        if (task.CancelRequested.load(std::memory_order_relaxed))
        {
            actionMessage = UI("Asset import cancelled. The incomplete copy was removed.");
            actionMessageIsError = false;
        }
        else if (task.ImportSucceeded.load(std::memory_order_relaxed) && task.Root == projectRoot)
        {
            actionMessage = UI("Asset imported. Refreshing project index...");
            actionMessageIsError = false;
            refreshRequested = true;
        }
        else
        {
            actionMessage = UI("Asset import failed.");
            if (!task.Error.empty()) actionMessage += " " + task.Error;
            actionMessageIsError = true;
        }
        m_RefreshTask.reset();
    }

    const bool scanRequired = scannedProjectRoot != projectRoot || refreshRequested;
    if (scanRequired && !m_RefreshTask)
    {
        auto task = std::make_unique<AssetRefreshTask>();
        task->Root = projectRoot;
        const std::vector<AssetInfo> previousAssets = AssetDatabase::GetAssets();
        AssetRefreshTask* rawTask = task.get();
        task->Worker = std::thread([rawTask, previousAssets]()
        {
            try
            {
                const fs::path root = rawTask->Root.empty()
                    ? fs::current_path() : fs::path(rawTask->Root);
                const fs::path assetsRoot = root / "Assets";
                std::vector<fs::path> files;
                std::error_code walkError;
                fs::recursive_directory_iterator it(
                    assetsRoot, fs::directory_options::skip_permission_denied, walkError), end;
                for (; !walkError && it != end; it.increment(walkError))
                {
                    if (rawTask->CancelRequested.load(std::memory_order_relaxed)) break;
                    std::error_code entryError;
                    if (it->is_directory(entryError) && !entryError)
                    {
                        fs::path relative = it->path().lexically_relative(assetsRoot).lexically_normal();
                        if (!relative.empty() && !relative.is_absolute() &&
                            (relative.begin() == relative.end() || relative.begin()->string() != ".."))
                            rawTask->Folders.push_back(std::move(relative));
                    }
                    else if (!entryError && it->is_regular_file(entryError) && !entryError)
                    {
                        files.push_back(it->path());
                    }
                    const size_t visited = rawTask->Visited.fetch_add(1, std::memory_order_relaxed) + 1;
                    rawTask->Progress.store(std::min(0.45f,
                        static_cast<float>(visited) / static_cast<float>(visited + 256)),
                        std::memory_order_relaxed);
                }
                if (rawTask->CancelRequested.load(std::memory_order_relaxed))
                {
                    rawTask->Assets.Cancelled = true;
                    rawTask->IndexReady.store(true, std::memory_order_release);
                    return;
                }

                rawTask->Stage.store(1, std::memory_order_relaxed);
                rawTask->Assets = AssetDatabase::BuildScanSnapshot(rawTask->Root, files,
                    previousAssets, [rawTask](size_t current, size_t total)
                    {
                        rawTask->Processed.store(current + 1, std::memory_order_relaxed);
                        const float ratio = total == 0 ? 1.0f
                            : static_cast<float>(current + 1) / static_cast<float>(total);
                        rawTask->Progress.store(0.45f + ratio * 0.40f, std::memory_order_relaxed);
                        return !rawTask->CancelRequested.load(std::memory_order_relaxed);
                    });
                if (rawTask->Assets.Cancelled || rawTask->CancelRequested.load(std::memory_order_relaxed))
                {
                    rawTask->IndexReady.store(true, std::memory_order_release);
                    return;
                }

                rawTask->Stage.store(2, std::memory_order_relaxed);
                rawTask->Materials = MaterialDatabase::BuildScanSnapshot(root,
                    [rawTask]() { return !rawTask->CancelRequested.load(std::memory_order_relaxed); });
                if (rawTask->CancelRequested.load(std::memory_order_relaxed))
                {
                    rawTask->IndexReady.store(true, std::memory_order_release);
                    return;
                }
                std::sort(rawTask->Folders.begin(), rawTask->Folders.end());
                rawTask->Progress.store(0.88f, std::memory_order_relaxed);
                rawTask->IndexReady.store(true, std::memory_order_release);
            }
            catch (const std::exception& error)
            {
                rawTask->Error = error.what();
                rawTask->Failed.store(true, std::memory_order_relaxed);
                rawTask->IndexReady.store(true, std::memory_order_release);
            }
        });
        m_RefreshTask = std::move(task);
        refreshRequested = false;
    }

    if (m_RefreshTask && m_RefreshTask->IndexReady.load(std::memory_order_acquire))
    {
        AssetRefreshTask& task = *m_RefreshTask;
        if (task.Worker.joinable()) task.Worker.join();
        if (task.Root != projectRoot || task.CancelRequested.load(std::memory_order_relaxed))
        {
            actionMessage = UI("Asset refresh cancelled. Existing library data was kept.");
            actionMessageIsError = false;
            m_RefreshTask.reset();
        }
        else if (task.Failed.load(std::memory_order_relaxed))
        {
            actionMessage = UI("Asset refresh failed.");
            if (!task.Error.empty()) actionMessage += " " + task.Error;
            actionMessageIsError = true;
            m_RefreshTask.reset();
        }
        else
        {
            m_SelectedAsset = nullptr;
            app.SetSelectedAsset(nullptr);
            AssetDatabase::ApplyScanSnapshot(std::move(task.Assets));
            MaterialDatabase::ApplyScanSnapshot(std::move(task.Materials));
            folderCache = std::move(task.Folders);
            folderChildren.clear();
            for (const fs::path& folder : folderCache)
                folderChildren[folder.parent_path()].push_back(folder);
            scannedProjectRoot = projectRoot;
            validateRequested = false;

            task.Stage.store(3, std::memory_order_relaxed);
            task.Progress.store(0.90f, std::memory_order_relaxed);
            AssetRefreshTask* rawTask = &task;
            const fs::path audioFolder = projectRoot.empty()
                ? fs::path("Assets") : fs::path(projectRoot) / "Assets";
            rawTask->Worker = std::thread([rawTask, audioFolder, projectRoot]()
            {
                try
                {
                    rawTask->Audio = AudioAssetLibrary::BuildScanSnapshot(
                        audioFolder.string(), projectRoot,
                        [rawTask]() { return !rawTask->CancelRequested.load(std::memory_order_relaxed); });
                }
                catch (const std::exception& error)
                {
                    rawTask->Error = error.what();
                    rawTask->Failed.store(true, std::memory_order_relaxed);
                }
                rawTask->Progress.store(0.99f, std::memory_order_relaxed);
                rawTask->AudioReady.store(true, std::memory_order_release);
            });
        }
    }

    if (m_RefreshTask && m_RefreshTask->AudioReady.load(std::memory_order_acquire))
    {
        AssetRefreshTask& task = *m_RefreshTask;
        if (task.Worker.joinable()) task.Worker.join();
        if (!task.CancelRequested.load(std::memory_order_relaxed) &&
            !task.Failed.load(std::memory_order_relaxed) && task.Root == projectRoot)
        {
            AudioAssetLibrary::Get().ApplyScanSnapshot(std::move(task.Audio));
            if (!projectRoot.empty()) AudioAssetLibrary::Get().Save(projectRoot);
            actionMessage = UI("Asset library refreshed.");
            actionMessageIsError = false;
        }
        else if (task.CancelRequested.load(std::memory_order_relaxed))
        {
            actionMessage = UI("Audio scan cancelled; asset and material index was refreshed.");
            actionMessageIsError = false;
        }
        else
        {
            actionMessage = UI("Audio asset scan failed.");
            if (!task.Error.empty()) actionMessage += " " + task.Error;
            actionMessageIsError = true;
        }
        m_RefreshTask.reset();
    }

    if (m_RefreshTask)
    {
        const AssetRefreshTask& task = *m_RefreshTask;
        const int stage = task.Stage.load(std::memory_order_relaxed);
        const char* stageText = stage == 4 ? UI("Copying imported file")
            : stage == 0 ? UI("Scanning folders")
            : stage == 1 ? UI("Indexing assets")
            : stage == 2 ? UI("Reading materials")
            : UI("Inspecting audio files");
        if (stage == 4)
        {
            ImGui::TextDisabled("%s (%.1f / %.1f MB)", stageText,
                task.ImportBytes.load(std::memory_order_relaxed) / (1024.0 * 1024.0),
                task.ImportTotalBytes / (1024.0 * 1024.0));
        }
        else
            ImGui::TextDisabled("%s (%zu files)", stageText,
                task.Visited.load(std::memory_order_relaxed));
        ImGui::ProgressBar(task.Progress.load(std::memory_order_relaxed), ImVec2(-1.0f, 12.0f));
    }
    if (validateRequested)
    {
        AssetDatabase::Validate(projectRoot);
        const auto& issues = AssetDatabase::GetValidationIssues();
        MaraeDiagnostics::DiagnosticLog::Get().Add(
            issues.empty() ? MaraeDiagnostics::LogLevel::Success : MaraeDiagnostics::LogLevel::Warning,
            issues.empty() ? "Asset Database validado sem problemas."
                            : "Asset Database encontrou " + std::to_string(issues.size()) + " problema(s).",
            "Assets", {}, 0, 0, {}, projectRoot);
        validateRequested = false;
    }

    const AssetScanStats& stats = AssetDatabase::GetLastScanStats();
    const auto& validationIssues = AssetDatabase::GetValidationIssues();
    const fs::path assetsRoot = projectRoot.empty() ? fs::path{} : fs::path(projectRoot) / "Assets";
    fs::path currentFolder = assetsRoot / m_CurrentPath;
    std::error_code folderError;
    if (!projectRoot.empty() && !fs::is_directory(currentFolder, folderError))
    {
        m_CurrentPath.clear();
        currentFolder = assetsRoot;
    }

    ImGui::BeginChild("##AssetWorkspace", ImVec2(0.0f, 0.0f), false);
    const float sidebarWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.23f, 145.0f, 205.0f);
    ImGui::BeginChild("##AssetTree", ImVec2(sidebarWidth, 0.0f), true);
    ImGui::TextDisabled(UI("Project"));
    if (ImGui::Selectable(UI("Assets##AssetRoot"), filter == AssetFilter::All && m_CurrentPath.empty()))
    {
        filter = AssetFilter::All;
        m_CurrentPath.clear();
    }

    struct AssetCategory { const char* Name; const char* Folder; AssetFilter Filter; };
    static constexpr AssetCategory categories[] = {
        { "Textures", "Textures", AssetFilter::Texture },
        { "Models", "Models", AssetFilter::Mesh3D },
        { "2D Meshes", "Meshes2D", AssetFilter::Mesh2D },
        { "Materials", "Materials", AssetFilter::Material },
        { "Audio", "Audio", AssetFilter::Audio },
        { "Scenes", "Scenes", AssetFilter::Scene },
        { "Prefabs", "Prefabs", AssetFilter::Prefab },
        { "Scripts", "Scripts", AssetFilter::Script },
        { "Other", "Imported", AssetFilter::All }
    };
    const auto drawFolderChildren = [&](auto&& self, const fs::path& parent, int depth) -> void
    {
        if (depth >= 12)
            return;
        const auto children = folderChildren.find(parent);
        if (children == folderChildren.end())
            return;
        for (const fs::path& folder : children->second)
        {
            const std::string rel = folder.generic_string();
            const bool selectedFolder = m_CurrentPath.lexically_normal() == folder.lexically_normal();
            const std::string label = folder.filename().string() + "##Folder_" + rel;
            const bool hasChildren = folderChildren.find(folder) != folderChildren.end();
            if (hasChildren)
            {
                const bool open = ImGui::TreeNodeEx(label.c_str(),
                    ImGuiTreeNodeFlags_SpanAvailWidth | (selectedFolder ? ImGuiTreeNodeFlags_Selected : 0));
                if (ImGui::IsItemClicked())
                    m_CurrentPath = folder;
                if (open)
                {
                    self(self, folder, depth + 1);
                    ImGui::TreePop();
                }
            }
            else if (ImGui::Selectable(label.c_str(), selectedFolder))
                m_CurrentPath = folder;
        }
    };
    for (const AssetCategory& category : categories)
    {
        const fs::path categoryPath(category.Folder);
        const bool selectedCategory = filter == category.Filter &&
            m_CurrentPath.lexically_normal() == categoryPath.lexically_normal();
        const bool hasChildren = folderChildren.find(categoryPath) != folderChildren.end();
        const std::string categoryLabel = std::string(category.Name) + "##Category_" + category.Folder;
        if (hasChildren)
        {
            const bool open = ImGui::TreeNodeEx(categoryLabel.c_str(),
                ImGuiTreeNodeFlags_SpanAvailWidth | (selectedCategory ? ImGuiTreeNodeFlags_Selected : 0));
            if (ImGui::IsItemClicked())
            {
                filter = category.Filter;
                m_CurrentPath = categoryPath;
            }
            if (open)
            {
                drawFolderChildren(drawFolderChildren, categoryPath, 1);
                ImGui::TreePop();
            }
        }
        else if (ImGui::Selectable(categoryLabel.c_str(), selectedCategory))
        {
            filter = category.Filter;
            m_CurrentPath = categoryPath;
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("##AssetContents", ImVec2(0.0f, 0.0f), false);
    ImGui::TextDisabled(UI("%zu assets | Textures %zu | Meshes %zu | Scenes %zu | Scripts %zu"),
                        stats.Total, stats.Textures, stats.Meshes, stats.Scenes, stats.Scripts);
    if (ImGui::TreeNode(UI("Validation and unused assets##AssetDiagnostics")))
    {
        if (validationIssues.empty())
            ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), UI("No broken asset references."));
        else
            for (const auto& issue : validationIssues)
            {
                ImGui::PushStyleColor(ImGuiCol_Text,
                    issue.Error ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f)
                                : ImVec4(1.0f, 0.8f, 0.3f, 1.0f));
                ImGui::TextWrapped("%s: %s", issue.AssetPath.c_str(), issue.Message.c_str());
                ImGui::PopStyleColor();
            }
        const auto& unusedAssets = AssetDatabase::GetUnusedAssets();
        if (!unusedAssets.empty())
        {
            ImGui::SeparatorText(UI("Unused assets (suggestions only)"));
            for (const auto& path : unusedAssets) ImGui::BulletText("%s", path.c_str());
        }
        ImGui::TreePop();
    }
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##AssetSearch", "Search by name or path...",
                             searchBuffer, sizeof(searchBuffer));

    // Normaliza a consulta uma vez por frame. A busca não concatena nome+caminho
    // nem cria cópias temporárias para cada asset do projeto.
    char normalizedSearchBuffer[sizeof(searchBuffer)] = {};
    const size_t searchLength = std::strlen(searchBuffer);
    std::transform(searchBuffer, searchBuffer + searchLength, normalizedSearchBuffer,
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::string_view normalizedSearch(normalizedSearchBuffer, searchLength);
    const auto matchesSearch = [normalizedSearch](const AssetInfo& asset)
    {
        return ContainsInsensitive(asset.Name, normalizedSearch) ||
               ContainsInsensitive(asset.Path, normalizedSearch);
    };

    bool showingCategoryRoot = false;
    for (const AssetCategory& category : categories)
    {
        if (category.Filter == filter &&
            m_CurrentPath.lexically_normal() == fs::path(category.Folder).lexically_normal())
        {
            showingCategoryRoot = true;
            break;
        }
    }

    const auto isInCurrentFolder = [this, &assetsRoot, showingCategoryRoot](const AssetInfo& asset)
    {
        fs::path assetPath = fs::path(asset.Path).lexically_normal();
        fs::path relativeToAssets;
        if (assetPath.is_absolute())
        {
            const fs::path absoluteAssetsRoot = fs::absolute(assetsRoot).lexically_normal();
            relativeToAssets = assetPath.lexically_relative(absoluteAssetsRoot);
            if (relativeToAssets.empty() || relativeToAssets.is_absolute() ||
                (!relativeToAssets.empty() && *relativeToAssets.begin() == fs::path("..")))
                return false;
        }
        else
        {
            const fs::path normalizedAssets = fs::path("Assets").lexically_normal();
            const fs::path first = assetPath.empty() ? fs::path{} : *assetPath.begin();
            relativeToAssets = first == normalizedAssets
                ? assetPath.lexically_relative(normalizedAssets)
                : assetPath;
        }
        const fs::path parent = relativeToAssets.parent_path();

        // A type category is a project-wide view of that asset directory.
        // Nested folders remain available through the tree, but a texture
        // stored below Assets/Textures must not disappear from the Textures tab.
        if (showingCategoryRoot)
        {
            const fs::path relativeParent = parent.lexically_relative(m_CurrentPath);
            return relativeParent.empty() ||
                (!relativeParent.is_absolute() &&
                 (relativeParent.empty() || *relativeParent.begin() != fs::path("..")));
        }

        if (includeSubfolders)
        {
            const fs::path relativeParent = parent.lexically_relative(m_CurrentPath);
            if (relativeParent.empty())
                return true;
            return !relativeParent.is_absolute() &&
                   relativeParent.begin()->string() != "..";
        }
        return parent == m_CurrentPath.lexically_normal();
    };

    ImGui::Separator();

    const auto& assets = AssetDatabase::GetAssets();
    const float uiFontSize = ImGui::GetFontSize();
    const float cellSize = std::clamp(thumbnailSize, 72.0f, 160.0f);
    const float spacing = std::max(10.0f, uiFontSize * 0.8f);
    const float panelWidth = ImGui::GetContentRegionAvail().x;
    const int columnCount = std::max(1, static_cast<int>(panelWidth / (cellSize + spacing)));

    size_t visibleAssetCount = 0;
    for (const auto& asset : assets)
        if (MatchesFilter(asset, filter) && matchesSearch(asset) && isInCurrentFolder(asset))
            ++visibleAssetCount;
    ImGui::TextDisabled(UI("%s | %zu recurso(s)"), FilterName(filter), visibleAssetCount);
    ImGui::Columns(columnCount, "##NativeAssetGrid", false);

    for (size_t index = 0; index < assets.size(); ++index)
    {
        const AssetInfo& asset = assets[index];
        if (!MatchesFilter(asset, filter) || !matchesSearch(asset) || !isInCurrentFolder(asset))
            continue;

        const bool selected = app.GetSelectedAsset() == &asset;
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.42f, 0.68f, 1.0f));

        const std::string buttonID = "##Asset_" + std::to_string(index);
        const bool thumbnailVisible = ImGui::IsRectVisible(ImVec2(cellSize, cellSize));
        const bool openGL = app.GetWindow().GetGraphicsAPI() == GraphicsAPI::OpenGL;
        const GLuint textureID = openGL && thumbnailVisible
            ? ThumbnailManager::GetAssetThumbnail(asset) : 0;
        bool assetClicked = false;
        if (textureID)
        {
            assetClicked = ImGui::ImageButton(buttonID.c_str(), (ImTextureID)(intptr_t)textureID,
                ImVec2(cellSize, cellSize), ImVec2(0, 1), ImVec2(1, 0));
        }
        else
        {
            assetClicked = ImGui::Button(buttonID.c_str(), ImVec2(cellSize, cellSize));
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            using Icon = MaraeUI::EditorIcon;
            const Icon icon = asset.Type == AssetType::Script ? Icon::Script :
                asset.Type == AssetType::Audio ? Icon::Audio :
                asset.Type == AssetType::Scene ? Icon::Plane :
                asset.Type == AssetType::Prefab ? Icon::Model :
                asset.Type == AssetType::Material ? Icon::Sphere :
                asset.Type == AssetType::Mesh ? Icon::Cube :
                asset.Type == AssetType::Texture ? Icon::Image : Icon::Empty;
            const float iconSize = std::min(b.x-a.x, b.y-a.y) * 0.48f;
            MaraeUI::DrawEditorIcon(ImGui::GetWindowDrawList(), icon,
                ImVec2((a.x+b.x-iconSize)*0.5f, (a.y+b.y-iconSize)*0.5f), iconSize);
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s\n%s\n%s", asset.Name.c_str(), AssetTypeLabel(asset), asset.Path.c_str());
        if (assetClicked)
        {
            m_SelectedAsset = &asset;
            app.SetSelectedAsset(&asset);
        }

        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
            asset.Type == AssetType::Mesh)
        {
            Entity* imported = ModelImporter::ImportToScene(asset.Path, app.GetScene());
            if (imported)
                app.SetSelectedEntity(static_cast<int>(app.GetScene().GetEntities().size()) - 1);
        }

        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
            asset.Type == AssetType::Script)
        {
            // .cs e .liodas abrem no editor interno de código
            app.OpenScriptInInternalEditor(asset.Path);
        }

        if (ImGui::BeginDragDropSource())
        {
            // Não envie AssetInfo diretamente: ele contém std::string e o
            // payload do ImGui é apenas uma cópia de bytes. O objeto copiado
            // ficava com ponteiros internos inválidos ao chegar ao destino.
            ImGui::SetDragDropPayload("ASSET_PATH", asset.Path.c_str(), asset.Path.size() + 1);
            ImGui::Text(UI("%s"), asset.Name.c_str());
            ImGui::TextDisabled("%s", FilterName(filter));
            ImGui::EndDragDropSource();
        }

        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8.0f);
        const std::string badge = asset.Type == AssetType::Script
            ? fs::path(asset.Path).extension().string() : AssetIcon(asset.Type);
        ImGui::TextColored(ImVec4(0.45f, 0.80f, 1.0f, 1.0f), "%s", badge.c_str());
        ImGui::TextWrapped(UI("%s"), asset.Name.c_str());

        if (selected)
            ImGui::PopStyleColor();
        ImGui::NextColumn();
    }

    ImGui::Columns(1);
    if (m_SelectedAsset)
    {
        const std::string selectedPath = m_SelectedAsset->Path;
        if (ImGui::Button(UI("Reimportar selecionado##AssetReimport")))
        {
            const bool reimported = AssetDatabase::ReimportAsset(selectedPath, projectRoot);
            MaraeDiagnostics::DiagnosticLog::Get().Add(
                reimported ? MaraeDiagnostics::LogLevel::Success : MaraeDiagnostics::LogLevel::Error,
                reimported ? "Asset reimportado: " + selectedPath
                           : "Não foi possível reimportar: " + selectedPath,
                "Assets", selectedPath, 0, 0, {}, projectRoot,
                reimported ? "A biblioteca foi atualizada." :
                             "Confira se o arquivo ainda existe e se o formato é suportado.");
            m_SelectedAsset = nullptr;
            app.SetSelectedAsset(nullptr);
            refreshRequested = true;
        }
        ImGui::SameLine();
        ImGui::TextDisabled(UI("Releia o asset e valide as dependências."));
    }
    DrawAssetDetails(app, app.GetSelectedAsset());
    ImGui::EndChild(); // AssetContents
    ImGui::EndChild(); // AssetWorkspace
    ImGui::End();
}

const AssetInfo* AssetBrowserPanel::GetSelectedAsset() const
{
    return m_SelectedAsset;
}
