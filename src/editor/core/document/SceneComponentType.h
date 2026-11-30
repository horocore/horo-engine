#pragma once

#include <cstdint>

namespace Horo::Editor {
    /** @brief Types of optional authored components on a scene object. */
    enum class ComponentType : std::uint8_t {
        Camera,
        Light,
        TriggerVolume,
        AudioSource,
        AudioListener,
        CharacterController
    };
}  // namespace Horo::Editor
