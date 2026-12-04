#pragma once

/** @file InspectorProviderApproval.h @brief Document-owned approval for a contributed Inspector surface. */
#include "Horo/Extensions/EditorSurfaceDescriptor.h"
#include "Horo/Gameplay/BehaviorTypeId.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Horo::Extensions {
    struct EditorInspectorDefinition;
}

namespace Horo::Editor {
    /** @brief Document-owner approval for an exact provider declaration, behavior schema and field set. */
    struct InspectorProviderApproval final {
        Extensions::EditorSurfaceProviderIdentity provider;
        std::string surface;
        Gameplay::BehaviorTypeId behavior;
        std::uint32_t schemaVersion{};
        std::uint64_t documentGeneration{};
        std::uint64_t behaviorRegistryRevision{};
        std::vector<std::string> fields;
        std::shared_ptr<const Extensions::EditorInspectorDefinition> declaration;
    };
}  // namespace Horo::Editor
