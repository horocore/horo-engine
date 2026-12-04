#include "LanguageResult.h"

#include "Horo/Editor/SourceDocumentErrors.h"
#include "Horo/Editor/SourceEditingPlan.h"

#include <algorithm>
#include <new>
#include <span>
#include <string_view>
#include <utility>

namespace Horo::Editor::Language {
    namespace {
        /** @brief Contiguous replacement and caret derived from disjoint source edits. */
        struct CombinedSourceEdit final {
            LanguageByteSpan span;
            std::string text;
            std::size_t caret{};
        };

        /** @brief Preserves unchanged bytes and puts the caret after the primary edit or the final edit. */
        std::optional<CombinedSourceEdit> CombineLanguageEdits(const std::string_view source, std::span<const LanguageTextEdit> edits,
                                                               const std::optional<LanguageByteSpan> primary) {
            CombinedSourceEdit combined{.span = {edits.front().span.start, edits.back().span.end}};
            auto cursor = combined.span.start;
            bool foundPrimary = false;
            for (const auto &edit : edits) {
                if (edit.span.start > edit.span.end || edit.span.end > source.size())
                    return std::nullopt;
                combined.text.append(source.substr(cursor, edit.span.start - cursor));
                combined.text.append(edit.replacement);
                if (primary && edit.span == *primary) {
                    if (foundPrimary)
                        return std::nullopt;
                    foundPrimary = true;
                    combined.caret = combined.span.start + combined.text.size();
                }
                cursor = edit.span.end;
            }
            if (primary && !foundPrimary)
                return std::nullopt;
            if (!primary)
                combined.caret = combined.span.start + combined.text.size();
            return combined;
        }

        /** @brief Plans disjoint replacements through the existing single-edit history contract. */
        Result<SourceEditingPlan> PlanLanguageEdits(const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                                    std::vector<LanguageTextEdit> edits, std::optional<LanguageByteSpan> primary) {
            using Output = Result<SourceEditingPlan>;
            if (edits.empty() || !OrderLanguageEdits(edits))
                return Output::Failure(MakeError(SourceDocumentErrors::Invalid));
            const auto replacement = CombineLanguageEdits(source.Text(), edits, primary);
            if (!replacement)
                return Output::Failure(MakeError(SourceDocumentErrors::Invalid));
            auto range = view;
            range.anchor = replacement->span.start;
            range.caret = replacement->span.end;
            auto plan = PlanSourceReplacement(source, range, replacement->text);
            if (plan.HasError())
                return plan;
            auto resolved = std::move(plan).Value();
            resolved.before = view;
            resolved.after.anchor = replacement->caret;
            resolved.after.caret = replacement->caret;
            return Output::Success(std::move(resolved));
        }
    }  // namespace

    /** @copydoc OrderLanguageEdits */
    bool OrderLanguageEdits(std::vector<LanguageTextEdit> &edits) {
        std::ranges::stable_sort(edits, {}, &LanguageTextEdit::span);
        return std::ranges::adjacent_find(edits, [](const auto &left, const auto &right) {
            return left.span.end > right.span.start;
        }) == edits.end();
    }

    /** @copydoc PlanLanguageCompletion */
    Result<SourceEditingPlan> PlanLanguageCompletion(const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                                     const LanguageCompletionItem &item) {
        using Output = Result<SourceEditingPlan>;
        if (!source.IsCurrent())
            return Output::Failure(MakeError(SourceDocumentErrors::Stale));
        if (item.edits.empty() && !item.primaryEdit)
            return PlanSourceReplacement(source, view, item.insertText);

        auto edits = item.edits;
        const auto [start, end] = std::minmax(view.anchor, view.caret);
        const auto primary = item.primaryEdit.value_or(LanguageByteSpan{start, end});
        if (!item.primaryEdit)
            edits.push_back({primary, item.insertText});
        return PlanLanguageEdits(source, view, std::move(edits), primary);
    }

    /** @copydoc PlanLanguageCodeAction */
    Result<SourceEditingPlan> PlanLanguageCodeAction(const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                                     const LanguageCodeAction &action) {
        if (!source.IsCurrent())
            return Result<SourceEditingPlan>::Failure(MakeError(SourceDocumentErrors::Stale));
        try {
            return PlanLanguageEdits(source, view, action.edits, std::nullopt);
        } catch (const std::bad_alloc &) {
            return Result<SourceEditingPlan>::Failure(MakeError(SourceDocumentErrors::TooLarge));
        }
    }
}  // namespace Horo::Editor::Language
