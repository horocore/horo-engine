#pragma once

/** @file PhysicsDebugSelection.h @brief Value-only navigation from copied Physics evidence to authored sources. */

#include "Horo/Physics/PhysicsDebugSnapshot.h"
#include "Horo/Physics/PhysicsDiagnostics.h"
#include "Horo/Physics/PhysicsSceneActivation.h"
#include "Horo/Runtime/Scene/PhysicsSceneComponents.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Horo::Editor {
    /**
     * @brief Current activation bindings and matching authored projection for one synchronous lookup.
     * @pre The caller keeps all spans and nested component storage immutable and alive through the call.
     * Refresh the entire projection after activation, publication or document edits. Slot bindings alone
     * cannot prove whether an authored component was replaced in an unpublished document revision.
     */
    struct PhysicsDebugSelectionContext final {
        Physics::PhysicsWorldId world;
        std::uint64_t sceneGeneration{};
        Physics::PhysicsPublishedTick published;
        std::span<const Physics::PhysicsSceneBodyBinding> bodies;
        std::span<const Physics::PhysicsSceneShapeBinding> shapes;
        std::span<const Physics::PhysicsSceneConstraintBinding> constraints;
        std::span<const Runtime::PhysicsSceneComponentView> objects;
    };

    /** @brief Stable outcomes for presentation without parsing diagnostic text. */
    enum class PhysicsDebugSelectionStatus : std::uint8_t {
        Resolved,
        Missing,
        Stale,
        Ambiguous,
        Invalid,
        Unsupported
    };

    /**
     * @brief Copied navigation identities. Only Resolved carries targets. Object-only and asset-only
     * diagnostics leave component identity empty. Asset identity does not assert catalog residency.
     */
    struct PhysicsDebugSelection final {
        PhysicsDebugSelectionStatus status{PhysicsDebugSelectionStatus::Missing};
        Runtime::SceneObjectId object{};
        Runtime::PhysicsComponentId component{};
        std::uint64_t componentGeneration{};
        std::optional<Assets::AssetId> asset{};
    };

    /** @brief Require an explicit side when a row contains two independently navigable sources. */
    enum class PhysicsDebugEndpoint : std::uint8_t {
        Row,
        First,
        Second
    };

    /**
     * @brief Resolves a copied row against the current world, completed tick and publication revision.
     * @param context Borrowed coherent projection. @param snapshot Borrowed immutable snapshot.
     * @param category Captured row category. @param index Zero-based index within that category.
     * @param endpoint The selected side for pairs, or Row for a single source.
     * @return Owned source identities or a reason navigation is unavailable. Pairs require an explicit endpoint choice.
     */
    [[nodiscard]] PhysicsDebugSelection ResolvePhysicsDebugSelection(const PhysicsDebugSelectionContext &context,
                                                                     const Physics::PhysicsDebugSnapshot &snapshot,
                                                                     Physics::PhysicsDebugCategory category, std::size_t index,
                                                                     PhysicsDebugEndpoint endpoint = PhysicsDebugEndpoint::Row) noexcept;

    /**
     * @brief Resolves typed context from a copied Physics diagnostic without retaining or parsing its message.
     * @param context Borrowed current projection. @param diagnostic Borrowed diagnostic for this call only.
     * @return Owned identities or an inert failure. A stale handle never falls back to another source.
     */
    [[nodiscard]] PhysicsDebugSelection ResolvePhysicsDiagnosticSelection(const PhysicsDebugSelectionContext &context,
                                                                          const Physics::PhysicsDiagnosticRecord &diagnostic) noexcept;
}  // namespace Horo::Editor
