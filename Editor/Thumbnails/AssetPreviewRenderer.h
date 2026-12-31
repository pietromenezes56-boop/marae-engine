#pragma once

#include <array>
#include <string>
#include <vector>

// CPU-only preview generation. It may run on a worker thread; GPU upload
// remains on the editor thread.
struct AssetPreviewPixels
{
    static constexpr int Size = 160;
    std::vector<unsigned char> RGBA;
};

class AssetPreviewRenderer
{
public:
    static AssetPreviewPixels Model(const std::string& absolutePath);
    static AssetPreviewPixels Material(const std::array<float, 4>& color,
                                      float metallic, float roughness,
                                      const std::string& texturePath = {});
};
