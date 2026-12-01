#include "BlackboardDocumentView.h"
#include "BlackboardWorkspaceDocument.h"
#include "Horo/Application/BlackboardUsageReview.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <format>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves the stable owner category to the Blackboard localization scope. */
        const char *UseGapLabel(Application::BlackboardUsageGapKind kind) {
            using enum Application::BlackboardUsageGapKind;
            switch (kind) {
                case RegistryInventory:
                    return "usage_registry";
                case DecisionSource:
                    return "usage_decision_source";
                case DecisionProvider:
                    return "usage_decision_provider";
                case SceneSource:
                    return "usage_scene";
                case PrefabSource:
                    return "usage_prefab";
                case EnvironmentQueryBindings:
                    return "usage_queries";
                case PerceptionPolicy:
                    return "usage_perception";
                case DecisionRetarget:
                    return "usage_retarget_blocked";
                case DecisionClosure:
                    return "usage_closure_blocked";
            }
            return "operation_failed";
        }

        /** @brief Formats the stable authored object address without relying on display names. */
        std::string BindingAddress(const Application::BlackboardSchemaBindingObject &object) {
            return std::visit([](const auto &value) -> std::string {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(value)>, Application::BlackboardPlacedPrefabObject>) {
                    auto address = std::to_string(value.key.instance.Value());
                    for (const auto slot : value.key.object.NestedInstanceScope())
                        address += std::format("/{}", slot.value);
                    return address + std::format("/{}", value.key.object.SourceObject().value);
                } else {
                    return std::to_string(value.value);
                }
            }, object);
        }

        /** @brief Projects one visible row from the exact published use, binding or gap. */
        BlackboardUsageRow ReadUsageRow(const Application::BlackboardUsageReview &review, std::size_t index) {
            if (index < review.uses.size()) {
                const auto &usage = review.uses[index];
                return std::format("{} ({})", usage.sourcePath, usage.use.node.Value());
            }
            index -= review.uses.size();
            if (index < review.queryUsages.size()) {
                const auto &usage = review.queryUsages[index];
                const auto target = usage.queryAsset ? usage.queryPath : std::to_string(usage.use.output.query.Value());
                return std::format("{} ({}) → {}", usage.decisionPath, usage.use.node.Value(), target);
            }
            index -= review.queryUsages.size();
            if (index < review.schemaBindings.size()) {
                const auto &binding = review.schemaBindings[index];
                return std::format("{} ({})", binding.sourcePath, BindingAddress(binding.object));
            }
            const auto &gap = review.gaps[index - review.schemaBindings.size()];
            return BlackboardUsageGapRow{UseGapLabel(gap.kind), gap.asset, gap.node,
                                         gap.diagnostic ? &gap.diagnostic->code.Value() : nullptr};
        }

        /** @brief Borrows exact approval evidence while leaving source and provider details with the owner. */
        std::optional<BlackboardUsageReviewView> MakeReviewView(const BlackboardWorkspaceDocument &document,
                                                                Assets::AssetRegistryRevision registry) {
            if (!document.usageReview)
                return std::nullopt;
            const auto &review = *document.usageReview;
            return BlackboardUsageReviewView{
                .publication = document.usageReview,
                .readRow = ReadUsageRow,
                .key = review.selection.key,
                .replacement = review.selection.replacement,
                .decisionUsages = review.uses.size(),
                .queryUsages = review.queryUsages.size(),
                .schemaBindings = review.schemaBindings.size(),
                .gaps = review.gaps.size(),
                .decisionRetargets = review.decisionRetargets.size(),
                .validatedDecisionRoots = review.decisionValidation ? std::optional{review.decisionValidation->roots} : std::nullopt,
                .current = review.registry == registry,
                .hasCommitEvidence = static_cast<bool>(review.commitEvidence),
            };
        }
    }  // namespace

    /** @copydoc EditorWorkspaceView::DrawBlackboardDocument */
    bool EditorWorkspaceView::DrawBlackboardDocument(const EditorWorkspaceViewModel &viewModel,
                                                     EditorWorkspaceViewCommandData &outCommand) const {
        const auto active = viewModel.workspacePanelHost.ActiveDocument();
        const auto document = std::ranges::find_if(viewModel.blackboardDocuments, [&](const auto &entry) {
            return entry.snapshot.document.instance == active;
        });
        if (document == viewModel.blackboardDocuments.end())
            return false;

        const auto review = MakeReviewView(*document, viewModel.assetRegistryRevision);
        const BlackboardDocumentViewFrame frame{*document, review ? &*review : nullptr,
                                                outCommand.command != EditorWorkspaceViewCommand::None};
        auto output = DrawBlackboardDocumentView(m_blackboardDraft, frame, m_context.localization, m_context.theme.fonts);
        outCommand.sourceTextInputOwned = outCommand.sourceTextInputOwned || output.textInputOwned;
        if (output.request) {
            outCommand.command = EditorWorkspaceViewCommand::BlackboardDocument;
            outCommand.blackboard = std::move(output.request);
        }
        return true;
    }
}  // namespace Horo::Editor
