#pragma once

#include "../../../Math/Vector3.h"
#include <cstdint>
#include <string>
#include <array>
#include "../../../Hub/ProjectManager.h"

enum class PassId : uint8_t { SSAO=0, BLOOM=1, DOF=2, MOTIONBLUR=3, COLORGRADING=4, LUT=5, TONEMAP=6, VIGNETTE=7, CHROMATIC=8, FILMGRAIN=9, SHARPEN=10, LENSDISTORT=11, COUNT=12 };

enum PPOverrideBits : uint32_t {
    OVERRIDE_NONE = 0, OVERRIDE_GLOBAL_LIGHT = 1<<0, OVERRIDE_BLOOM = 1<<1,
    OVERRIDE_COLOR = 1<<2, OVERRIDE_LUT = 1<<3, OVERRIDE_VIGNETTE = 1<<4,
    OVERRIDE_TM = 1<<5, OVERRIDE_DOF = 1<<6, OVERRIDE_MB = 1<<7,
    OVERRIDE_CHROM = 1<<8, OVERRIDE_GRAIN = 1<<9, OVERRIDE_SHARP = 1<<10,
    OVERRIDE_LENSD = 1<<11, OVERRIDE_ALL = 0xFFFFFFFFu
};

struct BloomSettings {
    bool Enabled = false; bool Override = false;
    float Threshold = 0.9f; float Knee = 0.5f;
    float Intensity = 0.0f; float Radius = 0.7f;
    float DirtIntensity = 0.0f; uint8_t MipCount = 5;
};

struct VignetteSettings {
    bool Enabled = false; bool Override = false;
    float Intensity = 0.0f; float Radius = 0.72f;
    float Smoothness = 0.4f; float Feather = 0.2f;
    Vector3 Color = Vector3(0,0,0);
};

struct ChromaticAberrationSettings {
    bool Enabled = false; bool Override = false;
    float Strength = 0.0f; float EdgeBias = 1.0f;
};

struct SharpenSettings {
    bool Enabled = false; bool Override = false;
    float Strength = 0.0f; float Clamp = 0.035f;
};

struct LensDistortionSettings {
    bool Enabled = false; bool Override = false;
    float K1 = 0.0f; float K2 = 0.0f; float Cubic = 0.0f;
};

struct ToneMappingSettings {
    bool Enabled = true; bool Override = false;
    enum Operator { NONE=0, REINHARD=1, ACES=2, FILMIC=3, AGX=4 } Op = ACES;
    float ReinhardWhitePoint = 1.0f; float Intensity = 1.0f;
};

struct FilmGrainSettings {
    bool Enabled = false; bool Override = false;
    float Intensity = 0.0f; float GrainSize = 1.0f; float Speed = 1.0f;
    float ShadowWeight = 0.6f; float MidWeight = 1.0f; float HighWeight = 0.8f;
};

struct DoFSettings {
    bool Enabled = false; bool Override = false;
    // Modelo de lente fina (fisica real de camera fotografica):
    //   FocalDistance = S1, distancia do plano de foco em metros.
    //   FocalLength   = f, distancia focal da lente em milimetros (50mm = olho humano).
    //   Aperture      = N, numero-f (f/D). f/2.8 = lente clara, bokeh suave.
    //   MaxBlur       = raio maximo do circulo de confusao em fracao da largura.
    float FocalDistance = 5.0f; float FocalLength = 50.0f;
    float Aperture = 2.8f; float MaxBlur = 0.012f;
};

struct MotionBlurSettings {
    bool Enabled = false; bool Override = false;
    float Intensity = 0.0f; int Samples = 4;
};

struct LUTSettings {
    bool Enabled = false; bool Override = false;
    float Intensity = 1.0f; std::string AssetPath;
};

struct ColorGradingSettings {
    bool Override = false;
    float Exposure = 0.0f; float Contrast = 1.0f; float Saturation = 1.0f;
    float Temperature = 0.0f; float Tint = 0.0f; float Brightness = 1.0f; float Gamma = 1.0f;
    Vector3 Gain  = Vector3(1,1,1);
    Vector3 Lift  = Vector3(0,0,0);
    Vector3 PresetGamma = Vector3(1,1,1);
    Vector3 Shadows = Vector3(1,1,1); float ShadowsWeight = 0.08f;
    Vector3 Midtones = Vector3(1,1,1); float MidtonesWeight = 0.54f;
    Vector3 Highlights = Vector3(1,1,1); float HighlightsWeight = 0.92f;
    Vector3 BalanceShadows  = Vector3(0,0,0);
    Vector3 BalanceMidtones = Vector3(0,0,0);
    Vector3 BalanceHighlights = Vector3(0,0,0);
};

struct GlobalLightingSettings {
    bool Override = false; bool Enabled = true;
    float GlobalIntensity = 1.0f;
    Vector3 AmbientColor = Vector3(1,1,1); float AmbientIntensity = 1.0f;
    float SkyLightIntensity = 1.0f; float SceneExposure = 1.0f;
    enum SkyMode { PROCEDURAL=0, HDRI_PLACEHOLDER=1 } Sky = HDRI_PLACEHOLDER;
    uint8_t ScreenSpaceSlotMask = 1;
    float Brightness = 1.0f; float LegacyContrast = 1.0f; float LegacySaturation = 1.0f;
    float LegacyExposureEV = 1.0f; Vector3 ColorTint = Vector3(1,1,1);
    float ShadowStrength = 1.0f;
    // Aparência do céu procedural e das nuvens exibidas pelo SkyRenderer.
    Vector3 SkyZenithColor = Vector3(0.18f, 0.44f, 0.85f);
    Vector3 SkyHorizonColor = Vector3(0.72f, 0.84f, 0.96f);
    Vector3 SkyGroundColor = Vector3(0.38f, 0.42f, 0.46f);
    bool CloudsEnabled = true;
    Vector3 CloudColor = Vector3(1,1,1);
    float CloudAmount = 0.45f;
    int CloudOctaves = 4;
    bool CloudMovementEnabled = true;
    float CloudSpeed = 1.0f;
    // Optional screen-space effects. These stay off in existing projects and
    // can be enabled individually from the Global Light inspector.
    bool ScreenSpaceAOEnabled = false;
    float ScreenSpaceAOIntensity = 1.0f;
    float ScreenSpaceAORadius = 1.0f;
    bool ScreenSpaceReflectionsEnabled = false;
    float ScreenSpaceReflectionsStrength = 1.0f;
    float ScreenSpaceReflectionsDistance = 1.0f;
    bool TemporalAAEnabled = false;
    float TemporalAAHistoryWeight = 1.0f;
    // Optional ray-marched cloud layer in world space (all distances in meters).
    bool VolumetricCloudsEnabled = false;
    float VolumetricCloudBaseHeight = 1.0f;
    float VolumetricCloudThickness = 1.0f;
    float VolumetricCloudDensity = 1.0f;
    float VolumetricCloudScale = 1.0f;
    int VolumetricCloudSteps = 1;
    bool FogEnabled = false; Vector3 FogColor = Vector3(1,1,1);
    float FogDensity = 1.0f; float FogStart = 1.0f; float FogEnd = 1.0f;
    // 0 = linear, 1 = exponential, 2 = exponential squared.
    int FogMode = 1;

    // Direcao do sol para calculo de projecao em tela
    Vector3 SunDirection = Vector3(1,1,1);

    // Raios Solares (Crepuscular Rays / God Rays)
    bool GodRaysEnabled = false;
    float GodRaysIntensity = 1.0f;
    float GodRaysExposure = 0.0f; // EV, aplicado somente aos raios
    float GodRaysDensity = 1.0f;
    float GodRaysDecay = 1.0f;
    float GodRaysWeight = 1.0f;
    // Parametros avancados para qualidade AAA
    Vector3 GodRaysTint = Vector3(1.0f, 1.0f, 1.0f); // Tint de cor dos raios
    float GodRaysMieG = 1.0f;                // Forward scattering de Mie (0=isotrop, 0.98=forte)
    float GodRaysHaloRadius = 1.0f;          // Raio do halo solar
    float GodRaysHaloIntensity = 1.0f;       // Intensidade da corona/halo
    float GodRaysSunAltitude = 1.0f;         // Altitude do sol [0=horizonte, 1=zenite]

    // Raios de Brilho / Glare (Luzes Artificiais e Neon)
    bool GlareRaysEnabled = false;
    float GlareRaysIntensity = 1.0f;
    float GlareRaysLength = 1.0f;
    float GlareRaysThreshold = 1.0f;

    // Light Shafts (feixes volumétricos em screen space). Independente dos
    // God Rays: enquanto os God Rays fazem um blur radial suave em torno do
    // sol, os Light Shafts marcham em direção ao sol respeitando o depth
    // buffer, produzindo feixes que "vazam" pelas bordas da geometria.
    bool LightShaftsEnabled = false;
    float LightShaftsIntensity = 1.0f;
    float LightShaftsDecay = 0.96f;
    float LightShaftsWeight = 0.45f;
    float LightShaftsSoftness = 0.35f;

    // Volumetric Light: scattering atmosférico integrado ao longo do raio de
    // visão em world space, usando a fase de Mie (Henyey-Greenstein) e a
    // visibilidade do sol. Complementa os efeitos em screen space dando
    // dispersão/atenuação no ar.
    bool VolumetricLightEnabled = false;
    float VolumetricLightIntensity = 1.0f;
    float VolumetricLightDensity = 0.06f;
    float VolumetricLightAnisotropy = 0.62f;
    float VolumetricLightMaxDistance = 120.0f;
    // 0 = quarter, 1 = half, 2 = three-quarter resolution per axis.
    int VolumetricResolution = 1;
    int VolumetricSteps = 16;
    // Height falloff is in inverse world units. Zero keeps uniform density.
    float VolumetricHeightFalloff = 0.0f;
    float VolumetricBaseHeight = 0.0f;
    float VolumetricDensityVariation = 0.0f;
    float VolumetricVariationScale = 0.1f;
    Vector3 VolumetricLightTint = Vector3(1.0f, 0.95f, 0.86f);

    // Lens Flare: reflexos luminosos produzidos pela incidência direta de uma
    // fonte intensa na lente da câmera (ghosts + estria anamórfica + halo).
    bool LensFlareEnabled = false;
    float LensFlareIntensity = 1.0f;
    int   LensFlareGhostCount = 6;
    float LensFlareGhostSpacing = 0.35f;
    float LensFlareStreakLength = 0.5f;
    float LensFlareHaloWidth = 0.4f;
    float LensFlareThreshold = 1.0f;
    Vector3 LensFlareTint = Vector3(1.0f, 0.92f, 0.8f);

    // Qualidade dedicada dos efeitos de luz (0=Baixa, 1=Média, 2=Alta,
    // 3=Ultra). Controla a contagem de amostras dos passes de raios/volumetria
    // independentemente da qualidade global da cena.
    int LightEffectsQuality = 2;
};

// Local lights used by the post-process volumetric pass. ShadowIndex refers
// to the matching point-shadow cubemap, or -1 for an unshadowed light.
struct VolumetricLocalLight {
    Vector3 Position = Vector3(0.0f, 0.0f, 0.0f);
    Vector3 Direction = Vector3(0.0f, -1.0f, 0.0f);
    Vector3 Color = Vector3(1.0f, 1.0f, 1.0f);
    float Intensity = 0.0f;
    float ScatteringIntensity = 1.0f;
    float Range = 1.0f;
    float InnerCos = 1.0f;
    float OuterCos = 0.0f;
    int Type = 0; // 0 point, 1 spot
    int ShadowIndex = -1;
};

constexpr int kMaxVolumetricLocalLights = 16;
constexpr int kMaxVolumetricLocalShadowMaps = 4;

struct BlendedSettings {
    GlobalLightingSettings    Global;
    ColorGradingSettings      Color;
    ToneMappingSettings       Tone;
    LUTSettings               Lut;
    BloomSettings             Bloom;
    VignetteSettings          Vignette;
    ChromaticAberrationSettings Chromatic;
    SharpenSettings           Sharpen;
    LensDistortionSettings    LensDistortion;
    FilmGrainSettings         FilmGrain;
    DoFSettings               DoF;
    MotionBlurSettings        MotionBlur;
};
