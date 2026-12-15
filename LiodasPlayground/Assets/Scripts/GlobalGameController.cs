using MaraeEngine;
using System;

/// <summary>
/// Global Script - Controlador central da cena (semelhante ao ServerScriptService do Roblox Studio).
/// Comanda o clima, cÃ©u, dia/noite e todas as entidades do mundo.
/// </summary>
public class GlobalGameController : ScriptBehaviour
{
    private Entity? globalLightEntity;
    private GlobalLightComponent? globalLight;

    public override void OnStart()
    {
        // Localiza a iluminaÃ§Ã£o global para controlar o clima e o cÃ©u
        globalLightEntity = GameObject.Find("Global Light");
        globalLight = globalLightEntity?.GetComponent<GlobalLightComponent>();
    }

    public override void OnUpdate(float dt)
    {
        // 1. Exemplo de controle do clima / cÃ©u:
        // if (globalLight != null)
        // {
        //     // globalLight.ambientIntensity = 0.5f;
        // }

        // 2. Exemplo de comando global para mover ou atualizar entidades:
        // Entity[] allMovable = GameObject.FindGameObjectsWithTag("Movable");
        // foreach (var item in allMovable)
        // {
        //     item.transform?.Translate(0f, 1f * dt, 0f);
        // }
    }
}
