#pragma once
/** @file InspectorExtensionEdit.h @brief Owner-fenced user intent from a validated restricted inspector projection. */
#include "Horo/Editor/InspectorBehaviorTarget.h"
#include "Horo/Extensions/EditorSurfaceDescriptor.h"
#include "Horo/Gameplay/BehaviorField.h"
#include "Horo/Gameplay/BehaviorTypeId.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Horo::Editor {
    /** @brief Typed user edit; every identity and declared field is re-resolved by the real controller before one document transaction. */
    struct InspectorExtensionEdit final {
        Extensions::EditorSurfaceProviderIdentity provider;
        std::string surface;
        Gameplay::BehaviorTypeId behavior;
        std::uint32_t schemaVersion{};
        std::uint64_t documentGeneration{};
        std::uint64_t behaviorRegistryRevision{};
        std::uint64_t documentRevision{};
        std::uint64_t selectionRevision{};
        std::vector<InspectorBehaviorTarget> targets;
        std::string field;
        Gameplay::BehaviorFieldValue value;
    };
}  // namespace Horo::Editor
