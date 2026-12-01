#pragma once

/** @file SceneConflictCompareModalFactory.h @brief Read-only presentation for a captured external scene conflict. */

#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Foundation/Result.h"
#include "editor/core/document/SceneObjectComparison.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Horo {
    class CancellationToken;
    class JobSystem;
}  // namespace Horo

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief Displayed object rows and summary for one captured scene conflict. */
    struct SceneConflictComparisonProjection {
        std::vector<SceneObjectComparison> objects;
        std::size_t addedOnDisk{};
        std::size_t removedFromDisk{};
        std::size_t modified{};
        bool hasDifferences{}; /**< Includes differences in authored values outside the displayed object rows. */
    };

    /** @brief Produces a detached comparison from owned inputs on a background worker. */
    using SceneConflictComparisonLoader = std::function<Result<SceneConflictComparisonProjection>(const CancellationToken &)>;

    /**
     * @brief Creates a read-only comparison modal that starts its load when opened.
     * @param context Borrowed presentation context that outlives the modal.
     * @param jobs Borrowed job system that outlives the modal.
     * @param displayPath UTF-8 scene path for display.
     * @param load One-shot callable with owned comparison inputs. It receives the modal's cancellation token.
     * @return Unopened presentation owned by the caller until transferred to the modal host.
     */
    [[nodiscard]] std::unique_ptr<EditorModal> MakeSceneConflictCompareModal(const EditorGuiContext &context, JobSystem &jobs,
                                                                             std::string displayPath, SceneConflictComparisonLoader load);
}  // namespace Horo::Editor
