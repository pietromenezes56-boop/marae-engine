#include "EditorObjects.h"
#include "../../Scene/Scene/Scene.h"
#include "../../Scene/Entity/Entity.h"

void EditorObjects::CreateDefaultObjects(
    Scene& scene)
{
    // Grid and axes are rendered by GridRenderer as editor guides.
    // They must not create scene entities or mesh resources.

    // Primeira abertura de uma cena/projeto: apresente iluminação pronta para
    // uso sem exigir que o usuário habilite um sistema avançado manualmente.
    // Cenas existentes com @lighting substituem estes valores ao carregar.
    bool hasGlobalLight = false;
    for (const Entity& entity : scene.GetEntities())
    {
        if (entity.IsGlobalLight())
        {
            hasGlobalLight = true;
            break;
        }
    }
    if (!hasGlobalLight)
    {
        LightingManager& lighting = scene.GetLightingManager();
        LightingSettings& settings = lighting.Settings;
        settings.Enabled = true;
        settings.DynamicShadows = true;
        settings.ContactShadows = true;
        settings.IndirectLighting = true;
        settings.EnvironmentLighting = true;
        settings.Quality = LightingQuality::Performance;
        settings.MaxShadowedLocalLights = 1;
        settings.IndirectIntensity = 0.25f;
        settings.ContactShadowStrength = 1.0f;
        settings.ContactShadowDistance = 0.75f;
        settings.ShadowDistance = 220.0f;
        settings.ShadowMapResolution = 1024;

        lighting.Sun.Direction = Vector3(-0.4f, -1.0f, -0.35f);
        lighting.Sun.Color = Vector3(1.0f, 0.96f, 0.88f);
        lighting.Sun.Intensity = 1.0f;
        lighting.Ambient.Color = Vector3(1.0f, 1.0f, 1.0f);
        lighting.Ambient.Intensity = 1.0f;
    }
    CreateGlobalLight(scene);
    CreateGlobalScript(scene);

    if (!hasGlobalLight)
    {
        for (Entity& entity : scene.GetEntities())
        {
            if (!entity.IsGlobalLight())
                continue;

            GlobalLightComponent& global = entity.GetGlobalLightComponent();
            global.Enabled = true;
            global.Brightness = 1.0f;
            global.Contrast = 1.0f;
            global.Saturation = 1.0f;
            global.Exposure = 0.0f;
            global.Gamma = 1.0f;
            global.ShadowStrength = 1.0f;
            // Sem vinheta nem tint de temperatura por padrao: a cena deve abrir
            // neutra, sem o circulo escuro da vinheta nem o tom amarelado.
            global.VignetteStrength = 0.0f;
            global.VignetteRadius = 0.72f;
            global.Temperature = 0.0f;
            global.Tint = 0.0f;
            // Projeto novo abre com ajuste neutro: sem tone mapping aplicado.
            global.ToneMapping = GlobalLightComponent::ToneMappingOperator::None;
            global.Lighting.CloudsEnabled = true;
            global.Lighting.CloudMovementEnabled = false;
            break;
        }
    }
}

void EditorObjects::CreateGlobalLight(Scene& scene)
{
    for (Entity& entity : scene.GetEntities())
    {
        if (entity.IsGlobalLight())
        {
            entity.GetMeshComponent().PrimitiveType = "None";
            entity.GetMeshComponent().MeshData = nullptr;
            entity.GetMeshComponent().MeshPath.clear();
            entity.RaycastTarget = false;
            entity.PhysicsEnabled = false;
            entity.ColliderEnabled = false;
            return;
        }
    }

    Entity& globalLight = scene.CreateEntity();
    globalLight.SetName("Global Light");
    globalLight.SetEditorOnly(true);
    globalLight.SetGlobalLight(true);
    // Global Light não deve ser alvo de raycast e não tem física
    globalLight.RaycastTarget = false;
    globalLight.PhysicsEnabled = false;
    globalLight.ColliderEnabled = false;
    globalLight.GetMeshComponent().PrimitiveType = "None";
    globalLight.GetMeshComponent().MeshData = nullptr;
    globalLight.GetMeshComponent().MeshPath.clear();
}

void EditorObjects::CreateGlobalScript(Scene& scene)
{
    for (Entity& entity : scene.GetEntities())
    {
        if (entity.IsGlobalScript())
        {
            entity.GetMeshComponent().PrimitiveType = "None";
            entity.GetMeshComponent().MeshData = nullptr;
            entity.GetMeshComponent().MeshPath.clear();
            entity.RaycastTarget = false;
            entity.PhysicsEnabled = false;
            entity.ColliderEnabled = false;
            return;
        }
    }

    Entity& globalScript = scene.CreateEntity();
    globalScript.SetName("Global Script");
    globalScript.SetEditorOnly(true);
    globalScript.SetGlobalScript(true);
    globalScript.RaycastTarget = false;
    globalScript.PhysicsEnabled = false;
    globalScript.ColliderEnabled = false;
    globalScript.GetMeshComponent().PrimitiveType = "None";
    globalScript.GetMeshComponent().MeshData = nullptr;
    globalScript.GetMeshComponent().MeshPath.clear();
}
