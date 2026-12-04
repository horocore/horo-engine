#pragma once

/** @file ExtensionModuleRole.h @brief Authority roles declared by extension modules. */

#include <cstdint>

namespace Horo::Extensions {
    /** @brief Explicit authority granted to one extension module. */
    enum class ExtensionModuleRole : std::uint8_t {
        BackendCapability,
        EditorPresentation,
        HeadlessTooling,
        ScriptProvider,
        RuntimeParticipant,
    };
}  // namespace Horo::Extensions
