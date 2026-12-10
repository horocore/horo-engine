#pragma once

/** @file DecisionTaskPaletteTypes.h @brief Detached Decision palette choices and interactive draft. */

#include "Horo/AI/AISceneModel.h"
#include "Horo/AI/BehaviorTreeProperty.h"
#include "Horo/AI/DecisionIdentityValues.h"
#include "Horo/AI/DecisionPlanKind.h"
#include "Horo/AI/DecisionNodeRole.h"
#include "Horo/Assets/AssetId.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::AI {
    class BlackboardSchema;
    class DecisionBlackboardProviderMetadata;
}  // namespace Horo::AI

namespace Horo::Editor {
    /** @brief One exact saved Blackboard option available to the initial Decision source author. */
    struct DecisionSchemaChoice final {
        Assets::AssetId asset;
        std::string path;
    };

    /** @brief Authoring restrictions derived from the current provider catalog. */
    enum class DecisionPaletteAdmission : std::uint8_t {
        Allowed,
        UnsupportedRole,
        CapabilitiesUnavailable,
        PortWiringRequired,
        UnsupportedProperties,
        ImplementationUnavailable
    };

    /** @brief Inert label, exact identity and authoring status of a registered provider. */
    struct DecisionTaskChoice final {
        AI::DecisionNodeTypeId type;
        AI::DecisionProviderId provider;
        std::uint32_t version{};
        std::string label;
        bool queryOutput{};
        AI::AiCapabilitySet capabilities{};
        AI::DecisionDescriptorSourceKind source{AI::DecisionDescriptorSourceKind::Native};
        AI::DecisionNodeRole role{AI::DecisionNodeRole::Task};
        DecisionPaletteAdmission admission{DecisionPaletteAdmission::Allowed};
        std::vector<AI::BehaviorTreeProperty> editableProperties{};
    };

    /** @brief Exact current family choices and optional read-only compatibility evidence. */
    struct DecisionTaskPaletteCatalog final {
        std::span<const DecisionTaskChoice> choices;
        std::uint64_t revision{};
        const AI::DecisionBlackboardProviderMetadata *providers{};
        const AI::BlackboardSchema *schema{};
        bool allowQueryOutput{true};
        std::optional<AI::DecisionPlanKind> initialFamily; /**< Initial asset creation has no authored query wiring. */
    };

    /** @brief Owns the search and selection for one Decision task picker. */
    struct DecisionTaskPaletteDraft final {
        std::array<char, 128> search{};
        AI::DecisionNodeTypeId selected;
        std::uint64_t catalogRevision{};
        std::optional<AI::AiCapability> capability;
        std::optional<AI::DecisionDescriptorSourceKind> origin;
        std::optional<AI::DecisionNodeRole> role;
        bool verifiedCompatibleOnly{}; /**< Filters to choices verified for the exact family, provider and saved schema. */
        std::vector<AI::DecisionNodeTypeId> visibleTasks; /**< Ordered projection retained up to the provider catalog limit. */
        std::uint64_t visibleRevision{};                  /**< Changes when popup row ordinals change their meaning. */
    };
}  // namespace Horo::Editor
