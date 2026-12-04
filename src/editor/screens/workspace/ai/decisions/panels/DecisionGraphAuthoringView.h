#pragma once

/** @file DecisionGraphAuthoringView.h @brief Detached Decision topology and task property controls. */

#include "DecisionDocumentIntents.h"
#include "Horo/AI/BehaviorTree.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocumentFence.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Horo::AI {
    struct StateMachineState;
    struct UtilityDecisionOption;
}  // namespace Horo::AI

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor {
    class ILocalizationService;
    struct BehaviorTreeQueryReview;

    /** @brief Installed Task contracts and the generation that admitted their editable properties. */
    struct DecisionTaskPropertyCatalog final {
        std::span<const DecisionTaskChoice> choices;
        std::uint64_t revision{};
    };

    /** @brief Borrows the editable tree, available choices and saved reviews for one draw. */
    struct BehaviorTreeAuthoringFrame final {
        DecisionGraphDocumentFence fence;
        Assets::AssetId asset;
        const AI::BehaviorTreeAsset &tree;
        std::span<const DecisionTaskChoice> propertyChoices;
        DecisionTaskPaletteCatalog palette;
        std::span<const DecisionSchemaChoice> subtrees;
        std::span<const DecisionSchemaChoice> queries;
        const BehaviorTreeSubtreeReview *subtreeReview{};
        const BehaviorTreeQueryReview *queryReview{};
        std::uint64_t registryRevision{};
        bool subtreeReviewStale{};
        bool dirty{};
        bool canUndo{};
        bool canRedo{};
    };

    /** @brief Owns transient authoring drafts and emits typed edits to the document host. */
    class DecisionGraphAuthoringView final {
    public:
        /** @brief Borrows localization and fonts for the lifetime of the view.
         * @param localization Labels and diagnostics for the editor controls.
         * @param fonts Editor theme fonts.
         */
        DecisionGraphAuthoringView(const ILocalizationService &localization, const Theme::Fonts &fonts) noexcept;

        /** @brief Adopts a selection from the canvas in the currently presented tree.
         * @param instance Open document instance presented by the canvas.
         * @param node Optional newly selected node. An absent value preserves the current tree selection.
         */
        void SelectBehaviorTreeNode(DocumentInstanceId instance, std::optional<AI::DecisionNodeId> node);

        /** @brief Reads the last selection for locating it on the canvas.
         * @param instance Open document instance being presented.
         * @return Selected node, or an invalid ID if the instance has no retained selection.
         */
        [[nodiscard]] AI::DecisionNodeId SelectedBehaviorTreeNode(DocumentInstanceId instance) const noexcept;

        /** @brief Draws the Behavior Tree panel and its reviewed query output controls.
         * @param frame Current immutable tree and the evidence it can display.
         * @param textInputOwned Set when a local text field owns input. Earlier ownership is retained.
         * @return An edit fenced to the displayed tree revision if the user submitted one.
         */
        [[nodiscard]] std::optional<BehaviorTreeEditRequest> DrawBehaviorTree(const BehaviorTreeAuthoringFrame &frame,
                                                                              bool &textInputOwned);

        /** @brief Draws the exact installed actions and typed override controls on the selected state.
         * @param fence Open document revision presenting the state.
         * @param state Authored state and its provider action bindings.
         * @param catalog Current installed property contracts.
         * @param textInputOwned Set when a local text field owns input. Earlier ownership is retained.
         * @return A fenced property edit for the selected state and action phase if the user submitted one.
         */
        [[nodiscard]] std::optional<StateMachineEditRequest> DrawStateMachineTaskProperties(DecisionGraphDocumentFence fence,
                                                                                            const AI::StateMachineState &state,
                                                                                            DecisionTaskPropertyCatalog catalog,
                                                                                            bool &textInputOwned);

        /** @brief Draws the selected Utility option's authored properties and typed override controls.
         * @param fence Open document revision presenting the option.
         * @param option Authored option and its provider binding.
         * @param catalog Current installed property contracts.
         * @param textInputOwned Set when a local text field owns input. Earlier ownership is retained.
         * @return A fenced property edit for this option if the user submitted one.
         */
        [[nodiscard]] std::optional<UtilityGraphEditRequest> DrawUtilityTaskProperties(DecisionGraphDocumentFence fence,
                                                                                       const AI::UtilityDecisionOption &option,
                                                                                       DecisionTaskPropertyCatalog catalog,
                                                                                       bool &textInputOwned);

    private:
        /** @brief Stores the selected authored node and installed Task for one open tree. */
        struct BehaviorTreeSelection final {
            DocumentInstanceId instance;
            Assets::AssetId subtree;
            AI::DecisionNodeId node;
            DecisionTaskPaletteDraft palette;
        };

        /** @brief Stores query input for one exact task and graph revision. */
        struct BehaviorTreeQuerySelection final {
            DocumentInstanceId instance;
            AI::DecisionNodeId node;
            std::uint64_t revision{};
            std::optional<DecisionTaskSelection> task;
            Assets::AssetId source;
            AI::BlackboardKeyId key;
            std::string timeout;
            std::string scope;
        };

        /** @brief Typed property draft scoped to an exact binding, document revision and Task catalog generation. */
        struct TaskPropertyDraft final {
            DecisionGraphDocumentFence fence;
            AI::DecisionNodeId node;
            std::uint64_t catalogRevision{};
            AI::BehaviorTreePropertyId property;
            AI::BehaviorTreeNodeId reference;
            bool checked{};
            std::array<char, AI::BehaviorTreeAssetHardLimits::PropertyBytes + 1> text{};
            std::string fieldScope;

            /** @brief Seeds widget state from the effective value of a newly selected property. */
            void Select(const AI::BehaviorTreeProperty &effective);
        };

        /** @brief Authored property owner and the descriptor version range it accepts. */
        struct TaskPropertyBinding final {
            AI::DecisionNodeId node;
            AI::DecisionNodeTypeId type;
            AI::DecisionVersionRange versions;
            std::span<const AI::BehaviorTreeProperty> properties;
        };

        /** @brief An explicitly submitted property change for the installed task descriptor. */
        struct TaskPropertyIntent final {
            DecisionTaskSelection task;
            DecisionTaskPropertyEdit property;
        };

        /** @brief Draws the saved query review and output controls for a selected or newly appended Task. */
        std::optional<BehaviorTreeEditRequest> DrawBehaviorTreeQueryOutput(const BehaviorTreeAuthoringFrame &frame,
                                                                           const AI::BehaviorTreeNode &node, bool &textInputOwned,
                                                                           std::optional<DecisionTaskSelection> task = {});

        /** @brief Draws the reviewed key and tick fields and returns a valid timeout. */
        std::optional<std::uint32_t> DrawBehaviorTreeQueryFields(const BehaviorTreeQueryReview &review, bool &textInputOwned);

        /** @brief Draws explicit review and application controls for the selected saved subtree. */
        std::optional<BehaviorTreeEditRequest> DrawBehaviorTreeSubtree(const BehaviorTreeAuthoringFrame &frame,
                                                                       const AI::BehaviorTreeNode &node, bool canAppend);

        /** @brief Offers the installed Task's supported overrides through the shared controls. */
        [[nodiscard]] std::optional<TaskPropertyIntent> DrawTaskPropertyEditor(DecisionGraphDocumentFence fence,
                                                                               AI::DecisionPlanKind family,
                                                                               DecisionTaskPropertyCatalog catalog,
                                                                               const TaskPropertyBinding &binding,
                                                                               std::span<const AI::BehaviorTreeNode> references,
                                                                               TaskPropertyDraft &draft, bool &textInputOwned) const;

        /** @brief Draws the selected typed field and returns an explicitly applied, valid value. */
        [[nodiscard]] std::optional<AI::BehaviorTreePropertyValue> DrawTaskPropertyValue(const AI::BehaviorTreeProperty &effective,
                                                                                         std::string_view label, std::size_t textLimit,
                                                                                         std::span<const AI::BehaviorTreeNode> references,
                                                                                         TaskPropertyDraft &draft,
                                                                                         bool &textInputOwned) const;

        const ILocalizationService &m_localization;
        const Theme::Fonts &m_fonts;
        BehaviorTreeSelection m_treeSelection;
        BehaviorTreeQuerySelection m_querySelection;
        TaskPropertyDraft m_treeTaskProperty;
        TaskPropertyDraft m_utilityTaskProperty;
        std::array<TaskPropertyDraft, static_cast<std::size_t>(StateMachineTaskPhase::Count)> m_stateTaskProperties;
    };
}  // namespace Horo::Editor
