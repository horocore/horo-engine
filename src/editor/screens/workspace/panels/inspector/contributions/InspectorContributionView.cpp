#include "InspectorContributionView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "InspectorContributionSnapshot.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/design_system/components/EditorUiCustomResources.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/extensions/InspectorExtensionEdit.h"
#include "editor/screens/workspace/extensions/InspectorProviderApproval.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    using namespace Extensions;

    /** @copydoc InspectorContributionView::Synchronize */
    void InspectorContributionView::Synchronize(const EditorWorkspaceViewModel &model,
                                                std::span<const SceneSource::SceneObjectId> selection) {
        SynchronizeProjection({.objects = model.objects,
                               .availableBehaviors = model.availableBehaviors,
                               .approvals = model.inspectorApprovals,
                               .primarySelection = model.primarySelection,
                               .documentRevision = model.documentRevision.value,
                               .documentGeneration = model.inspectorDocumentGeneration,
                               .selectionRevision = model.selectionRevision,
                               .behaviorRegistryRevision = model.inspectorBehaviorRegistryRevision,
                               .approvalRevision = model.inspectorApprovalRevision},
                              selection);
    }

    /** @copydoc InspectorContributionView::ObserveAvailability */
    bool InspectorContributionView::ObserveAvailability(Entry &entry) const noexcept {
        if (host_.IsAvailable(entry.contribution))
            return true;
        ResetInspectorContributionPreview(entry.presentation);
        entry.presentation.render.reset();
        return false;
    }

    /** @copydoc InspectorContributionView::CoveredFields */
    std::span<const std::string> InspectorContributionView::CoveredFields(Gameplay::BehaviorInstanceId attachment) {
        const auto coverage = std::ranges::find(coverage_, attachment, &Coverage::attachment);
        if (coverage == coverage_.end())
            return {};
        for (auto &entry : entries_) {
            if (entry.approved && entry.primaryAttachment == attachment &&
                (!ObserveAvailability(entry) || !PrepareInspectorContribution(entry.presentation, theme_, inputAdmitted_ && entry.enabled)))
                return {};
        }
        return coverage->fields;
    }

    /** @copydoc InspectorContributionView::Queue */
    InspectorContributionResult InspectorContributionView::Queue(const Entry &entry, InspectorContributionIntent intent,
                                                                 EditorWorkspaceViewCommandData &command) const {
        using enum InspectorContributionResult;
        using enum EditorWorkspaceViewCommand;
        if (command.command != None || !inputAdmitted_ || !host_.IsAvailable(entry.contribution))
            return Ignored;

        auto action = ApproveInspectorContribution;
        std::string fieldName;
        Gameplay::BehaviorFieldValue candidate;
        if (auto *edit = std::get_if<InspectorContributionEditIntent>(&intent)) {
            const auto &definition = *entry.contribution.definition;
            const auto field = std::ranges::find(definition.fields, edit->node, &EditorInspectorField::node);
            if (!entry.approved || !entry.enabled || field == definition.fields.end() || !CanEditEditorInspectorField(definition, *field))
                return Ignored;
            auto scalar = std::visit([]<typename T>(T &&value) -> std::optional<EditorInspectorScalar> {
                if constexpr (std::is_constructible_v<EditorInspectorScalar, T>)
                    return EditorInspectorScalar{std::forward<T>(value)};
                return {};
            }, std::move(edit->value));
            if (!scalar || ValidateEditorInspectorValue(*field, *scalar).HasError())
                return InvalidValue;
            fieldName = field->field;
            candidate = std::visit([](auto &&value) -> Gameplay::BehaviorFieldValue {
                return std::move(value);
            }, std::move(*scalar));
            action = UpdateInspectorBehaviorField;
        } else if (entry.approved) {
            return Ignored;
        }
        command.inspectorEdit =
            std::make_shared<const InspectorExtensionEdit>(InspectorExtensionEdit{.provider = entry.contribution.context.Provider(),
                                                                                  .surface = entry.contribution.context.Surface().id,
                                                                                  .behavior = entry.behavior,
                                                                                  .schemaVersion = entry.schemaVersion,
                                                                                  .documentGeneration = documentGeneration_,
                                                                                  .behaviorRegistryRevision = behaviorRegistryRevision_,
                                                                                  .documentRevision = documentRevision_,
                                                                                  .selectionRevision = selectionRevision_,
                                                                                  .targets = entry.targets,
                                                                                  .field = std::move(fieldName),
                                                                                  .value = std::move(candidate)});
        command.command = action;
        return Accepted;
    }

    /** @copydoc InspectorContributionView::DrawEntry */
    void InspectorContributionView::DrawEntry(Entry &entry, EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        if (!ObserveAvailability(entry))
            return;
        const auto &provider = entry.contribution.context.Provider();
        const auto &surface = entry.contribution.context.Surface().id;
        const Ui::ScopedEditorUiIdentity identity{provider, surface, selectionRevision_};
        const auto resolveText = [&](const EditorUiText &text) {
            return text.kind == EditorUiTextKind::TechnicalText
                       ? text.value.c_str()
                       : host_.LocalizedText(entry.contribution, text.value, context.settings.settings.languageTag).data();
        };
        const auto emit = [&](InspectorContributionIntent intent) {
            return Queue(entry, std::move(intent), command);
        };
        const InspectorContributionFrame frame{
            .theme = theme_,
            .fonts = context.theme.fonts,
            .localization = context.localization,
            .text = std::cref(resolveText),
            .provider = provider.extensionId,
            .surface = surface,
            .behavior = entry.behavior.Value(),
            .coveredFields = entry.covered,
            .approved = entry.approved,
            .enabled = entry.enabled,
            .inputAdmitted = inputAdmitted_,
            .commandAvailable = command.command == EditorWorkspaceViewCommand::None,
        };
        DrawInspectorContribution(entry.presentation, frame, std::cref(emit));
    }

    /** @copydoc InspectorContributionView::SetInputAdmitted */
    void InspectorContributionView::SetInputAdmitted(const bool admitted) noexcept {
        inputAdmitted_ = admitted;
        for (auto &entry : entries_) {
            if (entry.presentation.render)
                Ui::ApplyEditorUiInput(*entry.presentation.render, admitted && entry.enabled);
            if (!admitted)
                ResetInspectorContributionPreview(entry.presentation);
        }
    }

    /** @copydoc InspectorContributionView::Accessibility */
    std::span<const EditorUiAccessibleNode> InspectorContributionView::Accessibility(std::string_view surface) const {
        for (const auto &entry : entries_)
            if (entry.presentation.render && entry.approved && host_.IsAvailable(entry.contribution) &&
                entry.contribution.context.Surface().id == surface)
                return entry.presentation.render->accessibility;
        return {};
    }

    /** @copydoc InspectorContributionView::Draw */
    void InspectorContributionView::Draw(Gameplay::BehaviorInstanceId attachment, EditorWorkspaceViewCommandData &command,
                                         const EditorGuiContext &context) {
        for (auto &entry : entries_)
            if (entry.primaryAttachment == attachment)
                DrawEntry(entry, command, context);
    }

    /** @copydoc InspectorContributionView::DrawMulti */
    void InspectorContributionView::DrawMulti(EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        for (auto &entry : entries_)
            DrawEntry(entry, command, context);
    }
}  // namespace Horo::Editor
