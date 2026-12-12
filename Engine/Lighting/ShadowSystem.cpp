#include "ShadowSystem.h"

#include <algorithm>
#include <cmath>

bool ShadowSystem::ShouldRender(
    const LightingSettings& settings,
    bool rendererAllowsShadows)
{
    // Sombras do sol são uma funcionalidade b?sica da cena. Assim como as
    // sombras de luz artificial (Point/Spot), elas não devem desaparecer s?
    // porque o pacote opcional de ilumina??o avan?ada (Enabled) est? desligado.
    // DynamicShadows continua sendo o controle de custo/qualidade global.
    return settings.DynamicShadows && rendererAllowsShadows;
}

unsigned int ShadowSystem::ResolveDirectionalResolution(
    const LightingSettings& settings,
    unsigned int rendererResolution)
{
    // O slider de resolu??o do Inspector ? autoritativo. O perfil gr?fico e a
    // Qualidade da ilumina??o definem o valor inicial, mas não limitam mais a
    // escolha explícita do usuário (antes um teto silencioso por qualidade
    // fazia 2000 e 4096 renderizarem o mesmo mapa). O único teto restante é o
    // tamanho máximo de textura, aplicado no SceneRenderer::InitShadowMap.
    (void)rendererResolution;
    return static_cast<unsigned int>(
        SnapShadowResolution(settings.ShadowMapResolution, 256, 8192));
}

unsigned int ShadowSystem::ResolvePointResolution(
    const LightingSettings& settings,
    unsigned int rendererResolution)
{
    // Assim como as cascatas do sol, o slider do Inspector ? autoritativo para
    // as sombras locais: o teto silencioso por qualidade fazia 1024 e 4096
    // renderizarem o mesmo mapa. O unico limite aplicado agora e o tamanho
    // maximo de textura da GPU e o perfil de emergencia do renderer.
    (void)rendererResolution;
    return static_cast<unsigned int>(
        SnapShadowResolution(settings.PointShadowMapResolution, 128, 4096));
}

float ShadowSystem::ResolveShadowDistance(const LightingSettings& settings, float fallback)
{
    (void)fallback;
    return std::clamp(settings.ShadowDistance, 10.0f, 10000.0f);
}

float ShadowSystem::ResolveEffectiveShadowDistance(
    float shadowDistance,
    unsigned int shadowMapResolution)
{
    // A pegada ortográfica do sol cobre cerca de duas vezes o trecho da cascata
    // final, ent?o o alcance m?ximo equivale ? metade da densidade-alvo
    // (~0.24 m/texel no anel final): 1024 px ~123 m, 2048 px ~246 m, 4096 px
    // ~492 m. Além disso a sombra se desvanece pelo fade, em vez de esticar um
    // mapa de resolu??o fixa sobre uma ?rea enorme e virar uma mancha escura.
    constexpr float finalRingMetersPerTexel = 0.24f;
    const float resolution = static_cast<float>(std::max(shadowMapResolution, 1u));
    const float maxDistance = std::max(10.0f, resolution * finalRingMetersPerTexel * 0.5f);
    return std::clamp(shadowDistance, 10.0f, maxDistance);
}

int ShadowSystem::ResolveCascadeCount(float shadowDistance, int requestedCascadeCount)
{
    constexpr float nearCascadeLength = 10.0f;
    shadowDistance = std::clamp(shadowDistance, 10.0f, 10000.0f);
    requestedCascadeCount = std::clamp(requestedCascadeCount, 1, 4);

    if (shadowDistance <= nearCascadeLength + 0.01f)
        return 1;

    // Mantém a primeira cascata fixa em 10 m para preservar a nitidez da borda
    // perto da c?mera e distribui o alcance adicional nas cascatas seguintes.
    int distanceCascadeCount = 2;
    if (shadowDistance > 60.0f)
        distanceCascadeCount = 4;
    else if (shadowDistance > 25.0f)
        distanceCascadeCount = 3;
    return std::clamp(std::min(requestedCascadeCount, distanceCascadeCount), 1, 4);
}

std::array<float, 4> ShadowSystem::ResolveCascadeFarPlanes(float shadowDistance, int cascadeCount)
{
    constexpr float nearDistance = 0.1f;
    constexpr float nearCascadeLength = 10.0f;

    shadowDistance = std::clamp(shadowDistance, 10.0f, 10000.0f);
    cascadeCount = ResolveCascadeCount(shadowDistance, cascadeCount);
    std::array<float, 4> farPlanes{};

    // Keep the first cascade anchored near the camera and distribute the
    // remaining range geometrically. Fixed 12/35/90 cuts left an enormous
    // final slice (for example 90..490 m), making distant shadows visibly
    // coarser despite an unchanged shadow-map resolution.
    const float firstSplit = std::min(nearCascadeLength, shadowDistance);
    for (int i = 0; i < cascadeCount; ++i)
    {
        if (i == cascadeCount - 1)
        {
            farPlanes[static_cast<std::size_t>(i)] = shadowDistance;
            break;
        }
        if (i == 0)
        {
            farPlanes[static_cast<std::size_t>(i)] = firstSplit;
            continue;
        }

        const float fraction = static_cast<float>(i) /
            static_cast<float>(cascadeCount - 1);
        farPlanes[static_cast<std::size_t>(i)] = firstSplit *
            std::pow(shadowDistance / firstSplit, fraction);
    }

    for (int i = cascadeCount; i < 4; ++i)
        farPlanes[static_cast<std::size_t>(i)] = shadowDistance;
    return farPlanes;
}
