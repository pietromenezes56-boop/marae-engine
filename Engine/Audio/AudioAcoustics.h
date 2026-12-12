#pragma once
// ---------------------------------------------------------------------------
// AudioAcoustics - propaga??o sonora geom?trica entre fontes e listener.
//
// Avalia oclusão, obstru??o, transmissão e difra??o aproximada entre uma
// entidade emissora e a posi??o do listener, percorrendo os obst?culos
// acústicos da cena (AudioAcousticGeometryEnabled + AudioOccluder).
// ---------------------------------------------------------------------------

#include "AudioTypes.h"
#include <glm/glm.hpp>

class Scene;
class Entity;

namespace AudioAcoustics
{
    // Calcula o mix ac?stico de uma fonte em rela??o ao listener.
    // Retorna Gain=1 (sem atenua??o) quando a propaga??o est? desativada.
    AudioAcousticMix Evaluate(const Scene& scene,
                              const Entity& source,
                              const glm::vec3& listenerPosition);
}
