#pragma once
#include "glm/vec3.hpp"

namespace IWXMVM::Types
{
    struct Sun
    {
        glm::vec3 color;
        glm::vec3 direction;
        float brightness;
        // the sky's turn about the up axis, degrees (Features_SkyRotation; T6's r_skyRotation)
        float skyRotation = 0.0f;
    };

    // A map's fog (Features_Fog): nothing nearer than start is fogged, and half of what is halfDistance past it
    struct Fog
    {
        glm::vec3 color{0.5f, 0.5f, 0.5f};
        float start = 0.0f;           // game units
        float halfDistance = 5000.0f;  // game units
        float maxOpacity = 1.0f;      // 0 to 1: how much the farthest things are fogged
    };
}  // namespace IWXMVM::Types