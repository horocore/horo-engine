#pragma once

/** @file SequenceDocument.h
 * @brief Immutable sequence documents and transient timeline presentation.
 */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/SequenceTimelineModel.h"
#include "Horo/Foundation/Sha256.h"

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace Horo {
    class DurableFileSystem;
}

namespace Horo::Editor {
    /** @brief Explicit default suffix for versioned cinematic sequence JSON sources. */
    inline constexpr std::string_view SequenceDocumentExtension = ".hsequence";

    /** @brief Workspace-owned immutable source snapshot; no scene/runtime or presentation state. */
    struct SequenceDocument final {
        DocumentIdentity identity;
        Cinematic::SequenceAsset asset;
        Sha256Digest revision; /**< Exact source bytes admitted for this session. */

        /** @brief Opens a bounded validated sequence document at an admitted project path.
         * @param identity Sequence document identity. @param absolutePath Canonical regular source file.
         * @return Immutable document or the original typed source/schema error. */
        [[nodiscard]] static Result<SequenceDocument> Open(const DocumentIdentity &identity, const std::filesystem::path &absolutePath);
        /** @brief Publish at the admitted path if its disk revision is still current.
         * @param root Validated project root. @param path Original source. @param files Host storage. @return Updated revision or
         * conflict/storage failure. */
        [[nodiscard]] Result<Sha256Digest> Save(const std::filesystem::path &root, const std::filesystem::path &path,
                                                DurableFileSystem &files) const;
    };

    /** @brief Immutable sequence history owned by a single workspace tab. */
    class SequenceHistory final {
    public:
        using Snapshot = std::shared_ptr<const SequenceDocument>;
        /** @brief Commit captured samples as one validated gesture.
         * @param source Current lease. @param edits Ordered property operations. @return New lease or typed error. */
        [[nodiscard]] Result<Snapshot> Apply(const Snapshot &source, std::span<const SequenceTimelineState> edits);

        /** @brief One scalar from a successful scene command. */
        struct Sample final {
            Cinematic::SequenceChannelBinding binding;
            float value{};
        };

        /** @brief Record all affected channels atomically at the active playhead.
         * @param source Current document. @param state Armed timeline. @param samples Committed scene values.
         * @return Updated snapshot with one lane per object and channel. */
        [[nodiscard]] Result<Snapshot> Record(const Snapshot &source, const SequenceTimelineState &state, std::span<const Sample> samples);

        /** @brief End a recording gesture without changing its last committed sample. */
        void EndRecording() noexcept {
            recording_ = false;
        }

        /** @brief Load an external revision as the save point and retain the draft as one undo step. */
        [[nodiscard]] Result<Snapshot> Reload(const Snapshot &source, const std::filesystem::path &path);

        /** @brief Traverse a committed gesture. @param current Current lease. @param redo Forward direction.
         * @return Restored lease retaining current disk identity. */
        [[nodiscard]] Snapshot Step(const Snapshot &current, bool redo);

        /** @brief Whether the cursor differs from the durable save point. */
        [[nodiscard]] bool Dirty() const noexcept {
            return cursor_ != saved_;
        }

        /** @brief Mark the current state durable. @param current Saved lease with its fresh revision. */
        void MarkSaved(const Snapshot &current) noexcept {
            EndRecording();
            if (!history_.empty())
                history_[cursor_] = current;
            saved_ = cursor_;
        }

    private:
        [[nodiscard]] Result<Snapshot> Publish(const Snapshot &source, Cinematic::SequenceAssetData data, bool record);
        [[nodiscard]] Result<Snapshot> Commit(const Snapshot &source, Snapshot next, bool record);
        bool recording_{};
        std::vector<Snapshot> history_;
        std::size_t cursor_{};
        std::size_t saved_{};
    };
}  // namespace Horo::Editor
