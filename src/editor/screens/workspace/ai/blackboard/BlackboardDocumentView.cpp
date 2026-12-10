#include "BlackboardDocumentView.h"

#include "BlackboardKeyWidgets.h"
#include "BlackboardScalarInput.h"
#include "BlackboardWorkspaceDocument.h"
#include "Horo/AI/BlackboardUsageInspection.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/Editor/EditorUiComponents.h"

#include <algorithm>
#include <array>
#include <format>
#include <span>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Admits the first intent against the displayed revision in draw order. */
        struct BlackboardFrame final {
            BlackboardFieldControls fields;
            BlackboardDocumentFence fence;
            std::optional<BlackboardWorkspaceRequest> &request;
            bool commandPending;

            bool Request(BlackboardWorkspaceRequest intent) const {
                if (commandPending || request)
                    return false;
                intent.fence = fence;
                request = std::move(intent);
                return true;
            }

            void Request(BlackboardDocumentOperation operation) const {
                Request({.operation = operation});
            }

            void Edit(BlackboardSchemaEdit edit) const {
                Request({.operation = BlackboardDocumentOperation::Edit, .edit = std::move(edit)});
            }
        };

        /** @brief Renders one prepared source occurrence or a coverage gap. */
        void DrawUsageRow(const BlackboardFieldControls &fields, const BlackboardUsageRow &row) {
            if (const auto *label = std::get_if<std::string>(&row)) {
                fields.Label(*label);
                return;
            }
            const auto &gap = std::get<BlackboardUsageGapRow>(row);
            fields.Caption(gap.captionKey);
            if (gap.asset)
                fields.Label(gap.asset->ToString());
            if (gap.node)
                fields.Label(std::to_string(gap.node->Value()));
            if (gap.diagnosticCode)
                fields.Label(*gap.diagnosticCode);
        }

        /** @brief Pages the captured rows without copying the usage collections. */
        void DrawUsagePage(const BlackboardFieldControls &fields, const BlackboardUsageReviewView &review, std::size_t &page) {
            constexpr std::size_t RowsPerPage = 12;
            const auto count = review.decisionUsages + review.queryUsages + review.schemaBindings + review.gaps;
            if (!count)
                return;
            const auto lastPage = (count - 1) / RowsPerPage;
            page = std::min(page, lastPage);
            const auto start = page * RowsPerPage;
            const auto end = std::min(start + RowsPerPage, count);
            for (auto index = start; index < end; ++index)
                DrawUsageRow(fields, review.readRow(*review.publication, index));
            if (lastPage) {
                fields.Label(std::format("{} / {}", page + 1, lastPage + 1));
                if (fields.Button("usage_previous", page > 0))
                    --page;
                if (fields.Button("usage_next", page < lastPage))
                    ++page;
            }
        }

        /** @brief Labels the evidence present in the current review. */
        void DrawUsageSummary(const BlackboardFieldControls &fields, const BlackboardUsageReviewView &review) {
            if (review.decisionUsages)
                fields.Caption("usage_found");
            else if (!review.queryUsages)
                fields.Caption("usage_none");
            if (review.queryUsages)
                fields.Caption("usage_query_outputs");
            if (review.schemaBindings)
                fields.Caption("usage_schema_bindings");
            if (review.gaps)
                fields.Caption("usage_incomplete");
            if (review.replacement) {
                fields.Caption("usage_retarget_candidates");
                fields.Label(std::to_string(review.decisionRetargets));
                fields.Caption("usage_retarget_reviewed_destination");
                fields.Label(std::to_string(review.replacement->Value()));
            }
            if (review.validatedDecisionRoots) {
                fields.Caption("usage_closure_valid");
                fields.Label(std::to_string(*review.validatedDecisionRoots));
            }
        }

        /** @brief Lists compatible destinations in authored row order under the current clean document fence. */
        std::optional<AI::BlackboardKeyId> DrawRetargetDestination(const BlackboardFrame &frame, const BlackboardSchemaSource &source,
                                                                   const BlackboardSchemaRow &original, std::span<const std::string> rowIds,
                                                                   std::optional<AI::BlackboardKeyId> current) {
            std::array<std::size_t, AI::MaximumBlackboardKeys> entries{};
            std::size_t total = 1;
            int selected = 0;
            for (std::size_t row = 0; row < source.rows.size(); ++row) {
                const auto &key = source.rows[row].descriptor;
                if (!AI::IsCompatibleBlackboardReplacement(original.descriptor, key))
                    continue;
                if (key.key == current)
                    selected = static_cast<int>(total);
                entries[total++] = row;
            }
            if (total == 1)
                return {};
            frame.fields.Caption("review_retarget_destination");
            const Ui::ComboItemSource choices{.label = [&](int index) {
                if (index == 0)
                    return frame.fields.Text("review_retarget_none").c_str();
                const auto row = entries[static_cast<std::size_t>(index)];
                return source.rows[row].displayName ? source.rows[row].displayName->c_str() : rowIds[row].c_str();
            }};
            static_cast<void>(
                Ui::ComboControl("BlackboardRetargetTarget", &selected, static_cast<int>(total), choices, frame.fields.fonts));
            if (!selected)
                return {};
            return source.rows[entries[static_cast<std::size_t>(selected)]].descriptor.key;
        }

        /** @brief Displays scoped review evidence for the selected durable key. */
        void DrawUsages(const BlackboardFrame &frame, const BlackboardDocumentViewFrame &view, BlackboardDocumentDraft &draft) {
            const auto &document = view.document;
            const auto &snapshot = document.snapshot;
            const auto key = draft.proposed.key;
            if (frame.fields.Button("usage_review",
                                    document.usageReviewAvailable && !document.reviewingUsages && !snapshot.dirty && !snapshot.conflict) &&
                frame.Request({.operation = BlackboardDocumentOperation::ReviewUsages, .reviewKey = key}))
                draft.usagePage = 0;
            if (document.reviewingUsages)
                frame.fields.Caption("usage_pending");
            const auto *review = view.usageReview;
            if (!review || review->key != key)
                return;
            if (!review->current) {
                frame.fields.Caption("usage_stale");
                return;
            }
            bool matchesProposal = false;
            if (const auto &preview = document.referencePreview) {
                const auto keys = preview->schema->Keys();
                const auto found = std::ranges::lower_bound(keys, key, {}, &AI::BlackboardKeyDescriptor::key);
                if (found == keys.end() || found->key != key) {
                    matchesProposal = review->replacement == draft.replacement;
                    frame.fields.Caption("usage_preview_removal");
                } else if (*found == draft.proposed) {
                    matchesProposal = true;
                    frame.fields.Caption("usage_preview_change");
                }
            }
            DrawUsageSummary(frame.fields, *review);
            DrawUsagePage(frame.fields, *review, draft.usagePage);
            if (matchesProposal && review->hasCommitEvidence && !review->gaps) {
                frame.fields.Caption("reference_apply_scope");
                if (!document.referenceEditReady)
                    frame.fields.Caption("reference_apply_participants");
                if (frame.fields.Button("reference_apply", document.referenceEditReady))
                    frame.Request({.operation = BlackboardDocumentOperation::ApplyReviewedEdit, .expectedReview = review->publication});
            }
        }

        /** @brief Shows actionable source conflicts alongside shared save and history controls. */
        void DrawSourceTools(const BlackboardFrame &frame, const BlackboardWorkspaceDocument &document) {
            const auto &snapshot = document.snapshot;
            using enum BlackboardDocumentOperation;
            if (frame.fields.Button(document.referenceEditStaged ? "reference_save" : "save", snapshot.dirty && !snapshot.conflict))
                frame.Request(Save);
            if (frame.fields.Button("reload", !snapshot.dirty))
                frame.Request(Reload);
            if (snapshot.conflict && snapshot.dirty) {
                const bool enabled = !document.referenceEditStaged;
                if (frame.fields.Button("reload_discard", enabled))
                    frame.Request(ReloadDiscardingDraft);
                if (frame.fields.Button("merge_external", enabled))
                    frame.Request(MergeExternal);
                if (frame.fields.Button("keep_local", enabled))
                    frame.Request(KeepLocal);
            }
            if (document.recovery) {
                if (frame.fields.Button("restore_recovery", !snapshot.dirty && !snapshot.conflict))
                    frame.Request({.operation = RestoreRecovery, .recovery = document.recovery});
                if (frame.fields.Button("discard_recovery"))
                    frame.Request({.operation = DiscardRecovery, .recovery = document.recovery});
            }
            if (frame.fields.Button("undo", snapshot.canUndo))
                frame.Request(Undo);
            if (frame.fields.Button("redo", snapshot.canRedo))
                frame.Request(Redo);
            if (snapshot.conflict)
                Ui::ErrorText(frame.fields.Text("conflict").c_str(), frame.fields.fonts);
            else if (document.diagnostic)
                Ui::ErrorText(frame.fields.Text("operation_failed").c_str(), frame.fields.fonts);
        }
    }  // namespace

    /** @copydoc DrawBlackboardDocumentView */
    BlackboardDocumentViewOutput DrawBlackboardDocumentView(BlackboardDocumentDraft &draft, const BlackboardDocumentViewFrame &view,
                                                            const ILocalizationService &localization, const Theme::Fonts &fonts) {
        const auto &document = view.document;
        const auto &snapshot = document.snapshot;
        const auto &rows = snapshot.source->rows;
        BlackboardDocumentViewOutput output;
        const BlackboardFrame frame{{localization, fonts, output.textInputOwned},
                                    {snapshot.document.instance, snapshot.revision},
                                    output.request,
                                    view.commandPending};
        if (draft.fence.instance != frame.fence.instance) {
            draft.selected = {};
            draft.diagnosticKeyRequest = 0;
        }
        const auto selected = std::ranges::find_if(rows, [&](const BlackboardSchemaRow &entry) {
            return entry.descriptor.key == draft.selected;
        });
        int rowIndex = selected == rows.end() ? 0 : static_cast<int>(selected - rows.begin());
        const auto selectRow = [&](int index) {
            const auto &selectedRow = rows[static_cast<std::size_t>(index)];
            draft.selected = selectedRow.descriptor.key;
            draft.name = selectedRow.displayName.value_or("");
            draft.proposed = selectedRow.descriptor;
            draft.replacement.reset();
            draft.numericDefault = BlackboardNumericDefaultText(selectedRow.descriptor.defaultValue);
            draft.coordinateDefault = BlackboardCoordinateDefaultText(selectedRow.descriptor.defaultValue);
            draft.collectionDefaultItem.reset();
            draft.usagePage = 0;
        };
        if (draft.fence.instance != frame.fence.instance || draft.fence.revision != frame.fence.revision) {
            draft.fence = frame.fence;
            draft.rowIds.clear();
            for (const auto &row : rows)
                draft.rowIds.push_back(std::to_string(row.descriptor.key.Value()));
            if (!rows.empty())
                selectRow(rowIndex);
        }
        if (draft.diagnosticKeyRequest != document.diagnosticKeyRequest) {
            draft.diagnosticKeyRequest = document.diagnosticKeyRequest;
            const auto target = std::ranges::find_if(rows, [&](const auto &row) {
                return row.descriptor.key == document.diagnosticKey;
            });
            if (target != rows.end()) {
                rowIndex = static_cast<int>(target - rows.begin());
                selectRow(rowIndex);
            }
        }

        DrawSourceTools(frame, document);
        if (document.referenceEditStaged)
            return output;
        if (frame.fields.Button("add", snapshot.nextKey.has_value() && rows.size() < AI::MaximumBlackboardKeys))
            frame.Edit(AddBlackboardKey{{.descriptor = {.key = *snapshot.nextKey}}, rows.size()});
        if (rows.empty()) {
            frame.fields.Caption("no_keys");
            return output;
        }

        frame.fields.Caption("keys");
        const Ui::ComboItemSource display{.label = [&](int index) {
            const auto slot = static_cast<std::size_t>(index);
            const auto &row = rows[slot];
            return row.displayName ? row.displayName->c_str() : draft.rowIds[slot].c_str();
        }};
        if (Ui::ComboControl("BlackboardKey", &rowIndex, static_cast<int>(rows.size()), display, frame.fields.fonts))
            selectRow(rowIndex);
        const auto index = static_cast<std::size_t>(rowIndex);
        const auto &row = rows[index];
        draft.selected = row.descriptor.key;
        ImGui::PushID(draft.rowIds[index].c_str());
        frame.fields.Caption("name");
        const bool rename = frame.fields.Input("BlackboardName", draft.name, AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes + 1);
        if (frame.fields.Button("apply_name", AI::IsValidBlackboardDisplayName(draft.name)) || rename)
            frame.Edit(RenameBlackboardKey{draft.selected, draft.name});
        if (frame.fields.Button("move_up", index > 0))
            frame.Edit(MoveBlackboardKey{draft.selected, index - 1});
        if (frame.fields.Button("move_down", index + 1 < rows.size()))
            frame.Edit(MoveBlackboardKey{draft.selected, index + 1});

        const auto durable = snapshot.durableSchema->Keys();
        const bool draftKey = !std::ranges::binary_search(durable, draft.selected, {}, &AI::BlackboardKeyDescriptor::key);
        if (draftKey) {
            if (frame.fields.Button("remove"))
                frame.Edit(RemoveBlackboardKey{draft.selected});
            auto changed = row.descriptor;
            DrawBlackboardKeyFields(frame.fields, changed, draft.numericDefault, draft.coordinateDefault, draft.collectionDefaultItem,
                                    true);
            if (changed != row.descriptor)
                frame.Edit(EditBlackboardKey{std::move(changed)});
        } else {
            frame.fields.Caption("reference_required");
            const bool canReview = document.usageReviewAvailable && !document.reviewingUsages && !snapshot.dirty && !snapshot.conflict;
            DrawBlackboardKeyFields(frame.fields, draft.proposed, draft.numericDefault, draft.coordinateDefault,
                                    draft.collectionDefaultItem, canReview);
            if (frame.fields.Button("review_change", canReview && draft.proposed != row.descriptor)) {
                frame.Request({.operation = BlackboardDocumentOperation::ReviewUsages, .edit = EditBlackboardKey{draft.proposed}});
                draft.usagePage = 0;
            }
            if (canReview && rows.size() > 1)
                draft.replacement = DrawRetargetDestination(frame, *snapshot.source, row, draft.rowIds, draft.replacement);
            if (frame.fields.Button("review_removal", canReview && rows.size() > 1)) {
                frame.Request({.operation = BlackboardDocumentOperation::ReviewUsages,
                               .edit = RemoveBlackboardKey{draft.selected},
                               .replacement = draft.replacement});
                draft.usagePage = 0;
            }
            DrawUsages(frame, view, draft);
        }
        ImGui::PopID();
        return output;
    }
}  // namespace Horo::Editor
