#pragma once

#include "Horo/Editor/WorldSourceEdit.h"
#include "Horo/Math/SceneMath.h"
#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/viewport/WorldSourceToolCommand.h"

#include <cstddef>
#include <cstdint>
#include <imgui.h>
#include <optional>
#include <span>

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief Transient viewport gesture/popup only; publication and history belong to the composed world owner. */
    class WorldSourceViewportTool final {
    public:
        /** @brief The published world evidence used by the tool during one draw. */
        struct Document {
            WorldDocumentFence fence;
            std::span<const PartitionedWorldSource> sources;
        };

        /** @brief Current immutable world and camera evidence for one synchronous draw. */
        struct View {
            std::optional<Document> document;
            Math::WorldCoordinate64 globalOrigin;
            std::uint64_t viewRevision{};
            const EditorViewportCamera &viewportCamera;
            const std::optional<Error> &worldSourceError;
            bool sceneEditMode{false};
        };

        /** @brief Space reserved for the source toolbar action by the viewport layout. */
        struct ToolbarSlot {
            ImVec2 position;
            float width{};
            float height{};
        };

        /** @brief Borrowed frame inputs; never retained by the gesture or source authority. */
        struct Frame {
            ImDrawList &draw;
            ImVec2 origin;
            ImVec2 size;
            View view;
            ToolbarSlot toolbar;
            Math::ClipDepthRange depth;
            bool eligible{};
        };

        /** @brief Draws the source tools and advances a detached authoring gesture.
         * @param frame Borrowed pointer and world presentation inputs.
         * @param intent Receives any authoring command emitted by this draw.
         * @param context Borrowed GUI services.
         * @return Whether the tools captured viewport input for this frame.
         */
        bool Draw(const Frame &frame, std::optional<WorldSourceToolCommand> &intent, const EditorGuiContext &context);
        /** @brief Cancels previews without mutating the document on detach/focus loss. */
        void Cancel();

    private:
        /** @brief Builds a gesture only after ray/plane admission succeeds. */
        void BeginDrag(const Frame &frame, const PartitionedWorldSource &source, std::size_t handle, const Math::WorldCoordinate64 &global,
                       Math::Vec3 local);
        /** @brief Draws exact source control points and admits a single selected-source gesture. */
        void DrawSourceHandles(const Frame &frame, const PartitionedWorldSource &source);
        /** @brief Updates a detached preview; invalid release never publishes the last valid partial draft. */
        bool UpdateDrag(const Frame &frame, std::optional<WorldSourceToolCommand> &intent);
        /** @brief Uses shared controls to edit only the detached source property draft. */
        void DrawSourceProperties(const EditorGuiContext &context);
        /** @brief Selects a stable source into the detached property draft. */
        void DrawSourceList(const View &view);
        /** @brief Rejects camera, surface or depth changes before reprojecting transient pointer input. */
        [[nodiscard]] bool MatchesProjection(const EditorViewportCamera &camera, ImVec2 origin, ImVec2 extent,
                                             Math::ClipDepthRange depth) const;
        void DrawPopup(const View &view, std::optional<WorldSourceToolCommand> &intent, const EditorGuiContext &context);
        bool DrawHandles(const Frame &frame, std::optional<WorldSourceToolCommand> &intent);
        std::optional<PartitionedWorldSource> draft_;
        std::optional<PartitionedWorldSource> dragOriginal_;
        std::optional<Error> previewError_;
        WorldDocumentFence fence_;

        /** @brief Read-only projection capture; camera/origin authority remains in the host. */
        struct ProjectionCapture {
            EditorViewportCamera camera;
            ImVec2 origin;
            ImVec2 extent;
            Math::ClipDepthRange depth;
        };

        std::optional<ProjectionCapture> projection_;
        Math::WorldCoordinate64 origin_;
        std::uint64_t viewRevision_{};
        std::optional<std::size_t> dragged_;
        Math::WorldCoordinate64 dragStart_;
        Math::Vec3 dragPlanePoint_;
        Math::Vec3 dragIntersection_;
        Math::Vec3 dragNormal_;
    };
}  // namespace Horo::Editor
