#pragma once

/** @file ViewportSceneReview.h @brief Snapshot and drawing contract for local viewport scene review. */

#include "Horo/Math/SceneMath.h"
#include "ViewportSceneReviewDecision.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    class ILocalizationService;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Bounded impact shown beside the transient authored viewport. */
    struct AgentSceneReviewView final {
        /** @brief Names displayed before and after a proposed rename. */
        struct Rename final {
            std::uint64_t object{};
            std::string before;
            std::string after;
        };

        /** @brief Identity and current name of a target proposed for removal. */
        struct Removal final {
            std::uint64_t object{};
            std::string name;
        };

        /** @brief Identity, name and effective local pose of a proposed root object. */
        struct Creation final {
            std::uint64_t object{};
            std::string name;
            Math::Transform localTransform;
            std::optional<std::string> primitive; /**< Admitted catalog ID used to localize the mesh label. */
        };

        /** @brief Effective enabled-state change for an existing light on an authored object. */
        struct Light final {
            std::uint64_t object{};
            std::string name;
            bool enabled{};
        };

        /** @brief Before and after local pose of a target in the validated preview. */
        struct Transform final {
            std::uint64_t object{};
            std::string name;
            Math::Transform before;
            Math::Transform after;
        };

        std::uint64_t id{};
        std::size_t objectCount{};
        std::vector<Rename> renames;
        std::vector<Removal> removals;
        std::vector<Creation> creations;
        std::vector<Light> lights;
        std::vector<Transform> transforms;
        bool requiresSpatialWarning{};
        bool requiresCameraWarning{}; /**< Effective changes affect a committed Scene camera. */
        bool impactConfirmed{};
        bool hasSpatialPreview{};
        std::string workspaceIdentity; /**< Identity of the workspace instance that issued this review. */
    };

    /** @brief Remembers the review that last occupied the viewport's scrollable child. */
    struct ViewportSceneReviewScrollState final {
        std::optional<std::uint64_t> reviewId;
        std::string workspaceIdentity;
    };

    /** @brief Draws review evidence and local decisions in a bounded scrollable region of the viewport.
     * @param review Validated evidence borrowed for this draw only.
     * @param scrollState Presentation state owned by the viewport across draws.
     * @param fonts Borrowed fonts for the current frame.
     * @param localization Borrowed localization service for the current frame.
     * @return The detached decision for this review identity, or no action.
     */
    [[nodiscard]] std::optional<AgentSceneReviewDecision> DrawViewportSceneReview(const AgentSceneReviewView &review,
                                                                                  ViewportSceneReviewScrollState &scrollState,
                                                                                  const Theme::Fonts &fonts,
                                                                                  const ILocalizationService &localization);
}  // namespace Horo::Editor
