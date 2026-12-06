#include "EditorLocalAgentPatch.h"

#include "Horo/Editor/SourceDocumentService.h"
#include "Horo/Foundation/Platform.h"

#include <algorithm>
#include <format>

namespace Horo::Editor {
    namespace {
        using ReviewResult = Result<EditorLocalAgentPatchReview>;

        struct PatchReply final {
            std::string_view body;
            bool unified{};
        };

        /** @brief Reads one fenced patch, keeping the last diff-record delimiter before the fence. */
        PatchReply ReadFence(std::string_view answer) {
            const auto line = answer.find('\n');
            if (line == std::string_view::npos)
                return {};
            auto language = answer.substr(0, line);
            if (language.ends_with('\r'))
                language.remove_suffix(1);
            if (language != "diff" && language != "json")
                return {};
            answer = answer.substr(line + 1);
            const auto closing = answer.find_last_not_of(" \t\r\n");
            if (closing == std::string_view::npos || !answer.substr(0, closing + 1).ends_with("\n```"))
                return {};
            return {answer.substr(0, closing - 2), language == "diff"};
        }

        /** @brief Recognizes a complete standalone patch or one fenced patch. */
        PatchReply Extract(std::string_view answer) {
            const auto start = answer.find_first_not_of(" \t\r\n");
            if (start == std::string_view::npos)
                return {};
            answer.remove_prefix(start);
            if (answer.starts_with('{'))
                return {answer, false};
            if (answer.starts_with("diff --git ") || answer.starts_with("--- "))
                return {answer, true};
            return answer.starts_with("```") ? ReadFence(answer.substr(3)) : PatchReply{};
        }

        /** @brief Collects the exact model ranges, without rendering or retaining their text. */
        EditorPatchFileCard DescribeFile(const Proposals::FileOperation &operation) {
            using namespace Proposals;
            return std::visit([](const auto &file) -> EditorPatchFileCard {
                using File = std::decay_t<decltype(file)>;
                if constexpr (std::is_same_v<File, CreateFile>) {
                    return {file.path, {}, EditorPatchFileKind::Create, 0, 0, file.text.size()};
                } else if constexpr (std::is_same_v<File, DeleteFile>) {
                    return {file.base.path, {}, EditorPatchFileKind::Delete, 0, file.base.bytes, 0};
                } else {
                    EditorPatchFileCard card{file.base.path, {}, EditorPatchFileKind::Edit, file.hunks.size()};
                    if constexpr (std::is_same_v<File, RenameFile>) {
                        card.kind = EditorPatchFileKind::Rename;
                        card.destination = file.destination;
                    }
                    for (const auto &hunk : file.hunks) {
                        card.removedBytes += hunk.before.size();
                        card.addedBytes += hunk.after.size();
                    }
                    return card;
                }
            }, operation);
        }

        /** @brief Finds the distinct destination operand of a structural operation. */
        const SourceDocumentId *DestinationPath(const EditorPatchFileCard &card) {
            if (card.kind == EditorPatchFileKind::Create)
                return &card.path;
            return card.destination ? &*card.destination : nullptr;
        }

        /** @brief Validates every selected operand before observing any destination. */
        Result<void> ObserveSelectedPatchDestinations(const std::span<const EditorPatchFileCard> cards,
                                                      const EditorPatchDestinations *destinations,
                                                      std::vector<Proposals::SourcePathObservation> &observations) {
            const auto paths = destinations ? destinations->paths : std::span<const SourceDocumentId>{};
            const bool allOperandsSelected = std::ranges::all_of(cards, [paths](const auto &card) {
                const auto *path = DestinationPath(card);
                return !path || std::ranges::find(paths, *path) != paths.end();
            });
            const bool allSelectionsMatch = std::ranges::all_of(paths, [cards](const auto &selected) {
                return std::ranges::any_of(cards, [&selected](const auto &card) {
                    const auto *path = DestinationPath(card);
                    return path && *path == selected;
                });
            });
            if (!allOperandsSelected || !allSelectionsMatch)
                return Result<void>::Failure(MakeError(Proposals::Errors::PolicyDenied));
            if (!destinations)
                return Result<void>::Success();
            for (const auto &path : paths) {
                if (destinations->stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(SourceDocumentErrors::Cancelled));
                if (std::ranges::find(observations, path, &Proposals::SourcePathObservation::path) == observations.end())
                    observations.push_back(
                        {path, Proposals::ObserveSourceDestination(path, destinations->root, destinations->files, destinations->stop)});
            }
            if (destinations->stop.IsCancellationRequested())
                return Result<void>::Failure(MakeError(SourceDocumentErrors::Cancelled));
            return Result<void>::Success();
        }

        /** @brief Rejects a rename preview whose original path no longer matches its saved source lease. */
        Result<void> CheckRenameSources(const std::span<const EditorPatchFileCard> cards, const EditorPatchDestinations &destinations,
                                        Proposals::WorkspaceEditPlan &plan) {
            using enum Proposals::PlanConflictReason;
            for (std::size_t index = 0; index < cards.size(); ++index) {
                auto &entry = plan.entries[index];
                const auto *preview = std::get_if<Proposals::FilePreview>(&entry);
                if (cards[index].kind != EditorPatchFileKind::Rename || !preview)
                    continue;
                const std::span source{&preview->before, 1};
                const auto disk = SourceBatchDiskEvidence::Capture(destinations.root, source, destinations.files, destinations.stop);
                if (disk.HasValue())
                    continue;
                const auto &error = disk.ErrorValue();
                const auto matches = [&error](const ErrorCodeDescriptor &descriptor) {
                    return ErrorChainContains(error, descriptor.domain, descriptor.code);
                };
                if (matches(SourceDocumentErrors::Cancelled))
                    return Result<void>::Failure(error);
                auto reason = SourceUnavailable;
                if (matches(SourceDocumentErrors::SaveConflict) || matches(SourceDocumentErrors::DiskChanged))
                    reason = SourceChangedOnDisk;
                else if (matches(SourceDocumentErrors::Removed))
                    reason = SourceMissing;
                else if (matches(SourceDocumentErrors::Stale))
                    reason = SourceStale;
                entry = Proposals::PlanConflict{cards[index].path, reason};
            }
            if (destinations.stop.IsCancellationRequested())
                return Result<void>::Failure(MakeError(SourceDocumentErrors::Cancelled));
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc DescribeEditorPatchFiles */
    std::vector<EditorPatchFileCard> DescribeEditorPatchFiles(const Proposals::ChangeSet &proposal) {
        std::vector<EditorPatchFileCard> cards;
        cards.reserve(proposal.Files().size());
        for (const auto &operation : proposal.Files())
            cards.push_back(DescribeFile(operation));
        return cards;
    }

    /** @copydoc EditorPatchApplyKind */
    std::optional<EditorPatchFileKind> EditorPatchApplyKind(const EditorLocalAgentPatchReview &review) {
        using enum EditorPatchFileKind;
        std::optional<EditorPatchFileKind> selected;
        for (std::size_t index = 0; index < review.files.size(); ++index) {
            if (!review.decisions.HasAcceptedChanges(index))
                continue;
            const auto kind = review.files[index].kind;
            const auto *preview = std::get_if<Proposals::FilePreview>(&review.plan->entries[index]);
            if (!preview || (kind != Create && !preview->before.IsCurrent()))
                return std::nullopt;
            if (!selected || *selected == Edit || kind == Delete || kind == Rename)
                selected = kind;
        }
        return selected;
    }

    /** @copydoc ObserveEditorPatchDestinations */
    void ObserveEditorPatchDestinations(const std::span<const EditorPatchFileCard> cards, const std::filesystem::path &root,
                                        const DurableFileSystem &files, std::vector<Proposals::SourcePathObservation> &observations,
                                        const CancellationToken &stop) {
        for (const auto &card : cards) {
            const auto *path = DestinationPath(card);
            if (!path || std::ranges::any_of(observations, [path](const auto &entry) {
                return entry.path == *path;
            }))
                continue;
            observations.push_back({*path, Proposals::ObserveSourceDestination(*path, root, files, stop)});
        }
    }

    /** @copydoc IsEditorLocalPatchReply */
    bool IsEditorLocalPatchReply(const std::string_view answer) {
        return !Extract(answer).body.empty();
    }

    /** @copydoc PrepareEditorLocalPatchReview */
    Result<EditorLocalAgentPatchReview> PrepareEditorLocalPatchReview(const std::string_view answer,
                                                                      const EditorLocalAgentPatchSource &offered,
                                                                      const std::string_view project, const std::uint64_t generation,
                                                                      const EditorPatchDestinations *destinations) {
        using namespace Proposals;
        if (offered.sources.empty())
            return ReviewResult::Failure(MakeError(Errors::StaleBase));
        const auto reply = Extract(answer);
        if (reply.body.empty())
            return ReviewResult::Failure(MakeError(Errors::Malformed));
        std::vector<PathRule> rules;
        std::vector<SourcePathObservation> observations;
        std::vector<SourceDocumentId> offeredPaths;
        for (const auto &source : offered.sources) {
            const auto path = source.Identity().key.source;
            rules.push_back({path, false});
            observations.push_back({path, source});
            offeredPaths.push_back(path);
        }
        if (destinations) {
            if (destinations->paths.empty() || destinations->paths.size() > Limits{}.maximumFiles)
                return ReviewResult::Failure(MakeError(Errors::PolicyDenied));
            for (const auto &path : destinations->paths) {
                if (std::ranges::find(offeredPaths, path) == offeredPaths.end()) {
                    rules.push_back({path, false});
                    offeredPaths.push_back(path);
                }
            }
        }
        auto policy = ProjectPolicy::Capture(std::string{project}, generation, std::move(rules));
        if (policy.HasError())
            return ReviewResult::Failure(policy.ErrorValue());
        const auto model = FormatSha256(ComputeSha256(std::as_bytes(std::span{offered.model})));
        ProposalIdentity identity{std::format("local.{}.{}", generation, offered.turn), offered.turn, {"ollama", model, "source-review"}};
        const auto sources = std::span{offered.sources};
        auto proposal = reply.unified ? DecodeUnifiedPatch(reply.body, policy.Value(), std::move(identity), sources)
                                      : DecodeStructuredPatch(reply.body, policy.Value(), std::move(identity), sources);
        if (proposal.HasError())
            return ReviewResult::Failure(proposal.ErrorValue());
        auto cards = DescribeEditorPatchFiles(proposal.Value());
        if (const auto observed = ObserveSelectedPatchDestinations(cards, destinations, observations); observed.HasError())
            return ReviewResult::Failure(observed.ErrorValue());
        auto planned = PlanWorkspaceEdits(proposal.Value(), policy.Value(), observations);
        if (planned.HasError())
            return ReviewResult::Failure(planned.ErrorValue());
        auto plan = std::move(planned).Value();
        if (destinations) {
            const auto checked = CheckRenameSources(cards, *destinations, plan);
            if (checked.HasError())
                return ReviewResult::Failure(checked.ErrorValue());
        }
        ReviewDecisions decisions{proposal.Value()};
        return ReviewResult::Success({std::move(proposal).Value(),
                                      std::make_shared<const WorkspaceEditPlan>(std::move(plan)),
                                      std::move(cards),
                                      std::move(decisions),
                                      std::move(offeredPaths),
                                      {},
                                      0});
    }
}  // namespace Horo::Editor
