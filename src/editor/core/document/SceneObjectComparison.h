#pragma once

/** @file SceneObjectComparison.h @brief Detached authored-object differences keyed by scene identity. */

#include "Horo/Scene/SceneObjectId.h"

#include <cstdint>
#include <string>

namespace Horo::Editor {
    /** @brief Direction of one canonical-disk difference relative to the active document. */
    enum class SceneObjectComparisonKind : std::uint8_t {
        AddedOnDisk,
        RemovedFromDisk,
        Modified,
    };

    /** @brief Semantic authored fields that differ for one stable scene object. */
    struct SceneObjectDifferenceFields {
        bool name{};
        bool parent{};
        bool transform{};
        bool primitive{};
        bool asset{};
        bool components{};
        bool editorState{};
        bool generatedOwnership{};

        /** @brief Reports whether at least one authored field differs. */
        [[nodiscard]] constexpr bool Any() const noexcept {
            return name || parent || transform || primitive || asset || components || editorState || generatedOwnership;
        }
    };

    /** @brief Read-only comparison row keyed by stable scene-object identity. */
    struct SceneObjectComparison {
        SceneSource::SceneObjectId id;
        SceneObjectComparisonKind kind{SceneObjectComparisonKind::Modified};
        std::string documentName;
        std::string diskName;
        SceneObjectDifferenceFields fields;
    };
}  // namespace Horo::Editor
