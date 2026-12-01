#include "BehaviorTreeQueryReview.h"
#include "DecisionGraphAuthoringView.h"
#include "DecisionTaskPalette.h"
#include "DecisionTaskPropertiesView.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace Horo::Editor {
    /** @copydoc DecisionGraphAuthoringView::DecisionGraphAuthoringView */
    DecisionGraphAuthoringView::DecisionGraphAuthoringView(const ILocalizationService &localization, const Theme::Fonts &fonts) noexcept
        : m_localization(localization), m_fonts(fonts) {}

    /** @copydoc DecisionGraphAuthoringView::SelectBehaviorTreeNode */
    void DecisionGraphAuthoringView::SelectBehaviorTreeNode(DocumentInstanceId instance, std::optional<AI::DecisionNodeId> node) {
        if (m_treeSelection.instance != instance)
            m_treeSelection = {.instance = instance};
        if (node)
            m_treeSelection.node = *node;
    }

    /** @copydoc DecisionGraphAuthoringView::SelectedBehaviorTreeNode */
    AI::DecisionNodeId DecisionGraphAuthoringView::SelectedBehaviorTreeNode(DocumentInstanceId instance) const noexcept {
        return m_treeSelection.instance == instance ? m_treeSelection.node : AI::DecisionNodeId{};
    }

    /** @copydoc DecisionGraphAuthoringView::DrawBehaviorTreeQueryOutput */
    std::optional<BehaviorTreeEditRequest> DecisionGraphAuthoringView::DrawBehaviorTreeQueryOutput(
        const BehaviorTreeAuthoringFrame &frame, const AI::BehaviorTreeNode &node, bool &textInputOwned,
        std::optional<DecisionTaskSelection> task) {
        const auto property =
            std::ranges::find(node.properties, AI::BehaviorTreePropertyKind::QueryOutput, &AI::BehaviorTreeProperty::kind);
        if (!task && property == node.properties.end())
            return std::nullopt;
        const auto *bound = task ? nullptr : std::get_if<AI::BehaviorTreeQueryOutput>(&property->value);
        const auto id = AI::DecisionNodeId::Create(node.id.Value()).Value();
        auto &selection = m_querySelection;
        const auto [instance, revision] = frame.fence;
        if (selection.instance != instance || selection.node != id || selection.revision != revision || selection.task != task) {
            selection = {.instance = instance,
                         .node = id,
                         .revision = revision,
                         .task = task,
                         .key = bound ? bound->key : AI::BlackboardKeyId{},
                         .timeout = bound ? std::to_string(bound->timeoutTicks) : std::string{},
                         .scope = std::format("{}/{}/{}/{}/{}", instance.Value(), revision, id.Value(), task ? task->type.Value() : 0,
                                              task ? task->catalogRevision : 0)};
        }

        const auto text = [&](std::string_view key) -> const std::string & {
            return m_localization.Get("editor", key);
        };
        const auto button = [&](std::string_view key, bool enabled) {
            return Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = m_fonts.sans});
        };
        const auto makeEdit = [&](BehaviorTreeEditOperation operation, std::uint32_t timeout = 0) {
            return BehaviorTreeEditRequest{.instance = instance,
                                           .revision = revision,
                                           .operation = operation,
                                           .node = id,
                                           .task = task,
                                           .queryOutput = BehaviorTreeQueryOutputEdit{selection.source, selection.key, timeout}};
        };
        if (bound)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            std::format("{} {}", text("workspace.decision_graph.bound_query"), bound->query.Value()), Theme::Text(),
                            m_fonts);
        const auto query = std::ranges::find(frame.queries, selection.source, &DecisionSchemaChoice::asset);
        int queryIndex = query == frame.queries.end() ? 0 : static_cast<int>(query - frame.queries.begin()) + 1;
        const Ui::ComboItemSource queryItems{.label = [&](int slot) {
            return slot == 0 ? text("workspace.decision_graph.select_query").c_str()
                             : frame.queries[static_cast<std::size_t>(slot - 1)].path.c_str();
        }};
        static_cast<void>(
            Ui::ComboControl("##BehaviorTreeQuery", &queryIndex, static_cast<int>(frame.queries.size()) + 1, queryItems, m_fonts));
        selection.source = queryIndex == 0 ? Assets::AssetId{} : frame.queries[static_cast<std::size_t>(queryIndex - 1)].asset;
        std::optional<BehaviorTreeEditRequest> request;
        if (button("workspace.decision_graph.review_query", selection.source.IsValid()))
            request = makeEdit(BehaviorTreeEditOperation::ReviewQueryOutput);

        const auto *review = frame.queryReview;
        if (!review || review->asset != selection.source || review->node != id || review->documentRevision != revision ||
            review->task != task)
            return request;
        const auto timeout = DrawBehaviorTreeQueryFields(*review, textInputOwned);
        const auto operation = task ? BehaviorTreeEditOperation::AppendTask : BehaviorTreeEditOperation::SetQueryOutput;
        const auto action = task ? "workspace.decision_graph.edit_tree_append_task" : "workspace.decision_graph.apply_query_output";
        if (button(action, timeout.has_value()) && timeout)
            return makeEdit(operation, *timeout);
        return request;
    }

    /** @copydoc DecisionGraphAuthoringView::DrawBehaviorTreeQueryFields */
    std::optional<std::uint32_t> DecisionGraphAuthoringView::DrawBehaviorTreeQueryFields(const BehaviorTreeQueryReview &review,
                                                                                         bool &textInputOwned) {
        auto &selection = m_querySelection;
        const auto text = [&](std::string_view key) -> const std::string & {
            return m_localization.Get("editor", key);
        };
        const auto label = [&](std::string_view key) {
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text(key), Theme::Text(), m_fonts);
        };
        const auto &keys = review.keys;
        if (keys.empty()) {
            label("workspace.decision_graph.no_query_keys");
            return std::nullopt;
        }
        label("workspace.decision_graph.query_output_key");
        const auto key = std::ranges::find_if(keys, [&](const auto &entry) {
            return entry.first == selection.key;
        });
        int keyIndex = key == keys.end() ? 0 : static_cast<int>(key - keys.begin()) + 1;
        const Ui::ComboItemSource keyItems{.label = [&](int slot) {
            return slot == 0 ? text("workspace.decision_graph.select_query_key").c_str()
                             : keys[static_cast<std::size_t>(slot - 1)].second.c_str();
        }};
        static_cast<void>(Ui::ComboControl("##BehaviorTreeQueryKey", &keyIndex, static_cast<int>(keys.size()) + 1, keyItems, m_fonts));
        selection.key = keyIndex == 0 ? AI::BlackboardKeyId{} : keys[static_cast<std::size_t>(keyIndex - 1)].first;
        label("workspace.decision_graph.query_timeout");
        ImGui::PushID(selection.scope.c_str());
        static_cast<void>(Ui::InputTextControl("##BehaviorTreeQueryTimeout", selection.timeout, 11, m_fonts));
        textInputOwned = textInputOwned || ImGui::IsItemActive();
        ImGui::PopID();
        std::uint32_t timeout{};
        const auto *end = selection.timeout.data() + selection.timeout.size();
        const auto parsed = std::from_chars(selection.timeout.data(), end, timeout);
        if (selection.key.IsValid() && parsed.ec == std::errc{} && parsed.ptr == end && timeout != 0)
            return timeout;
        return std::nullopt;
    }

    /** @copydoc DecisionGraphAuthoringView::DrawBehaviorTreeSubtree */
    std::optional<BehaviorTreeEditRequest> DecisionGraphAuthoringView::DrawBehaviorTreeSubtree(const BehaviorTreeAuthoringFrame &frame,
                                                                                               const AI::BehaviorTreeNode &node,
                                                                                               bool canAppend) {
        const bool bound = node.control.kind == AI::DecisionControlKind::Subplan && node.call.has_value();
        if (!bound && node.kind != AI::BehaviorTreeNodeKind::Composite)
            return std::nullopt;
        const auto text = [&](std::string_view key) -> const std::string & {
            return m_localization.Get("editor", key);
        };
        const auto button = [&](std::string_view key, bool enabled) {
            return Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = m_fonts.sans});
        };
        auto &selection = m_treeSelection;
        const auto chosen = std::ranges::find(frame.subtrees, selection.subtree, &DecisionSchemaChoice::asset);
        auto targetIndex = chosen == frame.subtrees.end() ? 0 : static_cast<int>(chosen - frame.subtrees.begin()) + 1;
        const auto &placeholder = text("workspace.decision_graph.select_subtree");
        const Ui::ComboItemSource targets{
            .label = [&](int slot) -> const char * {
            return slot == 0 ? placeholder.c_str() : frame.subtrees[static_cast<std::size_t>(slot - 1)].path.c_str();
        },
            .enabled =
                [&](int slot) {
            return slot == 0 || frame.subtrees[static_cast<std::size_t>(slot - 1)].asset != frame.asset;
        },
        };
        if (bound)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            std::format("{} {}", text("workspace.decision_graph.subtree_bound"), node.call->asset.Value()), Theme::Text(),
                            m_fonts);
        static_cast<void>(
            Ui::ComboControl("##BehaviorTreeSubtree", &targetIndex, static_cast<int>(frame.subtrees.size()) + 1, targets, m_fonts));
        selection.subtree = targetIndex == 0 ? Assets::AssetId{} : frame.subtrees[static_cast<std::size_t>(targetIndex - 1)].asset;
        const auto [instance, revision] = frame.fence;
        std::optional<BehaviorTreeEditRequest> request;
        if (button("workspace.decision_graph.review_subtree", selection.subtree.IsValid() && selection.subtree != frame.asset)) {
            request = BehaviorTreeEditRequest{.instance = instance,
                                              .revision = revision,
                                              .operation = BehaviorTreeEditOperation::ReviewSubtree,
                                              .node = selection.node,
                                              .subtreeTarget = selection.subtree};
        }
        const auto *review = frame.subtreeReview;
        const bool reviewed = review && !frame.subtreeReviewStale && review->asset == selection.subtree &&
                              review->documentRevision == revision && review->catalogRevision == frame.palette.revision &&
                              review->registryRevision == frame.registryRevision;
        if (reviewed)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.subtree_reviewed"), Theme::Text(), m_fonts);
        const auto action = bound ? "workspace.decision_graph.retarget_subtree" : "workspace.decision_graph.append_subtree";
        if (button(action, reviewed && (bound || canAppend)) && review) {
            return BehaviorTreeEditRequest{.instance = instance,
                                           .revision = revision,
                                           .operation = bound ? BehaviorTreeEditOperation::RetargetSubtree
                                                              : BehaviorTreeEditOperation::AppendSubtree,
                                           .node = selection.node,
                                           .subtree = *review};
        }
        return request;
    }

    /** @copydoc DecisionGraphAuthoringView::DrawBehaviorTree */
    std::optional<BehaviorTreeEditRequest> DecisionGraphAuthoringView::DrawBehaviorTree(const BehaviorTreeAuthoringFrame &frame,
                                                                                        bool &textInputOwned) {
        const auto [instance, revision] = frame.fence;
        SelectBehaviorTreeNode(instance, std::nullopt);
        auto &selection = m_treeSelection;
        const auto text = [&](std::string_view key) -> const std::string & {
            return m_localization.Get("editor", key);
        };
        const auto button = [&](std::string_view key, bool enabled) {
            return Ui::Button({.label = text(key).c_str(), .enabled = enabled, .font = m_fonts.sans});
        };
        std::optional<BehaviorTreeEditRequest> request;
        const auto emit = [&](BehaviorTreeEditOperation operation, AI::DecisionNodeId node = {},
                              std::optional<DecisionTaskSelection> task = {}) {
            request =
                BehaviorTreeEditRequest{.instance = instance, .revision = revision, .operation = operation, .node = node, .task = task};
        };
        using enum BehaviorTreeEditOperation;
        if (button("workspace.decision_graph.edit_save", frame.dirty))
            emit(Save);
        if (button("workspace.decision_graph.edit_undo", frame.canUndo))
            emit(Undo);
        if (button("workspace.decision_graph.edit_redo", frame.canRedo))
            emit(Redo);

        const auto nodes = frame.tree.Nodes();
        if (nodes.empty())
            return request;
        const auto found = std::ranges::find_if(nodes, [&](const auto &node) {
            return node.id.Value() == selection.node.Value();
        });
        auto index = found == nodes.end() ? 0 : static_cast<int>(found - nodes.begin());
        std::array<char, 24> id{};
        const Ui::ComboItemSource nodeItems{.label = [&](int slot) -> const char * {
            const auto &node = nodes[static_cast<std::size_t>(slot)];
            if (!node.displayName.empty())
                return node.displayName.c_str();
            const auto printed = std::to_chars(id.data(), id.data() + id.size() - 1, node.id.Value());
            *printed.ptr = '\0';
            return id.data();
        }};
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.edit_tree_node"), Theme::Text(), m_fonts);
        static_cast<void>(Ui::ComboControl("##BehaviorTreeNode", &index, static_cast<int>(nodes.size()), nodeItems, m_fonts));
        const auto &node = nodes[static_cast<std::size_t>(index)];
        selection.node = AI::DecisionNodeId::Create(node.id.Value()).Value();
        const auto selected = selection.node;
        DrawDecisionTaskProperties(node.properties, m_localization, m_fonts);
        const auto edges = frame.tree.Edges();
        const auto incoming = std::ranges::find(edges, node.id, &AI::BehaviorTreeEdge::targetNode);
        if (incoming == edges.end())
            return request;
        const auto hasEarlier = [&](const auto &edge) {
            return edge.sourceNode == incoming->sourceNode && edge.order < incoming->order;
        };
        const bool hasLater = std::ranges::any_of(edges, [&](const auto &edge) {
            return edge.sourceNode == incoming->sourceNode && edge.order > incoming->order;
        });
        const auto ordinal = std::ranges::count_if(edges, hasEarlier) + 1;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, std::format("{} {}", text("workspace.decision_graph.edit_tree_order"), ordinal),
                        Theme::Text(), m_fonts);
        const bool room = nodes.size() < AI::BehaviorTreeAssetHardLimits::Nodes && edges.size() < AI::BehaviorTreeAssetHardLimits::Edges;
        if (button("workspace.decision_graph.edit_tree_wrap_sequence", room))
            emit(WrapSequence, selected);
        if (button("workspace.decision_graph.edit_tree_wrap_selector", room))
            emit(WrapSelector, selected);
        if (button("workspace.decision_graph.edit_tree_move_earlier", ordinal > 1))
            emit(MoveEarlier, selected);
        if (button("workspace.decision_graph.edit_tree_move_later", hasLater))
            emit(MoveLater, selected);
        const auto children = static_cast<std::size_t>(std::ranges::count(edges, node.id, &AI::BehaviorTreeEdge::sourceNode));
        const bool canAppend = room && children < node.maximumChildren;
        if (auto subtree = DrawBehaviorTreeSubtree(frame, node, canAppend))
            request = std::move(subtree);

        if (node.kind == AI::BehaviorTreeNodeKind::Task) {
            const auto type = AI::DecisionNodeTypeId::Create(node.type.Value());
            if (node.control.kind == AI::DecisionControlKind::Task && type.HasValue()) {
                const AI::DecisionVersionRange version{node.typeVersion.major, node.typeVersion.major};
                const TaskPropertyBinding binding{selected, type.Value(), version, node.properties};
                const DecisionTaskPropertyCatalog catalog{frame.propertyChoices, frame.palette.revision};
                if (auto edit = DrawTaskPropertyEditor(frame.fence, AI::DecisionPlanKind::BehaviorTree, catalog, binding, nodes,
                                                       m_treeTaskProperty, textInputOwned)) {
                    emit(SetTaskProperty, selected, edit->task);
                    request->property = std::move(edit->property);
                }
            }
            if (auto query = DrawBehaviorTreeQueryOutput(frame, node, textInputOwned))
                request = std::move(query);
            const auto *parent = frame.tree.FindNode(incoming->sourceNode);
            const auto siblings = std::ranges::count(edges, incoming->sourceNode, &AI::BehaviorTreeEdge::sourceNode);
            if (button("workspace.decision_graph.edit_tree_delete", parent && static_cast<std::size_t>(siblings) > parent->minimumChildren))
                emit(DeleteTask, selected);
            return request;
        }

        if (button("workspace.decision_graph.edit_tree_unwrap", children == 1))
            emit(UnwrapComposite, selected);
        const auto *task = DrawDecisionTaskPalette(frame.palette, selection.palette, m_localization, m_fonts, textInputOwned);
        if (task) {
            const DecisionTaskSelection evidence{task->type, task->provider, task->version, frame.palette.revision};
            if (task->queryOutput) {
                if (canAppend) {
                    if (auto query = DrawBehaviorTreeQueryOutput(frame, node, textInputOwned, evidence))
                        request = std::move(query);
                }
            } else if (button("workspace.decision_graph.edit_tree_append_task", canAppend)) {
                emit(AppendTask, selected, evidence);
            }
        }
        return request;
    }
}  // namespace Horo::Editor
