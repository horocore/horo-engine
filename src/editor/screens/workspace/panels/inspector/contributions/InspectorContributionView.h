#pragma once
/** @file InspectorContributionView.h @brief Cached real-owner inspector projection through shared FormKit and editor controls. */
#include "Horo/Editor/InspectorBehaviorTarget.h"
#include "Horo/Extensions/EditorInspectorHost.h"
#include "Horo/Gameplay/BehaviorTypeId.h"
#include "InspectorContributionPresentation.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Gameplay {
    struct BehaviorComponent;
    struct BehaviorDescriptor;
}  // namespace Horo::Gameplay

namespace Horo::Editor {
    struct EditorGuiContext;
    struct EditorWorkspaceViewModel;
    struct EditorWorkspaceViewCommandData;
    struct InspectorContributionSnapshot;

    /** @brief Owner-lane view; host/theme outlive the panel and no provider executes in traversal. */
    class InspectorContributionView final {
    public:
        /** @brief Borrows explicit composed host and current immutable-theme view for this panel attachment. */
        InspectorContributionView(Extensions::EditorInspectorHost &host, const Extensions::EditorThemeFrame &theme);
        /** @brief Applies the real panel/workspace input decision and discards previews when ownership is withdrawn. */
        void SetInputAdmitted(bool admitted) noexcept;
        /** @brief Rebuilds only on actual owner/selection/provider revisions, before default controls decide their fallback coverage. */
        void Synchronize(const EditorWorkspaceViewModel &model, std::span<const SceneSource::SceneObjectId> selection);
        /** @brief Prepares validated current geometry before allowing custom fields to replace their generic controls.
         * @param attachment Primary attachment identity in the current GUI window.
         * @return Admitted covered field names until Synchronize; empty means retain the complete generic inspector.
         */
        [[nodiscard]] std::span<const std::string> CoveredFields(Gameplay::BehaviorInstanceId attachment);
        /** @brief Draws one primary attachment's validated custom controls and queues only typed owner-fenced user intent. */
        void Draw(Gameplay::BehaviorInstanceId attachment, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        /** @brief Draws actual common selected behavior schemas for multi-edit; ambiguous repeated attachments stay unsupported. */
        void DrawMulti(EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        /** @brief Borrows current semantic hooks until synchronization; revoked providers expose no records. */
        [[nodiscard]] std::span<const Extensions::EditorUiAccessibleNode> Accessibility(std::string_view surface) const;

    private:
        struct Entry final {
            Extensions::EditorInspectorContribution contribution;
            Gameplay::BehaviorTypeId behavior;
            std::uint32_t schemaVersion{};
            std::vector<InspectorBehaviorTarget> targets;
            std::vector<std::string> covered;
            InspectorContributionDraft presentation;
            bool enabled{};
            bool approved{};
            Gameplay::BehaviorInstanceId primaryAttachment;
        };

        /** @brief Rebuilds the cached contribution projection from the current borrowed snapshot. */
        void SynchronizeProjection(const InspectorContributionSnapshot &snapshot, std::span<const SceneSource::SceneObjectId> selection);
        /** @brief Copies and validates common actual owner values into a declaration; returns no entry on schema/type mismatch. */
        [[nodiscard]] std::optional<Entry> Capture(const Extensions::EditorInspectorContribution &contribution,
                                                   const Gameplay::BehaviorDescriptor &descriptor,
                                                   const Gameplay::BehaviorComponent &primary,
                                                   const InspectorContributionSnapshot &snapshot,
                                                   std::span<const SceneSource::SceneObjectId> selection) const;
        /** @brief Validates one actual selected schema and copies exact/mixed scalar values into its admitted primitives. */
        [[nodiscard]] bool CaptureValues(Entry &entry, const Gameplay::BehaviorDescriptor &descriptor,
                                         const Gameplay::BehaviorComponent &behavior, const InspectorContributionSnapshot &snapshot) const;
        /** @brief Rechecks availability at the point of use and clears retained controls when a provider disappears. */
        [[nodiscard]] bool ObserveAvailability(Entry &entry) const noexcept;
        /** @brief Validates a gesture against the exact declaration and emits a command fenced by the displayed publication. */
        [[nodiscard]] InspectorContributionResult Queue(const Entry &entry, InspectorContributionIntent intent,
                                                        EditorWorkspaceViewCommandData &command) const;
        /** @brief Adapts the approved entry and localized resources for the detached view. */
        void DrawEntry(Entry &entry, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        Extensions::EditorInspectorHost &host_;
        const Extensions::EditorThemeFrame &theme_;
        std::vector<Entry> entries_;
        bool inputAdmitted_{true};
        std::uint64_t documentRevision_{};
        std::uint64_t documentGeneration_{};
        std::uint64_t selectionRevision_{};
        std::uint64_t registryRevision_{};
        std::uint64_t behaviorRegistryRevision_{};
        std::uint64_t approvalRevision_{};

        /** @brief Per-attachment fallback coverage is rebuilt only on actual owner/catalog changes. */
        struct Coverage final {
            Gameplay::BehaviorInstanceId attachment;
            std::vector<std::string> fields;
        };

        std::vector<Coverage> coverage_;
    };
}  // namespace Horo::Editor
