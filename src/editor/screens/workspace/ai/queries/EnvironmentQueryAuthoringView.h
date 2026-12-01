#pragma once

/** @file EnvironmentQueryAuthoringView.h @brief Detached Environment Query document controls and draft state. */

#include "EnvironmentQueryChannelChoice.h"
#include "EnvironmentQueryWorkspaceIntents.h"
#include "Horo/AI/EnvironmentQuerySchema.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor {
    class ILocalizationService;

    /** @brief Borrows the active query's source, authoring settings and available actions for one draw. */
    struct EnvironmentQueryAuthoringFrame final {
        EnvironmentQueryDocumentFence fence;
        const AI::EnvironmentQueryAsset &query;
        std::span<const PhysicsQueryChannelChoice> channels;
        const AI::BuiltinPointQuerySettings *point{};
        const AI::BuiltinPerceptionQuerySettings *perception{};
        const AI::QuerySchemaRegistry *schema{};
        const std::shared_ptr<const DocumentRecoveryRecord> &recovery;
        bool dirty{};
        bool canUndo{};
        bool canRedo{};
        bool conflict{};
        bool hasDiagnostic{};
    };

    /** @brief A submitted edit and whether its recovery or conflict action ends the document draw. */
    struct EnvironmentQueryAuthoringOutput final {
        std::optional<EnvironmentQueryEditRequest> edit;
        bool skipPreview{};
    };

    /** @brief Owns transient query form drafts and emits edits for the document owner. */
    class EnvironmentQueryAuthoringView final {
    public:
        /**
         * @brief Binds the editor presentation services for the view lifetime.
         * @param localization Service resolving the current locale.
         * @param fonts Editor theme fonts.
         */
        EnvironmentQueryAuthoringView(const ILocalizationService &localization, const Theme::Fonts &fonts) noexcept;

        /**
         * @brief Draws the active query form against an immutable source revision.
         * @param frame Current query, settings and recovery evidence, borrowed until return.
         * @return The submitted edit, fenced to the displayed document, and whether to finish drawing.
         */
        [[nodiscard]] EnvironmentQueryAuthoringOutput Draw(const EnvironmentQueryAuthoringFrame &frame);

    private:
        /** @brief Transient wide-value controls preserve invalid or as-yet-unapplied input. */
        struct Fields final {
            struct Distance final {
                AI::QueryStageId stage;
                std::uint64_t radius{};
                bool preferNearer{};
                std::uint64_t weight{};
                AI::QueryContextId center;
                std::vector<AI::QueryPointContextOption> centers;
                AI::QueryDistanceScoreResponse response;
            };

            struct GameplayProperty final {
                AI::QueryPropertyDescriptor descriptor;
                AI::QueryPropertyData value;
                bool included{};
                bool validHex{true};
                std::array<char, AI::EnvironmentQuerySchemaLimits::CanonicalBytes * 2 + 1> hex{};
            };

            EnvironmentQueryDocumentFence fence;
            AI::QueryTestId gameplayTest;
            AI::QueryStageId gameplayStage;
            std::vector<GameplayProperty> gameplayProperties;
            std::uint64_t step{};
            std::uint64_t outer{};
            std::uint64_t inner{};
            std::uint64_t maximum{};
            bool annulus{};
            bool currentlySensed{};
            AI::QueryContextId center;
            std::vector<Distance> distances;
            std::uint64_t newDistanceRadius{};
            std::optional<AI::QueryPointVisibilityStageSettings> visibility;
            std::optional<AI::QueryPointNavigationStageSettings> navigation;
            Physics::PhysicsQueryChannelId queryChannel;
            bool preferPathCost{};
            double pathCostCeiling{100};
            std::uint64_t pathCostWeight{1};
            bool providerRoom{};
            std::string widgetId;
            std::vector<Math::WorldCoordinate64> authoredPoints;
            bool navigationSurface{};
            std::uint64_t surfaceRadius{};
            std::uint64_t surfaceMaximum{};

            /** @brief Checks all editable fields before narrowing user input. */
            [[nodiscard]] bool IsValid() const;
            /** @brief Checks the draft path cost scoring settings. */
            [[nodiscard]] bool IsPathScoringValid() const noexcept;
            /** @brief Converts the validated controls to an owning authoring request. */
            [[nodiscard]] AI::BuiltinPointQuerySettings Capture() const;
        };

        /** @brief Edits the ordered point inventory within the native schema's bounds. */
        void DrawAuthoredPointFields(Fields &fields) const;
        /** @brief Draws the controls for the document's current generator. */
        void DrawPointGeneratorFields(Fields &fields, const AI::BuiltinPointQuerySettings &current) const;
        /** @brief Draws the score direction and curve of one enabled distance stage. */
        void DrawDistanceResponse(AI::QueryDistanceScoreResponse &response) const;
        /** @brief Draws the existing distance stages and returns the identity selected for removal. */
        [[nodiscard]] std::optional<AI::QueryStageId> DrawDistanceStages(Fields &fields) const;
        /** @brief Draws external provider choices and emits at most one structural edit. */
        [[nodiscard]] EnvironmentQueryStageChange DrawProviderStages(Fields &fields,
                                                                     std::span<const PhysicsQueryChannelChoice> channels) const;
        /** @brief Draws native point-test editing using only inert descriptors and authored properties. */
        [[nodiscard]] EnvironmentQueryStageChange DrawGameplayQueryTests(const EnvironmentQueryAuthoringFrame &frame, Fields &fields,
                                                                         bool editable) const;
        /** @brief Draws choices for editing an authored native stage or appending another installed test. */
        void DrawGameplayQuerySelection(const EnvironmentQueryAuthoringFrame &frame, Fields &fields) const;
        /** @brief Edits one typed gameplay property and reports whether its current input can be applied. */
        [[nodiscard]] bool DrawGameplayQueryProperty(Fields::GameplayProperty &field) const;
        /** @brief Seeds typed property drafts from the selected descriptor and authored stage. */
        static void SelectGameplayQueryTest(Fields &fields, const AI::QueryTestDescriptor &descriptor, const AI::QueryAssetStage *stage);
        /** @brief Draws typed Perception controls against the current document revision. */
        void DrawPerceptionSettings(const EnvironmentQueryAuthoringFrame &frame, std::optional<EnvironmentQueryEditRequest> &edit);
        /** @brief Draws revision-fenced save and history commands shared by editable query kinds. */
        void DrawHistory(const EnvironmentQueryAuthoringFrame &frame, std::optional<EnvironmentQueryEditRequest> &edit) const;
        /** @brief Draws point settings and emits a single revision-fenced edit or history action. */
        void DrawPointSettings(const EnvironmentQueryAuthoringFrame &frame, std::optional<EnvironmentQueryEditRequest> &edit);
        /** @brief Draws recovery and external-change actions, preferring recovery when both are submitted. */
        [[nodiscard]] std::optional<EnvironmentQueryEditRequest> DrawRecoveryAndConflict(const EnvironmentQueryAuthoringFrame &frame) const;

        const ILocalizationService &m_localization;
        const Theme::Fonts &m_fonts;
        Fields m_fields;
    };
}  // namespace Horo::Editor
