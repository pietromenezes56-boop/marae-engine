#include "AssetPreviewRenderer.h"
#include "../../Engine/Assets/ModelImporter/ModelImporter.h"
#include "../../ThirdParty/stb/stb_image.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>

namespace
{
    constexpr int N = AssetPreviewPixels::Size;
    struct Image
    {
        AssetPreviewPixels Pixels;
        std::vector<float> Depth;
        Image() : Depth(N * N, -std::numeric_limits<float>::infinity())
        {
            Pixels.RGBA.resize(N * N * 4);
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x)
                {
                    const int i = (y * N + x) * 4;
                    const float shade = 37.0f + 14.0f * (1.0f - float(y) / N);
                    Pixels.RGBA[i] = static_cast<unsigned char>(shade * 0.87f);
                    Pixels.RGBA[i+1] = static_cast<unsigned char>(shade * 0.98f);
                    Pixels.RGBA[i+2] = static_cast<unsigned char>(shade * 1.13f);
                    Pixels.RGBA[i+3] = 255;
                }
        }
    };
    struct TexturePixels
    {
        unsigned char* Data = nullptr;
        int Width = 0, Height = 0, Channels = 0;
        explicit TexturePixels(const std::string& path)
        {
            if (path.empty()) return;
            stbi_set_flip_vertically_on_load_thread(false);
            if (stbi_info(path.c_str(), &Width, &Height, &Channels) &&
                Width > 0 && Height > 0 && Width <= 4096 && Height <= 4096)
                Data = stbi_load(path.c_str(), &Width, &Height, &Channels, 4);
        }
        ~TexturePixels() { stbi_image_free(Data); }
        glm::vec3 Sample(float u, float v) const
        {
            if (!Data) return glm::vec3(1.0f);
            u -= std::floor(u); v -= std::floor(v);
            const int x = std::clamp(int(u * Width), 0, Width - 1);
            const int y = std::clamp(int((1.0f - v) * Height), 0, Height - 1);
            const auto* p = Data + (y * Width + x) * 4;
            return glm::vec3(p[0], p[1], p[2]) / 255.0f;
        }
    };
    struct Point
    {
        glm::vec3 P, Normal;
        glm::vec2 UV;
    };
    float Edge(const glm::vec2& a, const glm::vec2& b, const glm::vec2& p)
    {
        return (p.x-a.x)*(b.y-a.y) - (p.y-a.y)*(b.x-a.x);
    }
    glm::vec3 SafeNormal(glm::vec3 n)
    {
        const float length = glm::length(n);
        return length > 0.00001f ? n / length : glm::vec3(0, 1, 0);
    }
    AssetPreviewPixels Raster(const std::vector<Vertex>& vertices,
        glm::vec3 color, const TexturePixels& texture, bool flat, float metallic, float roughness)
    {
        if (vertices.size() < 3 || vertices.size() > 3000000) return {};
        Image image;
        const glm::vec3 eye = flat ? glm::vec3(0, 0, 1) : SafeNormal(glm::vec3(4, 3, 5));
        const glm::vec3 right = SafeNormal(glm::cross(glm::vec3(0, 1, 0), eye));
        const glm::vec3 up = SafeNormal(glm::cross(eye, right));
        auto project = [&](const Vertex& v) {
            glm::vec3 p(v.X, v.Y, v.Z);
            return glm::vec3(glm::dot(p, right), glm::dot(p, up), glm::dot(p, eye));
        };
        glm::vec2 lo(std::numeric_limits<float>::infinity()), hi(-std::numeric_limits<float>::infinity());
        for (const Vertex& v : vertices)
        {
            const glm::vec3 p = project(v);
            lo = glm::min(lo, glm::vec2(p)); hi = glm::max(hi, glm::vec2(p));
        }
        const glm::vec2 center = (lo + hi) * 0.5f;
        const float span = std::max(hi.x-lo.x, hi.y-lo.y);
        if (!std::isfinite(span) || span < 0.00001f) return {};
        const float scale = (N * 0.79f) / span;
        auto convert = [&](const Vertex& v) {
            glm::vec3 p = project(v);
            p.x = N * 0.5f + (p.x-center.x)*scale;
            p.y = N * 0.5f - (p.y-center.y)*scale;
            return Point{p, glm::vec3(v.NX, v.NY, v.NZ), glm::vec2(v.U, v.V)};
        };
        const glm::vec3 key = SafeNormal(glm::vec3(0.5f, 0.9f, 0.7f));
        const glm::vec3 fill = SafeNormal(glm::vec3(-0.8f, 0.3f, -0.4f));
        for (size_t i = 0; i + 2 < vertices.size(); i += 3)
        {
            const Point a = convert(vertices[i]), b = convert(vertices[i+1]), c = convert(vertices[i+2]);
            const glm::vec2 ap(a.P), bp(b.P), cp(c.P);
            const float area = Edge(ap, bp, cp);
            if (!std::isfinite(area) || std::abs(area) < 0.00001f) continue;
            const int x0 = std::clamp(int(std::floor(std::min({ap.x,bp.x,cp.x}))), 0, N-1);
            const int x1 = std::clamp(int(std::ceil(std::max({ap.x,bp.x,cp.x}))), 0, N-1);
            const int y0 = std::clamp(int(std::floor(std::min({ap.y,bp.y,cp.y}))), 0, N-1);
            const int y1 = std::clamp(int(std::ceil(std::max({ap.y,bp.y,cp.y}))), 0, N-1);
            for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x)
            {
                const glm::vec2 p(x+0.5f, y+0.5f);
                const float wa = Edge(bp, cp, p)/area, wb = Edge(cp, ap, p)/area;
                const float wc = 1.0f-wa-wb;
                if (wa < 0 || wb < 0 || wc < 0) continue;
                const float z = wa*a.P.z + wb*b.P.z + wc*c.P.z;
                const int pixel = y*N+x;
                if (z <= image.Depth[pixel]) continue;
                image.Depth[pixel] = z;
                const glm::vec3 normal = SafeNormal(a.Normal*wa+b.Normal*wb+c.Normal*wc);
                const glm::vec2 uv = a.UV*wa+b.UV*wb+c.UV*wc;
                const float diffuse = 0.28f + 0.58f*std::max(0.0f, glm::dot(normal,key))
                    + 0.18f*std::max(0.0f, glm::dot(normal,fill));
                const glm::vec3 halfway = SafeNormal(key+eye);
                const float spec = (0.08f+0.4f*metallic) *
                    std::pow(std::max(0.0f, glm::dot(normal,halfway)), 2.0f+90.0f*(1.0f-roughness));
                const glm::vec3 lit = color * texture.Sample(uv.x, uv.y) * diffuse + glm::vec3(spec);
                for (int channel = 0; channel < 3; ++channel)
                    image.Pixels.RGBA[pixel*4+channel] = static_cast<unsigned char>(
                        std::clamp(lit[channel]*255.0f, 0.0f, 255.0f));
            }
        }
        return std::move(image.Pixels);
    }
}

AssetPreviewPixels AssetPreviewRenderer::Model(const std::string& absolutePath)
{
    try
    {
        namespace fs = std::filesystem;
        const fs::path source(absolutePath);
        std::string ext = source.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        ImportedModelData data;
        if (ext == ".fbx")
        {
            const auto key = std::to_string(std::hash<std::string>{}(absolutePath));
            const auto cache = fs::temp_directory_path() / "MaraeAssetPreviews" / key;
            data = ModelImporter::LoadFBX(absolutePath, cache.string());
        }
        else if (ext == ".obj" || ext == ".gltf" || ext == ".glb" || ext == ".mesh2d")
            data = ModelImporter::LoadModelData(absolutePath);
        else return {};
        const TexturePixels texture(data.DiffuseTexturePath);
        return Raster(data.Vertices, glm::vec3(data.Color[0], data.Color[1], data.Color[2]),
                      texture, ext == ".mesh2d", 0.0f, 0.55f);
    }
    catch (...) { return {}; }
}

AssetPreviewPixels AssetPreviewRenderer::Material(const std::array<float, 4>& color,
                                                 float metallic, float roughness,
                                                 const std::string& texturePath)
{
    std::vector<Vertex> vertices;
    constexpr int rings = 24, slices = 40;
    auto vertex = [](int r, int s) {
        const float a = 3.14159265f * float(r) / rings;
        const float b = 6.2831853f * float(s) / slices;
        const glm::vec3 n(std::sin(a)*std::cos(b), std::cos(a), std::sin(a)*std::sin(b));
        return Vertex(n.x,n.y,n.z,n.x,n.y,n.z,float(s)/slices,1.0f-float(r)/rings);
    };
    for (int r = 0; r < rings; ++r) for (int s = 0; s < slices; ++s)
    {
        vertices.push_back(vertex(r,s)); vertices.push_back(vertex(r+1,s)); vertices.push_back(vertex(r+1,s+1));
        vertices.push_back(vertex(r,s)); vertices.push_back(vertex(r+1,s+1)); vertices.push_back(vertex(r,s+1));
    }
    const TexturePixels texture(texturePath);
    return Raster(vertices, glm::vec3(color[0],color[1],color[2]), texture, false,
                  std::clamp(metallic,0.0f,1.0f), std::clamp(roughness,0.0f,1.0f));
}
