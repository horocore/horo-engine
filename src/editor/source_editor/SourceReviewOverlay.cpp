#include "SourceReviewOverlay.h"

#include "Horo/Editor/ProposedChangeSet.h"
#include "SourceWidgetText.h"

#include <algorithm>
#include <array>
#include <functional>

namespace Horo::Editor {
    namespace {
        /** @brief Keeps a tooltip on one logical line without hiding a leading line ending or indentation. */
        std::string Excerpt(std::string_view text) {
            constexpr std::size_t MaximumBytes = 160;
            std::string excerpt;
            while (!text.empty() && excerpt.size() + 2 <= MaximumBytes) {
                // Escape a leading literal backslash too, so source text such as "\n" differs from a newline.
                const auto escape = std::string_view{"\r\n\t\f\\"}.find(text.front());
                if (escape == std::string_view::npos)
                    break;
                excerpt.push_back('\\');
                excerpt.push_back("rntf\\"[escape]);
                text.remove_prefix(1);
            }
            const auto bounded = text.substr(0, MaximumBytes - excerpt.size());
            auto end = std::min(bounded.size(), bounded.find_first_of("\r\n\t\f"));
            while (end > 0 && end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U)
                --end;
            excerpt.append(text.substr(0, end));
            if (end < text.size())
                excerpt += "…";
            return excerpt;
        }

        /** @brief Exposes actual removed and added text without reproducing the provider patch. */
        std::string Description(const std::string_view before, const std::string_view after) {
            std::string description;
            if (!before.empty())
                description = "- " + Excerpt(before);
            if (!after.empty()) {
                if (!description.empty())
                    description += '\n';
                description += "+ " + Excerpt(after);
            }
            return description;
        }

        /** @brief Maps original bytes to drawable scalar and line-ending boundaries. */
        SourceReviewChange Change(const SourceDocumentSnapshot &source, const std::size_t offset, const std::string_view before,
                                  const std::string_view after) {
            const auto begin = SourceWidgetText::ClampOffset(source, offset);
            auto end = offset + before.size();
            if (!SourceWidgetText::Boundary(source, end))
                ++end;  // The minimal changed region can end inside a CRLF pair.
            const auto kind = before.empty()  ? SourceReviewKind::Added
                              : after.empty() ? SourceReviewKind::Removed
                                              : SourceReviewKind::Modified;
            return {begin, std::max(end, begin), kind, Description(before, after)};
        }

        /** @brief Trims unchanged bytes while keeping the remaining review range on source boundaries. */
        SourceReviewChange ChangedBytes(const SourceDocumentSnapshot &source, const std::size_t offset, const std::string_view before,
                                        const std::string_view after) {
            auto [prefix, suffix] = SourceWidgetText::Compare(before, after);
            const auto splitsCrLf = [](const std::string_view text, const std::size_t at) {
                return at > 0 && at < text.size() && text[at - 1] == '\r' && text[at] == '\n';
            };
            // Keep both sides of a changed line ending visible, even when they share the CR or LF byte.
            if (splitsCrLf(before, prefix) || splitsCrLf(after, prefix))
                --prefix;
            if (splitsCrLf(before, before.size() - suffix) || splitsCrLf(after, after.size() - suffix))
                --suffix;
            return Change(source, offset + prefix, before.substr(prefix, before.size() - prefix - suffix),
                          after.substr(prefix, after.size() - prefix - suffix));
        }

        constexpr auto MaximumReviewRanges = Proposals::Limits{}.maximumHunksPerFile;

        struct SourceLine final {
            std::string_view text;
            std::size_t offset{};
            std::size_t hash{};
        };

        /** @brief Reads bounded, unnormalized source lines and groups candidates by hash for exact matching. */
        std::span<const SourceLine> ReadLines(std::string_view text, const std::span<SourceLine> storage) {
            std::size_t offset{}, count{};
            while (!text.empty()) {
                if (count == storage.size())
                    return {};
                const auto ending = text.find_first_of("\r\n");
                const bool crlf = ending < text.size() - 1 && text[ending] == '\r' && text[ending + 1] == '\n';
                const auto bytes = ending == std::string_view::npos ? text.size() : ending + (crlf ? 2 : 1);
                const auto line = text.substr(0, bytes);
                storage[count++] = {line, offset, std::hash<std::string_view>{}(line)};
                text.remove_prefix(bytes);
                offset += bytes;
            }
            const auto lines = storage.first(count);
            std::ranges::sort(lines, {}, &SourceLine::hash);
            return lines;
        }

        struct CommonLine final {
            std::size_t beforeOffset{};
            std::size_t afterOffset{};
            std::size_t bytes{};
        };

        /** @brief Accepts only unique, byte-identical anchors whose original order survives the edit. */
        std::span<const CommonLine> FindCommonLines(const std::span<const SourceLine> before, const std::span<const SourceLine> after,
                                                    const std::span<CommonLine> storage) {
            std::size_t count{};
            for (std::size_t index = 0; index < before.size(); ++index) {
                const auto &line = before[index];
                if ((index != 0 && before[index - 1].hash == line.hash) ||
                    (index + 1 < before.size() && before[index + 1].hash == line.hash))
                    continue;
                const auto other = std::ranges::equal_range(after, line.hash, {}, &SourceLine::hash);
                if (other.size() == 1 && other.begin()->text == line.text)
                    storage[count++] = {line.offset, other.begin()->offset, line.text.size()};
            }
            const auto common = storage.first(count);
            std::ranges::sort(common, {}, &CommonLine::beforeOffset);
            return std::ranges::is_sorted(common, {}, &CommonLine::afterOffset) ? common : std::span<const CommonLine>{};
        }

        struct ChangedSpan final {
            std::size_t offset{};
            std::string_view before;
            std::string_view after;
        };

        /** @brief Keeps unchanged outer lines from exhausting the bounded alignment workspace. */
        ChangedSpan TrimOuterContext(const std::string_view before, const std::string_view after) {
            const auto [prefix, suffix] = SourceWidgetText::Compare(before, after);
            auto leading = before.substr(0, prefix);
            // The common prefix may end at the CR of a CRLF on just one side.
            if (leading.ends_with('\r') && (before.substr(prefix).starts_with('\n') || after.substr(prefix).starts_with('\n')))
                leading.remove_suffix(1);
            const auto lastBreak = leading.find_last_of("\r\n");
            const auto start = lastBreak == std::string_view::npos ? 0 : lastBreak + 1;
            const auto trailing = before.substr(before.size() - suffix);
            const auto firstBreak = trailing.find_first_of("\r\n");
            std::size_t trim{};
            if (firstBreak != std::string_view::npos) {
                const auto ending = trailing.substr(firstBreak);
                trim = ending.size() - (ending.starts_with("\r\n") ? 2 : 1);
            }
            return {start, before.substr(start, before.size() - start - trim), after.substr(start, after.size() - start - trim)};
        }

        /** @brief Finds changed spans between exact common lines or returns empty to keep a coarse review range. */
        std::span<const ChangedSpan> SplitAtCommonLines(const std::string_view before, const std::string_view after,
                                                        const std::span<ChangedSpan> storage) {
            std::array<SourceLine, MaximumReviewRanges> beforeLines, afterLines;
            std::array<CommonLine, MaximumReviewRanges> anchors;
            const auto common = FindCommonLines(ReadLines(before, beforeLines), ReadLines(after, afterLines), anchors);
            if (common.empty())
                return {};
            std::size_t beforeOffset{}, afterOffset{}, count{};
            const auto add = [&](const std::size_t beforeEnd, const std::size_t afterEnd) {
                const auto original = before.substr(beforeOffset, beforeEnd - beforeOffset);
                const auto replacement = after.substr(afterOffset, afterEnd - afterOffset);
                if (original == replacement)
                    return true;
                if (count == storage.size())
                    return false;
                storage[count++] = {beforeOffset, original, replacement};
                return true;
            };
            for (const auto &line : common) {
                if (!add(line.beforeOffset, line.afterOffset))
                    return {};
                beforeOffset = line.beforeOffset + line.bytes;
                afterOffset = line.afterOffset + line.bytes;
            }
            return add(before.size(), after.size()) ? storage.first(count) : std::span<const ChangedSpan>{};
        }

        /** @brief Projects a single canonical hunk into bounded visual changes without changing the review decision unit. */
        void AppendHunkReview(const SourceDocumentSnapshot &source, const Proposals::TextHunk &hunk, const std::size_t budget,
                              std::vector<SourceReviewChange> &changes) {
            if (budget > 1 && hunk.before.find_first_of("\r\n") != std::string_view::npos &&
                hunk.after.find_first_of("\r\n") != std::string_view::npos) {
                std::array<ChangedSpan, MaximumReviewRanges> storage;
                const auto inner = TrimOuterContext(hunk.before, hunk.after);
                const auto spans = SplitAtCommonLines(inner.before, inner.after, std::span{storage}.first(budget));
                if (!spans.empty()) {
                    for (const auto &span : spans)
                        changes.push_back(ChangedBytes(source, static_cast<std::size_t>(hunk.offset) + inner.offset + span.offset,
                                                       span.before, span.after));
                    return;
                }
            }
            changes.push_back(ChangedBytes(source, static_cast<std::size_t>(hunk.offset), hunk.before, hunk.after));
        }

        /** @brief Resolves file-backed edit coordinates and their original path. */
        std::span<const Proposals::TextHunk> Hunks(const Proposals::FileOperation &operation) {
            if (const auto *edit = std::get_if<Proposals::EditFile>(&operation))
                return edit->hunks;
            if (const auto *rename = std::get_if<Proposals::RenameFile>(&operation))
                return rename->hunks;
            return {};
        }
    }  // namespace

    /** @copydoc SourceReviewOverlay::Capture */
    Result<SourceReviewOverlay> SourceReviewOverlay::Capture(const Proposals::ChangeSet &proposal, const Proposals::WorkspaceEditPlan &plan,
                                                             const std::size_t operationIndex) {
        using ResultType = Result<SourceReviewOverlay>;
        const auto files = proposal.Files();
        if (proposal.Digest() != plan.proposal || operationIndex >= files.size() || files.size() != plan.entries.size())
            return ResultType::Failure(MakeError(Proposals::Errors::Invalid));
        const auto *preview = std::get_if<Proposals::FilePreview>(&plan.entries[operationIndex]);
        if (!preview || !preview->before.IsCurrent())
            return ResultType::Failure(MakeError(Proposals::Errors::StaleBase));
        const auto &operation = files[operationIndex];
        const auto *base = std::visit([](const auto &file) -> const Proposals::FileBase * {
            if constexpr (requires { file.base; })
                return &file.base;
            return nullptr;
        }, operation);
        if (!base)
            return ResultType::Failure(MakeError(Proposals::Errors::Invalid));
        const auto hunks = Hunks(operation);
        const auto validated = preview->ValidateSource(*base, hunks);
        if (validated.HasError())
            return ResultType::Failure(validated.ErrorValue());
        SourceReviewOverlay overlay;
        overlay.source_ = preview->before;
        overlay.proposal_ = plan.proposal;
        if (std::holds_alternative<Proposals::DeleteFile>(operation)) {
            overlay.structure_ = SourceReviewFileDeletion{};
            const auto begin = overlay.source_.Metadata().utf8Bom ? 3U : 0U;
            const auto text = overlay.source_.Text().substr(begin);
            if (!text.empty())
                overlay.changes_.push_back(Change(overlay.source_, begin, text, {}));
        } else {
            if (const auto *rename = std::get_if<Proposals::RenameFile>(&operation))
                overlay.structure_ = rename->destination;
            overlay.changes_.reserve(hunks.size());
            for (std::size_t index = 0; index < hunks.size(); ++index) {
                const auto remainingHunks = hunks.size() - index - 1;
                const auto budget = MaximumReviewRanges - overlay.changes_.size() - remainingHunks;
                AppendHunkReview(overlay.source_, hunks[index], budget, overlay.changes_);
            }
        }
        return ResultType::Success(std::move(overlay));
    }
}  // namespace Horo::Editor
