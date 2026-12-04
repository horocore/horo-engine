#pragma once

/**
 * @file SceneConflictCompareModal.h
 * @brief Read-only modal presentation for an external canonical-scene conflict.
 */

#include "Horo/Foundation/JobSystem.h"
#include "SceneConflictCompareModalFactory.h"

#include <memory>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Presents a typed, read-only comparison of document and disk scene state. */
    class SceneConflictCompareModal final : public EditorModal {
    public:
        /** @brief Catalog scope shared by this surface and its view helpers. */
        static constexpr GuiLocalizationScope kTextScope{"workspace.scene_compare"};

        static constexpr std::uint64_t kModalId = 0x53434E434D504152ULL;

        /**
         * @brief Creates a comparison modal before admitting its background load.
         * @param context Borrowed presentation context that outlives the modal.
         * @param jobs Borrowed job system that outlives the modal.
         * @param displayPath UTF-8 scene path for display.
         * @param load Owned comparison loader, invoked once on a worker.
         */
        SceneConflictCompareModal(const EditorGuiContext &context, JobSystem &jobs, std::string displayPath,
                                  SceneConflictComparisonLoader load);
        /** @brief Cancels and joins accepted comparison work before releasing modal state. */
        ~SceneConflictCompareModal() override;

        [[nodiscard]] ModalId Id() const override;
        [[nodiscard]] ModalPresentation Presentation() const override;
        [[nodiscard]] ModalClosePolicy ClosePolicy() const override;
        [[nodiscard]] Result<void> OnOpen(EditorModalContext &context) override;
        void OnUpdate(float dt) override;
        [[nodiscard]] ModalFrameResult Draw() override;
        [[nodiscard]] CloseDecision CanClose(ModalCloseReason reason) override;

    private:
        const EditorGuiContext &context_;
        JobSystem &jobs_;
        std::string displayPath_;
        SceneConflictComparisonLoader load_;
        std::optional<JobHandle> job_;
        std::shared_ptr<SceneConflictComparisonProjection> pendingComparison_; /**< Read only after the job publishes its terminal state. */
        std::optional<SceneConflictComparisonProjection> comparison_;
        std::optional<Error> error_;
    };
}  // namespace Horo::Editor
