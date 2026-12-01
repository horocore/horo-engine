#pragma once

/** @file InspectorBehaviorTarget.h @brief Exact attachment selection for Inspector behavior edits. */

#include "Horo/Gameplay/BehaviorInstanceId.h"
#include "Horo/Scene/SceneObjectId.h"

#include <cstddef>

namespace Horo::Editor {
    /** @brief Maximum number of exact attachments admitted for one Inspector edit. */
    inline constexpr std::size_t MaximumInspectorBehaviorSelection = 256;

    /** @brief Exact attachment chosen by the editor's selection owner, never by an extension callback. */
    struct InspectorBehaviorTarget final {
        SceneSource::SceneObjectId object;
        Gameplay::BehaviorInstanceId attachment;
        bool operator==(const InspectorBehaviorTarget &) const = default;
    };
}  // namespace Horo::Editor
