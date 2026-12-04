#pragma once

/** @file NavigationViewportGeometry.h @brief Owned Navigation geometry and its exact publication evidence. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Editor/NavigationOverlayFilter.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Math/SceneVector.h"
#include "Horo/Navigation/NavMeshData.h"
#include "Horo/Navigation/NavigationBakeScopeId.h"
#include "Horo/Scene/SceneObjectId.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Application {
    struct NavigationSceneBakeSource;
}

namespace Horo::Navigation {
    struct NavigationCookedTileSet;
}

namespace Horo::Editor {
    /** @brief Closed retained line/triangle primitive with each point and identity stored by value. */
    struct NavigationOverlayPrimitive final {
        NavigationOverlayKind kind{};
        NavigationOverlayValidity validity{};
        Navigation::NavigationAgentProfileId profile;
        Navigation::SurfaceId surface;
        Navigation::SurfaceId otherSurface; /**< Link destination. Surface filtering admits either endpoint. */
        Navigation::NavigationAreaId area;
        SceneSource::SceneObjectId object; /**< Saved authored owner, absent for generated geometry. */
        Navigation::NavigationModifierId modifier;
        Navigation::NavigationLinkId link;
        std::optional<Navigation::NavMeshTileKey> tile; /**< Exact generated tile, absent for authored geometry. */
        std::uint32_t polygonIndex{};                   /**< Tile-local canonical index for walkable faces. */
        std::array<Math::Vec3, 3> points{};
        bool triangle{};
        bool bidirectional{};
    };

    /** @brief Geometry and publication identity for one Scene namespace. */
    struct NavigationOverlayScene final {
        std::filesystem::path path;
        Navigation::NavigationBakeScopeId scope;
        Sha256Digest sourceDigest{}; /**< Exact saved Scene byte identity. */
        std::vector<NavigationOverlayPrimitive> primitives;
    };

    /** @brief Hard capture and retained-geometry ceilings with explicit deterministic truncation. */
    struct NavigationOverlayBudget final {
        std::size_t maximumPrimitives{16'384};
        std::size_t maximumWork{262'144};
        static constexpr std::size_t HardMaximumPrimitives = 65'536;
        static constexpr std::size_t HardMaximumWork = 1'048'576;
    };

    /** @brief Immutable capture that owns the geometry independently of source and provider lifetimes. */
    class NavigationViewportSnapshot final {
    public:
        /** @brief Copies saved authored bounds, modifier volumes and links into canonical world geometry.
         * @param scenes Exact saved Scene captures.
         * @param definition Explicit selected definition.
         * @param budget Positive hard-bounded work and storage policy.
         * @return Immutable owned evidence or typed invalid or capacity failure. Truncated captures remain inspectable.
         * @throws std::bad_alloc if bounded capture storage cannot be allocated.
         */
        [[nodiscard]] static Result<std::shared_ptr<const NavigationViewportSnapshot>> Capture(
            std::span<const Application::NavigationSceneBakeSource> scenes, Assets::AssetId definition,
            NavigationOverlayBudget budget = {});

        /** @brief Copies neutral cooked polygons, tile edges and generated links beside saved authored evidence.
         * @param authored Existing immutable saved capture.
         * @param tiles Verified complete cooked publication.
         * @param budget Aggregate storage and work ceilings, including retained authored primitives.
         * @return Independent immutable geometry valid after the borrowed topology is released.
         * @throws std::bad_alloc if bounded copied geometry cannot be allocated.
         */
        [[nodiscard]] static Result<std::shared_ptr<const NavigationViewportSnapshot>> WithCooked(
            const NavigationViewportSnapshot &authored, const Navigation::NavigationCookedTileSet &tiles,
            NavigationOverlayBudget budget = {});

        /** @brief Reads owned Scene-qualified geometry. @return Immutable rows valid for this snapshot lifetime. */
        [[nodiscard]] std::span<const NavigationOverlayScene> Scenes() const noexcept {
            return scenes_;
        }

        /** @brief Reports capture work or storage truncation. @return True when evidence was omitted. */
        [[nodiscard]] bool Truncated() const noexcept {
            return truncated_;
        }

        /** @brief Reads exact cooked input evidence, independently of saved Scene digests.
         * @return Cooked fingerprint when present. An authored-only capture returns an empty value.
         */
        [[nodiscard]] const std::optional<Sha256Digest> &CookedFingerprint() const noexcept {
            return cookedFingerprint_;
        }

    private:
        std::optional<Sha256Digest> cookedFingerprint_;
        std::vector<NavigationOverlayScene> scenes_;
        bool truncated_{};
    };
}  // namespace Horo::Editor
