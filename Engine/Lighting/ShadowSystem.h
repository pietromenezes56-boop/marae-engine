#pragma once

#include "LightingSettings.h"
#include <array>
#include <cstddef>

enum class GraphicsQuality;

// Política de recursos de sombra. O SceneRenderer continua sendo o dono dos
// passes OpenGL, enquanto esta classe centraliza decisões de custo/qualidade.
class ShadowSystem
{
public:
    // OpenGL allocates all cascade targets synchronously. Larger targets can
    // stall the editor in the driver during allocation or the first clear.
    static constexpr unsigned int MaxDirectionalResolution = 4096;
    static bool ShouldRender(const LightingSettings& settings, bool rendererAllowsShadows);
    static unsigned int ResolveDirectionalResolution(
        const LightingSettings& settings,
        unsigned int rendererResolution);
    static unsigned int ResolvePointResolution(
        const LightingSettings& settings,
        unsigned int rendererResolution);
    static float ResolveShadowDistance(const LightingSettings& settings, float fallback);
    // Alcance real das sombras: limita a distância pedida à densidade de texels
    // que o shadow map atual consegue sustentar com nitidez. Além desse ponto a
    // sombra se desvanece, em vez de esticar um mapa de resolução fixa sobre uma
    // área enorme e virar uma mancha escura.
    static float ResolveEffectiveShadowDistance(
        float shadowDistance,
        unsigned int shadowMapResolution);
    static int ResolveCascadeCount(float shadowDistance, int requestedCascadeCount);
    static std::array<float, 4> ResolveCascadeFarPlanes(float shadowDistance, int cascadeCount);
};
