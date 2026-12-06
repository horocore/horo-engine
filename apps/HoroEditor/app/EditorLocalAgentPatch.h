#pragma once

/** @file EditorLocalAgentPatch.h @brief Read-only review input from one exact approved source turn. */
#include "Horo/Editor/ProposedChangeSet.h"

namespace Horo::Editor {
    /** @brief Immutable evidence retained from a full source attachment to a local turn. */
    struct EditorLocalAgentPatchSource final {
        std::vector<SourceDocumentSnapshot> sources;
        std::string model;
        std::uint64_t turn{};
    };

    /** @brief File operation shown in the chat review summary. */
    enum class EditorPatchFileKind : std::uint8_t {
        Create,
        Edit,
        Delete,
        Rename
    };

    /** @brief Counts describe original and replacement bytes in the proposed ranges. */
    struct EditorPatchFileCard final {
        SourceDocumentId path;
        std::optional<SourceDocumentId> destination;
        EditorPatchFileKind kind{};
        std::size_t hunks{};
        std::uint64_t removedBytes{};
        std::uint64_t addedBytes{};
    };

    /** @brief Projects file operations in canonical review order, retaining paths and change counts only. */
    [[nodiscard]] std::vector<EditorPatchFileCard> DescribeEditorPatchFiles(const Proposals::ChangeSet &proposal);

    /** @brief Observes approved create and rename destinations on an I/O worker.
     * @param cards Paths from an already admitted proposal. @param root Active project root.
     * @param files Host read authority. @param observations Existing exact open-source evidence.
     * @param stop Cooperative cancellation.
     */
    void ObserveEditorPatchDestinations(std::span<const EditorPatchFileCard> cards, const std::filesystem::path &root,
                                        const DurableFileSystem &files, std::vector<Proposals::SourcePathObservation> &observations,
                                        const CancellationToken &stop);

    /** @brief Restricts saved-base observation when restoring structural review checkpoints. */
    enum class EditorPatchSourceScope : std::uint8_t {
        All,
        Renames
    };

    /** @brief Rechecks the saved bases of proposed source operands on an I/O worker.
     * @param cards File cards in canonical proposal order. @param root Active project root.
     * @param files Host read authority. @param plan Matching detached plan, updated with per-file conflicts on mismatches.
     * @param stop Cooperative cancellation. @param scope Source operations to observe.
     * @return Success when observation completed, or the cancellation error.
     */
    [[nodiscard]] Result<void> ObserveEditorPatchSourceBases(std::span<const EditorPatchFileCard> cards, const std::filesystem::path &root,
                                                             const DurableFileSystem &files, Proposals::WorkspaceEditPlan &plan,
                                                             const CancellationToken &stop, EditorPatchSourceScope scope);

    /** @brief Read-only filesystem authority and any exact destinations selected for the current reply. */
    struct EditorPatchReviewFiles final {
        std::span<const SourceDocumentId> destinations;
        const std::filesystem::path &root;
        const DurableFileSystem &files;
        CancellationToken stop;
    };

    /** @brief An admitted source edit and its read-only preview, ready for an explicit workspace review action. */
    struct EditorLocalAgentPatchReview final {
        Proposals::ChangeSet proposal;
        std::shared_ptr<const Proposals::WorkspaceEditPlan> plan;
        std::vector<EditorPatchFileCard> files;
        Proposals::ReviewDecisions decisions;
        std::vector<SourceDocumentId> offeredPaths;
        std::optional<std::size_t> expandedFile;
        std::size_t displayedHunk{};
        std::size_t displayedTextPage{};
        std::size_t displayedFilePage{}; /**< Presentation only; decisions use canonical operation indices. */
    };

    /** @brief Gives the available apply route across all pages of the accepted selection.
     * @return The structural or buffer operation kind, or no route if nothing is accepted or an accepted preview has retired.
     */
    [[nodiscard]] std::optional<EditorPatchFileKind> EditorPatchApplyKind(const EditorLocalAgentPatchReview &review);

    /** @brief Reports whether a complete reply begins with a supported patch format. */
    [[nodiscard]] bool IsEditorLocalPatchReply(std::string_view answer);

    /** @brief Prepares a complete supported reply using the exact offered sources and optional filesystem evidence.
     * @param answer Complete model reply. @param source Exact sources originally offered to the turn.
     * @param project Current project identity. @param generation Current project attachment generation.
     * @param files Optional read-only filesystem authority and bounded destination list. When supplied this runs on the I/O worker.
     * @return Detached review or a typed admission failure. No source is opened, created, or changed.
     */
    [[nodiscard]] Result<EditorLocalAgentPatchReview> PrepareEditorLocalPatchReview(std::string_view answer,
                                                                                    const EditorLocalAgentPatchSource &source,
                                                                                    std::string_view project, std::uint64_t generation,
                                                                                    const EditorPatchReviewFiles *files = nullptr);
}  // namespace Horo::Editor
