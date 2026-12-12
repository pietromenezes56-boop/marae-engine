#pragma once
// ---------------------------------------------------------------------------
// AudioTypes.h — tipos públicos leves do sistema de áudio.
// Inclu?do por qualquer m?dulo sem puxar a implementa??o do AudioSystem.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <string>

// Handle de uma voice em reprodu??o
using AudioVoiceID = uint32_t;
static constexpr AudioVoiceID AUDIO_INVALID_VOICE = 0;

// N?mero m?ximo de voices simult?neas
static constexpr int AUDIO_MAX_VOICES = 64;

// Modelo de atenua??o 3D
enum class AudioAttenuationModel : uint8_t
{
    None        = 0,
    Linear      = 1,
    Inverse     = 2,   // padr?o OpenAL
    Exponential = 3,
};

// Resultado acústico calculado entre uma fonte e o listener.
// O ganho já combina transmissão, oclusão, obstru??o e caminhos difratados.
struct AudioAcousticMix
{
    float Gain = 1.0f;
    float Occlusion = 0.0f;
    float Obstruction = 0.0f;
    float Diffraction = 0.0f;
    float Transmission = 1.0f;
    float Filtering = 0.0f; // intensidade combinada habilitada para o LPF acústico
};
