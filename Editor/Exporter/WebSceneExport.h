#pragma once

#include <string>

// ---------------------------------------------------------------------------
// WebSceneExport
//
// Converte um arquivo .scene da Marae (formato texto por blocos) em um JSON
// autocontido (web_scene.json) consumido pelo runtime web em JavaScript.
// Apenas os dados necessários para renderização são extraídos: transform,
// cor, primitiva/malha, material, luzes e câmera. Física, scripts, UI,
// áudio, partículas, IA e animação não fazem parte do formato web.
// ---------------------------------------------------------------------------
namespace WebSceneExport
{
    // Gera o JSON da cena. Retorna false e preenche errorMessage em falha.
    bool ExportSceneToJson(const std::string& scenePath,
                           std::string& jsonOut,
                           std::string& errorMessage);
}
