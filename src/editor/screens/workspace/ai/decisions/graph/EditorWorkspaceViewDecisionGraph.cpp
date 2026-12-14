#include "../../../EditorWorkspaceView.h"
#include "../panels/DecisionProblemsView.h"
#include "../panels/DecisionTaskPalette.h"
#include "../panels/DecisionTaskPropertiesView.h"
#include "DecisionGraphCanvasModel.h"
#include "Horo/AI/BlackboardUsageInspection.h"
#include "Horo/AI/DecisionAssetValidation.h"
#include "Horo/Application/DecisionAssetCookHost.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionStateMachineAuthoring.h"
#include "editor/screens/workspace/commands/WorkspaceAiDocumentCommands.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <imgui_internal.h>
#include <limits>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Shows exact authored property sets for the selected state's registered action phases. */
        void DrawStateActionProperties(const AI::StateMachineState &state, const EditorGuiContext &context) {
            if (state.entryProvider)
                DrawDecisionTaskProperties(state.entryProvider->properties, context, "workspace.decision_graph.task_properties_entry");
            if (state.updateProvider)
                DrawDecisionTaskProperties(state.updateProvider->properties, context, "workspace.decision_graph.task_properties_update");
            if (state.exitProvider)
                DrawDecisionTaskProperties(state.exitProvider->properties, context, "workspace.decision_graph.task_properties_exit");
        }

        /** @brief Resolves one read-only canvas selection to the current immutable source properties. */
        void DrawReadOnlyDecisionProperties(const AI::DecisionGraphSource &source, AI::DecisionNodeId selected,
                                            const EditorGuiContext &context) {
            if (!selected.IsValid())
                return;
            if (const auto *machine = std::get_if<AI::StateMachineAssetDescriptor>(&source.body)) {
                const auto state = std::ranges::find(machine->states, selected, &AI::StateMachineState::id);
                if (state != machine->states.end())
                    DrawStateActionProperties(*state, context);
            } else if (const auto *tree = std::get_if<std::shared_ptr<const AI::BehaviorTreeAsset>>(&source.body); tree && *tree) {
                if (const auto *node = (*tree)->FindNode(AI::BehaviorTreeNodeId::Create(selected.Value()).Value()))
                    DrawDecisionTaskProperties(node->properties, context);
            } else if (const auto *utility = std::get_if<AI::UtilityDecisionSource>(&source.body)) {
                const auto option = std::ranges::find(utility->options, selected, [](const auto &entry) {
                    return entry.option.id;
                });
                if (option != utility->options.end())
                    DrawDecisionTaskProperties(option->properties, context);
            }
        }

        /** @brief Resolves a persisted node identity against the authored family currently shown by the canvas. */
        bool HasProblemNode(const AI::DecisionGraphSource &graph, const AI::DecisionNodeId node) {
            if (!node.IsValid())
                return false;
            return std::visit([node](const auto &source) {
                using Source = std::remove_cvref_t<decltype(source)>;
                if constexpr (std::is_same_v<Source, std::shared_ptr<const AI::BehaviorTreeAsset>>) {
                    return source && source->FindNode(AI::BehaviorTreeNodeId::Create(node.Value()).Value());
                } else if constexpr (std::is_same_v<Source, AI::StateMachineAssetDescriptor>) {
                    return std::ranges::find(source.states, node, &AI::StateMachineState::id) != source.states.end();
                } else {
                    return source.root == node || std::ranges::any_of(source.options, [node](const auto &entry) {
                        return entry.option.id == node;
                    });
                }
            }, graph.body);
        }

        /** @brief Uses the same localized severity vocabulary as Build Output. */
        const char *ProblemSeverityLabel(const DiagnosticSeverity severity) {
            using enum DiagnosticSeverity;
            switch (severity) {
                case Warning:
                    return "workspace.global_dock.build_output.row_status.warning";
                case Error:
                    return "workspace.global_dock.console.row.error";
                case Fatal:
                    return "workspace.global_dock.build_output.row_status.fatal";
                default:
                    return "workspace.global_dock.build_output.row_status.info";
            }
        }

        /** @brief Formats the exact source span without interpreting the diagnostic's semantic path. */
        std::string ProblemSourceLabel(const SourceLocation &source) {
            if (!source.line)
                return source.source;
            if (!source.column)
                return std::format("{}:{}", source.source, source.line);
            return std::format("{}:{}:{}", source.source, source.line, source.column);
        }

        /** @brief Renders one finding and admits only actions owned by that finding and the active graph. */
        AI::DecisionNodeId DrawDecisionProblem(const DecisionGraphWorkspaceDocument &document,
                                               const AI::DecisionAssetValidationDiagnostic &finding, std::size_t ordinal,
                                               const std::shared_ptr<const AI::DecisionAssetValidationReport> &report,
                                               const EditorGuiContext &context, EditorWorkspaceViewCommandData &command) {
            const auto text = [&](const char *key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            const auto label = [&](std::string_view value, ImVec4 color) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, context.theme.fonts);
            };
            const auto severity = finding.severity >= DiagnosticSeverity::Error
                                      ? Theme::Err()
                                      : (finding.severity == DiagnosticSeverity::Warning ? Theme::Warn() : Theme::Text());
            label(std::format("{} · {} · {}", text(ProblemSeverityLabel(finding.severity)), finding.code.Value(), finding.message),
                  severity);
            if (!finding.source.source.empty())
                label(ProblemSourceLabel(finding.source), Theme::Muted());
            const auto &target = finding.target;
            const bool local = target.asset == document.graph->asset;
            const DecisionGraphDocumentFence fence{document.identity.instance, document.revision};
            if (report && target.asset.IsValid() && target.blackboard.IsValid() && target.blackboard == document.graph->blackboard &&
                target.key.IsValid() &&
                Ui::Button({.label = text("workspace.decision_graph.open_diagnostic_key").c_str(), .font = context.theme.fonts.sans})) {
                command.command = EditorWorkspaceViewCommand::OpenDecisionDiagnosticFinding;
                command.decisionDiagnosticFinding = DecisionDiagnosticFindingRequest{fence, report, ordinal};
            }
            if (local && target.node.IsValid()) {
                if (!HasProblemNode(*document.graph, target.node))
                    label(text("workspace.decision_graph.problem_node_missing"), Theme::Muted());
                else if (Ui::Button(
                             {.label = text("workspace.decision_graph.locate_problem_node").c_str(), .font = context.theme.fonts.sans}))
                    return target.node;
            }
            if (report && !local && target.asset.IsValid() && target.node.IsValid() &&
                Ui::Button({.label = text("workspace.decision_graph.open_diagnostic_node").c_str(), .font = context.theme.fonts.sans})) {
                command.command = EditorWorkspaceViewCommand::OpenDecisionDiagnosticFinding;
                command.decisionDiagnosticFinding =
                    DecisionDiagnosticFindingRequest{fence, report, ordinal, DecisionDiagnosticDestination::SubtreeNode};
            }
            return {};
        }

        /** @brief Projects bounded family information without instantiating or preparing the graph. */
        struct DecisionSummary final {
            const char *familyLabel;
            std::size_t nodes;
            std::size_t unknown{};
        };

        /** @brief Counts the elements represented by one authored graph family. */
        DecisionSummary Summarize(const AI::DecisionGraphSource &source) {
            return std::visit([](const auto &body) -> DecisionSummary {
                using Type = std::remove_cvref_t<decltype(body)>;
                if constexpr (std::is_same_v<Type, std::shared_ptr<const AI::BehaviorTreeAsset>>)
                    return {"workspace.decision_graph.behavior_tree", body->Nodes().size(), body->UnknownNodeCount()};
                else if constexpr (std::is_same_v<Type, AI::StateMachineAssetDescriptor>)
                    return {"workspace.decision_graph.state_machine", body.states.size() + body.transitions.size()};
                else
                    return {"workspace.decision_graph.utility", body.options.size() + 1};
            }, source.body);
        }
    }  // namespace

    /** @copydoc EditorWorkspaceView::ApplyDecisionCanvasInteraction */
    void EditorWorkspaceView::ApplyDecisionCanvasInteraction(const DecisionGraphWorkspaceDocument &document,
                                                             const DecisionCanvasInteraction &interaction,
                                                             EditorWorkspaceViewCommandData &outCommand) const {
        const auto instance = document.identity.instance;
        using enum AI::DecisionPlanKind;
        switch (document.family) {
            case StateMachine:
                if (m_stateMachineSelection.instance != instance)
                    m_stateMachineSelection = {.instance = instance};
                if (interaction.node)
                    m_stateMachineSelection.state = *interaction.node;
                if (interaction.transition)
                    m_stateMachineSelection.transition = *interaction.transition;
                break;
            case BehaviorTree:
                m_decisionGraphAuthoring.SelectBehaviorTreeNode(instance, interaction.node);
                break;
            case Utility:
                if (interaction.node && *interaction.node != std::get<AI::UtilityDecisionSource>(document.graph->body).root &&
                    (m_utilityGraphSelection.instance != instance || m_utilityGraphSelection.option != *interaction.node))
                    m_utilityGraphSelection = {.instance = instance, .option = *interaction.node};
                break;
            default:
                break;
        }
        if (interaction.edit) {
            if (const auto *machine = std::get_if<StateMachineEditRequest>(&*interaction.edit))
                outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionStateMachine,
                              .ai = WorkspaceAiAuthoringRequests{.stateMachineEdit = *machine}};
            else
                outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionBehaviorTree,
                              .ai = WorkspaceAiAuthoringRequests{.behaviorTreeEdit = std::get<BehaviorTreeEditRequest>(*interaction.edit)}};
        } else if (interaction.layout)
            outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionLayout,
                          .ai = WorkspaceAiAuthoringRequests{.decisionLayoutEdit = interaction.layout}};
    }

    /** @copydoc DrawDecisionProblems */
    AI::DecisionNodeId DrawDecisionProblems(const DecisionGraphWorkspaceDocument &document,
                                            std::span<const AI::DecisionAssetValidationDiagnostic> findings,
                                            const EditorGuiContext &context, EditorWorkspaceViewCommandData &command) {
        if (findings.empty())
            return {};
        const auto text = [&](const char *key) -> const std::string & {
            return context.localization.Get("editor", key);
        };
        const auto documentId = std::to_string(document.identity.instance.Value());
        ImGui::PushID(documentId.c_str());
        const auto retained =
            document.validation ? document.validation->Diagnostics() : std::span<const AI::DecisionAssetValidationDiagnostic>{};
        const auto report = findings.data() == retained.data() && findings.size() == retained.size() ? document.validation : nullptr;
        auto &storage = *ImGui::GetStateStorage();
        const auto pageId = ImGui::GetID("##DecisionProblemsPage");
        const auto heading = std::format("{} ({})", text("workspace.decision_graph.problems"), findings.size());
        Ui::Card card({.id = "##DecisionProblems"});
        card.DrawTitleBar({.id = "##title", .title = heading.c_str(), .fonts = context.theme.fonts});
        AI::DecisionNodeId focus;
        if (card.BeginBody()) {
            constexpr std::size_t PageSize = 6;
            const auto lastPage = static_cast<int>((findings.size() - 1) / PageSize);
            auto page = std::clamp(storage.GetInt(pageId), 0, lastPage);
            const auto start = static_cast<std::size_t>(page) * PageSize;
            const auto visible = findings.subspan(start, std::min(PageSize, findings.size() - start));
            for (std::size_t index = 0; index < visible.size(); ++index) {
                const auto &finding = visible[index];
                const auto &target = finding.target;
                constexpr std::size_t IdWidth = std::numeric_limits<std::uint64_t>::digits10 + 1;
                std::array<char, 5 * IdWidth + 4> actionId;
                const auto id = std::format_to_n(actionId.data(), actionId.size(), "{}:{}:{}:{}:{}", document.revision,
                                                 target.asset.Value(), target.node.Value(), target.blackboard.Value(), target.key.Value());
                if (report)
                    ImGui::PushID(report.get());
                ImGui::PushID(static_cast<int>(start + index));
                ImGui::PushID(actionId.data(), id.out);
                if (const auto node = DrawDecisionProblem(document, finding, start + index, report, context, command); node.IsValid())
                    focus = node;
                ImGui::PopID();
                ImGui::PopID();
                if (report)
                    ImGui::PopID();
                if (index + 1 < visible.size())
                    ImGui::Separator();
            }
            if (lastPage > 0) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, std::format("{} / {}", page + 1, lastPage + 1), Theme::Muted(),
                                context.theme.fonts);
                if (Ui::Button({.label = text("workspace.blackboard.usage_previous").c_str(),
                                .enabled = page > 0,
                                .font = context.theme.fonts.sans}))
                    --page;
                if (Ui::Button({.label = text("workspace.blackboard.usage_next").c_str(),
                                .enabled = page < lastPage,
                                .font = context.theme.fonts.sans}))
                    ++page;
                storage.SetInt(pageId, page);
            }
        }
        card.Finish();
        ImGui::PopID();
        return focus;
    }

    namespace {
        /** @brief Extends the control scope with the exact disk identity, including an absent sidecar. */
        ImGuiID HashExternalIdentity(ImGuiID seed, const Assets::AssetSourceIdentity &source) {
            const std::array<std::size_t, 2> shape{source.bytes, source.exists ? 1U : 0U};
            seed = ImHashData(shape.data(), sizeof(shape), seed);
            return ImHashData(source.digest.bytes.data(), source.digest.bytes.size(), seed);
        }

        /** @brief Keeps a pending activation attached to the document and disk pair the user saw. */
        ImGuiID DecisionExternalActionScope(const DecisionGraphWorkspaceDocument &document) {
            const std::array<std::uint64_t, 2> fence{document.identity.instance.Value(), document.revision};
            auto seed = ImHashData(fence.data(), sizeof(fence), ImGui::GetID("##DecisionExternalAction"));
            if (const auto &review = document.externalReview) {
                seed = HashExternalIdentity(seed, review->source);
                seed = HashExternalIdentity(seed, review->layout);
                if (review->interruptedSave)
                    seed = HashExternalIdentity(seed, *review->interruptedSave);
            } else if (document.interruptedSave) {
                seed = HashExternalIdentity(seed, *document.interruptedSave);
            }
            return seed;
        }

        /** @brief Draws the exact reviewed choices for editable drafts and interrupted saves. */
        void DrawDecisionExternalActions(const DecisionGraphWorkspaceDocument &document, const EditorGuiContext &context,
                                         EditorWorkspaceViewCommandData &command) {
            if (!document.conflict || !document.editable)
                return;
            const auto scope = DecisionExternalActionScope(document);
            const auto text = [&](const char *key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            const auto button = [&](const char *key, DecisionExternalAction action) {
                ImGui::PushOverrideID(scope);
                const bool activated = Ui::Button({.label = text(key).c_str(), .font = context.theme.fonts.sans});
                ImGui::PopID();
                if (activated)
                    command = {.command = EditorWorkspaceViewCommand::ResolveDecisionExternalChange,
                               .ai = WorkspaceAiAuthoringRequests{
                                   .decisionExternal = DecisionExternalRequest{{document.identity.instance, document.revision},
                                                                               action,
                                                                               document.externalReview}}};
            };
            if (document.interruptedSave)
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.interrupted_save_review"), Theme::Warn(),
                                context.theme.fonts);
            if (!document.externalReview) {
                button("workspace.decision_graph.external_review", DecisionExternalAction::Review);
                return;
            }
            const auto label = [&](const char *key) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text(key), Theme::Warn(), context.theme.fonts);
            };
            if (document.externalReview->graphChanged)
                label("workspace.decision_graph.external_graph_changed");
            if (document.externalReview->layoutChanged)
                label("workspace.decision_graph.external_layout_changed");
            if (document.interruptedSave) {
                const auto &review = *document.externalReview;
                const auto pair = std::format("{} {} | {} {}", text("workspace.decision_graph.reviewed_graph"),
                                              FormatSha256(review.source.digest), text("workspace.decision_graph.reviewed_layout"),
                                              review.layout.exists ? FormatSha256(review.layout.digest)
                                                                   : text("workspace.decision_graph.no_disk_layout"));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, pair, Theme::Muted(), context.theme.fonts);
                button("workspace.decision_graph.external_accept_pair", DecisionExternalAction::AcceptDiskPair);
                return;
            }
            button("workspace.decision_graph.external_reload", DecisionExternalAction::Reload);
            button("workspace.decision_graph.external_merge", DecisionExternalAction::Merge);
            button("workspace.decision_graph.external_keep", DecisionExternalAction::KeepDraft);
        }

        void DrawDecisionRecoveryActions(const DecisionGraphWorkspaceDocument &document, const EditorGuiContext &context,
                                         EditorWorkspaceViewCommandData &command) {
            if (!document.recovery)
                return;
            const auto text = [&](const char *key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.recovery_available"), Theme::Warn(),
                            context.theme.fonts);
            const auto button = [&](const char *key, bool enabled, EditorWorkspaceViewCommand action) {
                if (Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = context.theme.fonts.sans}))
                    command = {.command = action,
                               .decisionGraphFence = DecisionGraphDocumentFence{document.identity.instance, document.revision},
                               .decisionGraphRecovery = document.recovery};
            };
            button("workspace.decision_graph.restore_recovery", document.editable && !document.dirty && !document.conflict,
                   EditorWorkspaceViewCommand::RestoreDecisionGraphRecovery);
            button("workspace.decision_graph.discard_recovery", true, EditorWorkspaceViewCommand::DiscardDecisionGraphRecovery);
        }
    }  // namespace

    /** @copydoc EditorWorkspaceView::DrawDecisionGraphDocument */
    bool EditorWorkspaceView::DrawDecisionGraphDocument(const EditorWorkspaceViewModel &viewModel,
                                                        EditorWorkspaceViewCommandData &outCommand) const {
        m_decisionGraphCanvas.Retain(viewModel.Ai().decisionGraphDocuments);
        const auto opened = std::ranges::find_if(viewModel.Ai().decisionGraphDocuments, [&](const auto &document) {
            return document.identity.instance == viewModel.ActiveDocument();
        });
        if (opened == viewModel.Ai().decisionGraphDocuments.end())
            return false;
        const auto summary = Summarize(*opened->graph);
        const auto text = [&](std::string_view key) -> const std::string & {
            return m_context.localization.Get("editor", key);
        };
        const auto label = [&](std::string_view value, ImVec4 color) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, color, m_context.theme.fonts);
        };
        label(text(summary.familyLabel), Theme::Text());
        DrawDecisionPackageTrustRequired(viewModel.Ai().decisionPackageActivationTrustRequired, m_context);
        label(std::format("{} {}", text("workspace.decision_graph.nodes"), summary.nodes), Theme::Text());
        if (summary.unknown)
            label(std::format("{} {}", text("workspace.decision_graph.unknown"), summary.unknown), Theme::Muted());
        if (opened->diagnostic) {
            const auto code = opened->diagnostic->code.Value();
            std::string_view key = opened->conflict ? "workspace.decision_graph.edit_conflict" : "workspace.decision_graph.edit_refused";
            if (code == DecisionExternalErrors::Overlap.code.Value())
                key = "workspace.decision_graph.external_overlap";
            else if (opened->recovery && code == Assets::AssetSourceErrors::Conflict.code.Value())
                key = "workspace.decision_graph.recovery_conflict";
            else if (code == AI::AIErrors::DecisionAssetDependencyCycle.code.Value())
                key = "workspace.decision_graph.subtree_cycle";
            else if (code == AI::AIErrors::DecisionAssetSubtreeMissing.code.Value())
                key = "workspace.decision_graph.subtree_missing";
            else if (opened->subtreeReview && opened->subtreeReview->documentRevision == opened->revision &&
                     code == Application::DecisionCookErrors::Stale.code.Value())
                key = "workspace.decision_graph.subtree_stale";
            label(text(key), Theme::Warn());
            if (!opened->validation && !opened->diagnostic->diagnostics.empty()) {
                const auto &finding = opened->diagnostic->diagnostics.front();
                label(std::format("{} · {}", finding.code.Value(), finding.message), Theme::Text());
            }
        }
        if (const auto &focus = viewModel.PlayInspection().decisionGraphFocus; focus && focus->request != m_playDecisionGraphFocusSeen &&
                                                                               focus->fence.instance == opened->identity.instance &&
                                                                               focus->fence.revision == opened->revision) {
            m_decisionGraphCanvas.RequestFocus(focus->fence, focus->node);
            m_playDecisionGraphFocusSeen = focus->request;
        }
        if (const auto &focus = opened->diagnosticFocus;
            focus && focus->request != m_decisionDiagnosticFocusSeen && focus->revision == opened->revision) {
            m_decisionGraphCanvas.RequestFocus({opened->identity.instance, opened->revision}, focus->node);
            m_decisionDiagnosticFocusSeen = focus->request;
        }
        if (opened->validation) {
            const auto node = DrawDecisionProblems(*opened, opened->validation->Diagnostics(), m_context, outCommand);
            if (node.IsValid())
                m_decisionGraphCanvas.RequestFocus({opened->identity.instance, opened->revision}, node);
        }
        const auto &feedback = viewModel.contentBrowserOperationError;
        if (feedback == "workspace.decision_graph.diagnostic_key_missing" ||
            feedback == "workspace.decision_graph.diagnostic_key_unavailable" ||
            feedback == "workspace.decision_graph.diagnostic_node_unavailable" ||
            (opened->conflict && feedback == "workspace.decision_graph.invalid"))
            label(text(feedback), Theme::Warn());
        if (opened->conflict && !opened->interruptedSave && (!opened->dirty || !opened->editable) &&
            Ui::Button({.label = text("workspace.decision_graph.reload_external").c_str(), .font = m_context.theme.fonts.sans})) {
            outCommand = {.command = EditorWorkspaceViewCommand::ReloadExternalDecisionGraph,
                          .decisionGraphFence = DecisionGraphDocumentFence{opened->identity.instance, opened->revision}};
            return true;
        }
        DrawDecisionExternalActions(*opened, m_context, outCommand);
        if (outCommand.command == EditorWorkspaceViewCommand::ResolveDecisionExternalChange)
            return true;
        DrawDecisionRecoveryActions(*opened, m_context, outCommand);

        const auto *propertyMachine = std::get_if<AI::StateMachineAssetDescriptor>(&opened->graph->body);
        const bool editable = opened->editable && !opened->interruptedSave;
        const bool propertyOnly = editable && propertyMachine && !CanEditStateMachineTopology(*propertyMachine);
        const auto drawTransitionOrder = [&](const AI::StateMachineAssetDescriptor &machine, const AI::StateMachineTransition &transition) {
            const auto order = ProjectStateMachineTransitionOrder(machine, transition);
            label(std::format("{} → {}", transition.source.Value(), transition.target.Value()), Theme::Text());
            if (!editable || propertyOnly)
                label(std::format("{} {}", text("workspace.decision_graph.transition_priority"), order.priority), Theme::Text());
            label(std::format("{} {}", text("workspace.decision_graph.transition_order"), order.rank), Theme::Text());
            label(text("workspace.decision_graph.transition_precedence"), Theme::Muted());
        };
        const auto instance = opened->identity.instance;
        const DecisionGraphDocumentFence fence{instance, opened->revision};
        const DecisionTaskPropertyCatalog catalog{viewModel.Ai().behaviorTreeTaskChoices, viewModel.availableBehaviorsRevision};
        const auto selectedNode = [&]() -> AI::DecisionNodeId {
            using enum AI::DecisionPlanKind;
            if (opened->family == StateMachine && m_stateMachineSelection.instance == instance)
                return m_stateMachineSelection.state;
            if (opened->family == BehaviorTree)
                return m_decisionGraphAuthoring.SelectedBehaviorTreeNode(instance);
            if (opened->family == Utility && m_utilityGraphSelection.instance == instance)
                return m_utilityGraphSelection.option;
            return {};
        };
        if (!editable || propertyOnly) {
            label(text(propertyOnly ? "workspace.decision_graph.provider_machine_properties_only" : "workspace.decision_graph.read_only"),
                  Theme::Muted());
            if (propertyOnly) {
                const auto history = [&](const char *key, bool enabled, DecisionHistoryAction action) {
                    if (Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = m_context.theme.fonts.sans}))
                        outCommand = MakeDecisionHistoryCommand(*opened, action);
                };
                history("workspace.decision_graph.edit_save", opened->dirty, DecisionHistoryAction::Save);
                history("workspace.decision_graph.edit_undo", opened->canUndo, DecisionHistoryAction::Undo);
                history("workspace.decision_graph.edit_redo", opened->canRedo, DecisionHistoryAction::Redo);
            }
            const auto canvas =
                m_decisionGraphCanvas.Draw(*opened, m_context.localization, m_context.theme.fonts, viewModel.Ai().decisionProviderMetadata);
            ApplyDecisionCanvasInteraction(*opened, {.node = canvas.node, .transition = canvas.transition}, outCommand);
            if (propertyOnly) {
                const auto selected = selectedNode();
                const auto state = std::ranges::find(propertyMachine->states, selected.IsValid() ? selected : propertyMachine->initial,
                                                     &AI::StateMachineState::id);
                if (state != propertyMachine->states.end()) {
                    bool textInputOwned = outCommand.sourceTextInputOwned;
                    if (auto edit = m_decisionGraphAuthoring.DrawStateMachineTaskProperties(fence, *state, catalog, textInputOwned)) {
                        outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionStateMachine,
                                      .ai = WorkspaceAiAuthoringRequests{.stateMachineEdit = std::move(edit)}};
                    }
                    outCommand.sourceTextInputOwned = textInputOwned;
                }
            } else {
                DrawReadOnlyDecisionProperties(*opened->graph, selectedNode(), m_context);
            }
            if (const auto *machine = propertyMachine) {
                const auto &selection = m_stateMachineSelection;
                const auto transition = std::ranges::find(machine->transitions, selection.transition, &AI::StateMachineTransition::id);
                if (transition != machine->transitions.end())
                    drawTransitionOrder(*machine, *transition);
            }
            return true;
        }
        const auto selected = selectedNode();
        if (Ui::Button({.label = text("workspace.decision_canvas.locate_selection").c_str(),
                        .enabled = selected.IsValid(),
                        .font = m_context.theme.fonts.sans}))
            m_decisionGraphCanvas.RequestFocus({instance, opened->revision}, selected);

        const auto canvas =
            m_decisionGraphCanvas.Draw(*opened, m_context.localization, m_context.theme.fonts, viewModel.Ai().decisionProviderMetadata);
        ApplyDecisionCanvasInteraction(*opened, canvas, outCommand);
        if (canvas.edit || canvas.layout)
            return true;
        if (opened->family == AI::DecisionPlanKind::BehaviorTree) {
            const auto *schema = FindSavedDecisionSchema(viewModel.Ai().blackboardDocuments, *opened->graph);
            const BehaviorTreeAuthoringFrame frame{.fence = fence,
                                                   .asset = opened->asset,
                                                   .tree = *std::get<std::shared_ptr<const AI::BehaviorTreeAsset>>(opened->graph->body),
                                                   .propertyChoices = catalog.choices,
                                                   .palette = {viewModel.Ai().decisionTaskPaletteChoices, catalog.revision,
                                                               viewModel.Ai().decisionProviderMetadata.get(),
                                                               schema ? schema->schema.get() : nullptr},
                                                   .subtrees = viewModel.Ai().behaviorTreeSubtreeChoices,
                                                   .queries = viewModel.Ai().behaviorTreeQueryChoices,
                                                   .subtreeReview = opened->subtreeReview ? &*opened->subtreeReview : nullptr,
                                                   .queryReview = opened->queryReview ? &*opened->queryReview : nullptr,
                                                   .registryRevision = viewModel.assetRegistryRevision.value,
                                                   .subtreeReviewStale =
                                                       opened->diagnostic && opened->diagnostic->code.Value() ==
                                                                                 Application::DecisionCookErrors::Stale.code.Value(),
                                                   .dirty = opened->dirty,
                                                   .canUndo = opened->canUndo,
                                                   .canRedo = opened->canRedo};
            bool textInputOwned = outCommand.sourceTextInputOwned;
            if (auto edit = m_decisionGraphAuthoring.DrawBehaviorTree(frame, textInputOwned))
                outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionBehaviorTree,
                              .ai = WorkspaceAiAuthoringRequests{.behaviorTreeEdit = std::move(edit)}};
            outCommand.sourceTextInputOwned = textInputOwned;
            return true;
        }

        if (opened->family == AI::DecisionPlanKind::Utility) {
            DrawUtilityGraph(viewModel, *opened, outCommand);
            return true;
        }

        const auto &machine = std::get<AI::StateMachineAssetDescriptor>(opened->graph->body);
        auto &selection = m_stateMachineSelection;
        if (selection.instance != opened->identity.instance)
            selection = {.instance = opened->identity.instance};
        const auto emit = [&](StateMachineEditOperation operation, AI::DecisionNodeId node = {}, AI::DecisionNodeId target = {},
                              AI::DecisionStateTerminal terminal = AI::DecisionStateTerminal::None) {
            outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionStateMachine,
                          .ai = WorkspaceAiAuthoringRequests{
                              .stateMachineEdit =
                                  StateMachineEditRequest{opened->identity.instance, opened->revision, operation, node, target, terminal}}};
        };
        const auto button = [&](std::string_view key, bool enabled) {
            const auto &caption = text(key);
            return Ui::Button({.label = caption.c_str(), .enabled = enabled, .font = m_context.theme.fonts.sans});
        };
        using enum StateMachineEditOperation;
        if (button("workspace.decision_graph.edit_save", opened->dirty))
            emit(Save);
        if (button("workspace.decision_graph.edit_undo", opened->canUndo))
            emit(Undo);
        if (button("workspace.decision_graph.edit_redo", opened->canRedo))
            emit(Redo);

        const auto select = [&](const char *key, const auto &records, AI::DecisionNodeId &selected) {
            if (records.empty()) {
                selected = {};
                return;
            }
            label(text(key), Theme::Text());
            const auto found = std::ranges::find_if(records, [&](const auto &record) {
                return record.id == selected;
            });
            auto index = found == records.end() ? 0 : static_cast<int>(std::distance(records.begin(), found));
            std::array<char, 24> storage{};
            const Ui::ComboItemSource items{.label = [&](const int slot) -> const char * {
                const auto &record = records[static_cast<std::size_t>(slot)];
                const auto converted = std::to_chars(storage.data(), storage.data() + storage.size() - 1, record.id.Value());
                *converted.ptr = '\0';
                return storage.data();
            }};
            static_cast<void>(Ui::ComboControl(key, &index, static_cast<int>(records.size()), items, m_context.theme.fonts));
            selected = records[static_cast<std::size_t>(index)].id;
        };
        select("workspace.decision_graph.edit_state", machine.states, selection.state);
        const auto state = std::ranges::find(machine.states, selection.state, &AI::StateMachineState::id);
        const bool canConnect = state != machine.states.end() && state->terminal == AI::DecisionStateTerminal::None &&
                                machine.transitions.size() < AI::StateMachineLimits::Transitions;
        if (state != machine.states.end()) {
            DrawStateActionProperties(*state, m_context);
            constexpr std::array Keys{"workspace.decision_graph.edit_running", "workspace.decision_graph.succeeded",
                                      "workspace.decision_graph.failed"};
            const std::array labels{text(Keys[0]).c_str(), text(Keys[1]).c_str(), text(Keys[2]).c_str()};
            int outcome = static_cast<int>(state->terminal);
            if (Ui::ComboControl("##DecisionStateOutcome", &outcome, labels.data(), static_cast<int>(labels.size()), m_context.theme.fonts))
                emit(SetTerminal, state->id, {}, static_cast<AI::DecisionStateTerminal>(outcome));
            if (state->terminal != AI::DecisionStateTerminal::None)
                label(text("workspace.decision_graph.edit_terminal_connection_hint"), Theme::Muted());
            if (button("workspace.decision_graph.edit_add_state", canConnect && machine.states.size() < AI::StateMachineLimits::States))
                emit(AddState, state->id);
            if (button("workspace.decision_graph.edit_remove_state", CanRemoveMachineState(machine, state->id)))
                emit(RemoveState, state->id);
        }
        select("workspace.decision_graph.edit_target", machine.states, selection.target);
        // A pending activation belongs to the exact graph and endpoints shown before the frame.
        const std::array<std::uint64_t, 4> connection{instance.Value(), opened->revision, selection.state.Value(),
                                                      selection.target.Value()};
        ImGui::PushOverrideID(ImHashData(connection.data(), sizeof(connection), ImGui::GetID("##StateMachineConnect")));
        const bool connect = button("workspace.decision_graph.edit_connect", canConnect && selection.target.IsValid());
        ImGui::PopID();
        if (connect)
            emit(Connect, selection.state, selection.target);

        select("workspace.decision_graph.edit_transition", machine.transitions, selection.transition);
        const auto transition = std::ranges::find(machine.transitions, selection.transition, &AI::StateMachineTransition::id);
        if (transition != machine.transitions.end()) {
            drawTransitionOrder(machine, *transition);
            if (!selection.priority || selection.priority->transition != transition->id || selection.priority->revision != opened->revision)
                selection.priority = StateMachinePriorityDraft{transition->id, opened->revision, transition->priority,
                                                               std::format("##DecisionTransitionPriority/{}/{}/{}", instance.Value(),
                                                                           transition->id.Value(), opened->revision)};
            auto &draft = *selection.priority;
            static_cast<void>(Ui::DrawIntegerPropRow(text("workspace.decision_graph.transition_priority").c_str(), draft.widgetId.c_str(),
                                                     draft.value, m_context.theme.fonts));
            if (button("workspace.decision_graph.transition_apply_priority", draft.value != transition->priority))
                outCommand = {.command = EditorWorkspaceViewCommand::EditDecisionStateMachine,
                              .ai = WorkspaceAiAuthoringRequests{.stateMachineEdit =
                                                                     StateMachineEditRequest{.instance = instance,
                                                                                             .revision = draft.revision,
                                                                                             .operation = SetTransitionPriority,
                                                                                             .node = draft.transition,
                                                                                             .priority = draft.value}}};
            if (button("workspace.decision_graph.edit_remove_transition", true))
                emit(RemoveTransition, transition->id);
        } else {
            selection.priority.reset();
        }
        return true;
    }
}  // namespace Horo::Editor
