#include "ThumbnailManager.h"
#include "AssetPreviewRenderer.h"
#include "../../Assets/AssetDatabase/AssetDatabase.h"
#include "../../Assets/MaterialDatabase/MaterialDatabase.h"

#include "../ThirdParty/stb/stb_image.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>
#include <future>
#include <chrono>

GLuint ThumbnailManager::s_TextureIcon = 0;
GLuint ThumbnailManager::s_MeshIcon = 0;
GLuint ThumbnailManager::s_MaterialIcon = 0;
GLuint ThumbnailManager::s_PrefabIcon = 0;
GLuint ThumbnailManager::s_SceneIcon = 0;
GLuint ThumbnailManager::s_AudioIcon = 0;
GLuint ThumbnailManager::s_FileIcon = 0;
GLuint ThumbnailManager::s_FolderIcon = 0;
uint64_t ThumbnailManager::s_FrameIndex = 0;

namespace
{
    constexpr int kMaxThumbnailDimension = 128;   // reduzido: menos VRAM por thumbnail
    constexpr size_t kMaxCachedThumbnails = 128;
    constexpr uint64_t kThumbnailIdleFrames = 600;
    std::future<AssetPreviewPixels> s_PreviewJob;
    std::string s_PreviewKey;
    uint64_t s_LastTextureLoadFrame = 0;

    GLuint UploadPreview(AssetPreviewPixels pixels)
    {
        constexpr int size = AssetPreviewPixels::Size;
        if (pixels.RGBA.size() != size * size * 4) return 0;
        // OpenGL thumbnails use bottom-up storage, like LoadTexture.
        for (int y = 0; y < size / 2; ++y)
            for (int x = 0; x < size * 4; ++x)
                std::swap(pixels.RGBA[y * size * 4 + x], pixels.RGBA[(size - 1 - y) * size * 4 + x]);
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.RGBA.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return texture;
    }

    void DeleteThumbnail(GLuint texture)
    {
        if (texture != 0)
            glDeleteTextures(1, &texture);
    }
}

GLuint ThumbnailManager::LoadTexture(const char* path)
{
    int width = 0;
    int height = 0;
    int channels = 0;

    // Avoid decoding very large or invalid files just to display a card.
    if (!stbi_info(path, &width, &height, &channels) || width <= 0 || height <= 0 ||
        static_cast<uint64_t>(width) * static_cast<uint64_t>(height) > 64000000ull)
        return 0;

    stbi_set_flip_vertically_on_load(true);

    unsigned char* data =
        stbi_load(
            path,
            &width,
            &height,
            &channels,
            4
        );

    if (!data)
    {
        return 0;
    }

    // Asset cards are at most ~132 px wide. Keep a 256 px GPU copy for
    // high-DPI sharpness instead of uploading multi-megapixel images.
    std::vector<unsigned char> resized;
    const float ratio = std::min(1.0f, float(kMaxThumbnailDimension) / float(std::max(width, height)));
    const int targetWidth = std::max(1, int(std::lround(width * ratio)));
    const int targetHeight = std::max(1, int(std::lround(height * ratio)));
    const unsigned char* uploadData = data;
    if (targetWidth != width || targetHeight != height)
    {
        resized.resize(static_cast<size_t>(targetWidth) * targetHeight * 4);
        for (int y = 0; y < targetHeight; ++y)
        {
            const float sourceY = std::clamp(
                (static_cast<float>(y) + 0.5f) * height / targetHeight - 0.5f,
                0.0f, static_cast<float>(height - 1));
            const int y0 = static_cast<int>(sourceY);
            const int y1 = std::min(y0 + 1, height - 1);
            const float fy = sourceY - y0;
            for (int x = 0; x < targetWidth; ++x)
            {
                const float sourceX = std::clamp(
                    (static_cast<float>(x) + 0.5f) * width / targetWidth - 0.5f,
                    0.0f, static_cast<float>(width - 1));
                const int x0 = static_cast<int>(sourceX);
                const int x1 = std::min(x0 + 1, width - 1);
                const float fx = sourceX - x0;
                const size_t outputOffset = (static_cast<size_t>(y) * targetWidth + x) * 4;
                const size_t p00 = (static_cast<size_t>(y0) * width + x0) * 4;
                const size_t p10 = (static_cast<size_t>(y0) * width + x1) * 4;
                const size_t p01 = (static_cast<size_t>(y1) * width + x0) * 4;
                const size_t p11 = (static_cast<size_t>(y1) * width + x1) * 4;
                for (int channel = 0; channel < 4; ++channel)
                {
                    const float top = data[p00 + channel] * (1.0f - fx) + data[p10 + channel] * fx;
                    const float bottom = data[p01 + channel] * (1.0f - fx) + data[p11 + channel] * fx;
                    resized[outputOffset + channel] = static_cast<unsigned char>(
                        std::clamp(std::lround(top * (1.0f - fy) + bottom * fy), 0L, 255L));
                }
            }
        }
        uploadData = resized.data();
    }

    GLuint texture;

    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);

    glTexParameteri(
        GL_TEXTURE_2D,
        GL_TEXTURE_MIN_FILTER,
        GL_LINEAR_MIPMAP_LINEAR
    );

    glTexParameteri(
        GL_TEXTURE_2D,
        GL_TEXTURE_MAG_FILTER,
        GL_LINEAR
    );

    glTexParameteri(
        GL_TEXTURE_2D,
        GL_TEXTURE_WRAP_S,
        GL_CLAMP_TO_EDGE
    );

    glTexParameteri(
        GL_TEXTURE_2D,
        GL_TEXTURE_WRAP_T,
        GL_CLAMP_TO_EDGE
    );

    // Fit the source into a square card without stretching its aspect ratio.
    std::vector<unsigned char> square(kMaxThumbnailDimension * kMaxThumbnailDimension * 4, 0);
    const int offsetX = (kMaxThumbnailDimension - targetWidth) / 2;
    const int offsetY = (kMaxThumbnailDimension - targetHeight) / 2;
    for (int y = 0; y < targetHeight; ++y)
        std::copy_n(uploadData + y * targetWidth * 4, targetWidth * 4,
            square.data() + ((y + offsetY) * kMaxThumbnailDimension + offsetX) * 4);
    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA8,
        kMaxThumbnailDimension,
        kMaxThumbnailDimension,
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        square.data()
    );

    glGenerateMipmap(GL_TEXTURE_2D);

    stbi_image_free(data);

    return texture;
}

void ThumbnailManager::Initialize()
{
    Shutdown();
    s_TextureIcon =
        LoadTexture("Editor/Thumbnails/Icons/Texture.png");

    s_MeshIcon =
        LoadTexture("Editor/Thumbnails/Icons/Mesh.png");

    s_MaterialIcon =
        LoadTexture("Editor/Thumbnails/Icons/Material.png");

    s_PrefabIcon =
        LoadTexture("Editor/Thumbnails/Icons/Prefab.png");

    s_SceneIcon =
        LoadTexture("Editor/Thumbnails/Icons/Scene.png");

    s_AudioIcon =
        LoadTexture("Editor/Thumbnails/Icons/Audio.png");

    s_FileIcon =
        LoadTexture("Editor/Thumbnails/Icons/File.png");

    s_FolderIcon =
        LoadTexture("Editor/Thumbnails/Icons/Folder.png");
}

void ThumbnailManager::BeginFrame()
{
    ++s_FrameIndex;
    if (s_PreviewJob.valid() &&
        s_PreviewJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        GLuint texture = 0;
        try { texture = UploadPreview(s_PreviewJob.get()); } catch (...) {}
        s_ThumbnailCache[s_PreviewKey] = { texture, s_FrameIndex };
        s_PreviewKey.clear();
    }
}

void ThumbnailManager::EndFrame()
{
    // Run after ImGui submits this frame; stale IDs are no longer referenced.
    for (auto it = s_ThumbnailCache.begin(); it != s_ThumbnailCache.end();)
    {
        if (s_FrameIndex - it->second.LastUsedFrame > kThumbnailIdleFrames)
        {
            DeleteThumbnail(it->second.Texture);
            it = s_ThumbnailCache.erase(it);
        }
        else
        {
            ++it;
        }
    }

    while (s_ThumbnailCache.size() > kMaxCachedThumbnails)
    {
        auto oldest = s_ThumbnailCache.end();
        for (auto it = s_ThumbnailCache.begin(); it != s_ThumbnailCache.end(); ++it)
        {
            if (oldest == s_ThumbnailCache.end() ||
                it->second.LastUsedFrame < oldest->second.LastUsedFrame)
                oldest = it;
        }
        if (oldest == s_ThumbnailCache.end())
            break;
        DeleteThumbnail(oldest->second.Texture);
        s_ThumbnailCache.erase(oldest);
    }
}

void ThumbnailManager::Shutdown()
{
    if (s_PreviewJob.valid())
    {
        s_PreviewJob.wait();
        try { s_PreviewJob.get(); } catch (...) {}
    }
    s_PreviewKey.clear();
    for (const auto& entry : s_ThumbnailCache)
        DeleteThumbnail(entry.second.Texture);
    s_ThumbnailCache.clear();

    DeleteThumbnail(s_TextureIcon);
    DeleteThumbnail(s_MeshIcon);
    DeleteThumbnail(s_MaterialIcon);
    DeleteThumbnail(s_PrefabIcon);
    DeleteThumbnail(s_SceneIcon);
    DeleteThumbnail(s_AudioIcon);
    DeleteThumbnail(s_FileIcon);
    DeleteThumbnail(s_FolderIcon);
    s_TextureIcon = s_MeshIcon = s_MaterialIcon = s_PrefabIcon = 0;
    s_SceneIcon = s_AudioIcon = s_FileIcon = s_FolderIcon = 0;
}

GLuint ThumbnailManager::GetIcon(AssetType type)
{
    switch (type)
    {
    case AssetType::Texture:
        return s_TextureIcon;

    case AssetType::Mesh:
        return s_MeshIcon;

    case AssetType::Material:
        return s_MaterialIcon;

    case AssetType::Prefab:
        return s_PrefabIcon;

    case AssetType::Scene:
        return s_SceneIcon;

    case AssetType::Audio:
        return s_AudioIcon;

    default:
        return s_FileIcon;
    }
}

std::unordered_map<std::string, ThumbnailManager::CachedThumbnail>
    ThumbnailManager::s_ThumbnailCache;

GLuint ThumbnailManager::GetTextureThumbnail(
    const std::string& path
)
{
    auto it =
        s_ThumbnailCache.find(path);

    if (it != s_ThumbnailCache.end())
    {
        it->second.LastUsedFrame = s_FrameIndex;
        return it->second.Texture;
    }

    const std::string resolvedPath = AssetDatabase::ResolveAssetPath(path).string();
    GLuint texture = LoadTexture(resolvedPath.c_str());

    if (texture != 0)
        s_ThumbnailCache[path] = { texture, s_FrameIndex };

    return texture;
}

GLuint ThumbnailManager::GetAssetThumbnail(const AssetInfo& asset)
{
    if (asset.Type != AssetType::Texture && asset.Type != AssetType::Mesh &&
        asset.Type != AssetType::Material) return 0;
    const std::string absolute = AssetDatabase::ResolveAssetPath(asset.Path).string();
    const std::string key = absolute + "#" + std::to_string(asset.LastWriteTime);
    auto found = s_ThumbnailCache.find(key);
    if (found != s_ThumbnailCache.end())
    {
        found->second.LastUsedFrame = s_FrameIndex;
        return found->second.Texture;
    }
    if (asset.Type == AssetType::Texture)
    {
        // Decoding large images can be expensive. Spread visible cards
        // across frames instead of decoding an entire folder at once.
        if (s_LastTextureLoadFrame == s_FrameIndex) return 0;
        s_LastTextureLoadFrame = s_FrameIndex;
        const GLuint texture = LoadTexture(absolute.c_str());
        s_ThumbnailCache[key] = { texture, s_FrameIndex };
        return texture;
    }
    // At most one CPU job at a time. Only visible cards request previews.
    if (s_PreviewJob.valid()) return 0;
    s_PreviewKey = key;
    if (asset.Type == AssetType::Mesh)
    {
        s_PreviewJob = std::async(std::launch::async, [absolute] {
            return AssetPreviewRenderer::Model(absolute);
        });
    }
    else
    {
        Material* material = MaterialDatabase::GetMaterialByGUID(asset.GUID);
        if (!material) material = MaterialDatabase::GetMaterialByName(asset.Name);
        if (!material)
        {
            s_ThumbnailCache[key] = { 0, s_FrameIndex };
            s_PreviewKey.clear();
            return 0;
        }
        const std::array<float, 4> color{material->Color[0], material->Color[1],
            material->Color[2], material->Color[3]};
        const float metallic = material->PBRParametersEnabled ? material->Metallic :
            (material->Type == MaterialType::Metal || material->Type == MaterialType::Mirror ? 1.0f : 0.0f);
        const float roughness = material->PBRParametersEnabled ? material->Roughness :
            (material->Type == MaterialType::Glass || material->Type == MaterialType::Mirror ? 0.08f : 0.45f);
        const std::string texturePath = material->TexturePath.empty() || material->TexturePath == "[PaintCanvas]"
            ? std::string{} : AssetDatabase::ResolveAssetPath(material->TexturePath).string();
        s_PreviewJob = std::async(std::launch::async, [color, metallic, roughness, texturePath] {
            return AssetPreviewRenderer::Material(color, metallic, roughness, texturePath);
        });
    }
    return 0;
}
