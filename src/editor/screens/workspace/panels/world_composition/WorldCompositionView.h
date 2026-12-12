#pragma once

/** @file WorldCompositionView.h
 * @brief World Composition frame data, drawing state, and revision-fenced requests.
 */

#include "Horo/Editor/EditorUiTable.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Foundation/OperationId.h"
#include "editor/document/WorldLayerIntent.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Horo::Editor {
    struct EditorGuiContext;
    struct WorldLayerOutlinerFrame;

    /** @brief The world publication and status borrowed for one draw. */
    struct WorldCompositionFrame final {
        const WorldLayerOutlinerFrame *document{};
        const WorldBrowserQuery &browserQuery;
        const WorldBrowserSnapshot *browser{}; /**< Rows queried from the displayed publication. */
        std::string_view documentSource;
        const Error *documentError{};
        bool layerFailed{};
        std::string_view streamingIndexPath;
        const Error *streamingMountError{};
        bool streamingPreparing{};
        bool bakeAvailable{};
        std::optional<OperationId> bakeOperation;
        bool bakeCurrent{};
    };

    /** @brief Admits a source or replaces the exact publication displayed when requested. */
    struct WorldCompositionOpenSource final {
        std::string path;
        std::optional<WorldDocumentFence> expected;
    };

    /** @brief Closes the displayed source publication. */
    struct WorldCompositionCloseSource final {
        WorldDocumentFence expected;
    };

    /** @brief Filters the source rows for the displayed publication. */
    struct WorldCompositionBrowse final {
        WorldBrowserQuery query;
        WorldDocumentFence expected;
    };

    /** @brief Mounts a cooked index for the displayed source publication. */
    struct WorldCompositionMountPreview final {
        std::string path;
        WorldDocumentFence expected;
    };

    /** @brief Unmounts the preview for the displayed publication. */
    struct WorldCompositionUnmountPreview final {
        WorldDocumentFence expected;
    };

    /** @brief Requests offline bake or validation of the displayed publication. */
    struct WorldCompositionBake final {
        enum class Mode : std::uint8_t {
            Bake,
            Validate
        };

        Mode mode;
        WorldDocumentFence expected;
    };

    /** @brief Cancels the operation displayed for the source publication. */
    struct WorldCompositionCancelBake final {
        OperationId operation;
        WorldDocumentFence expected;
    };

    /** @brief At most one request produced by a World Composition draw. */
    using WorldCompositionRequest = std::variant<std::monostate, WorldCompositionOpenSource, WorldCompositionCloseSource,
                                                 WorldCompositionBrowse, WorldCompositionMountPreview, WorldCompositionUnmountPreview,
                                                 WorldCompositionBake, WorldCompositionCancelBake, WorldLayerIntent>;

    /** @brief Owns the panel's path drafts, layer lease and render caches. */
    class WorldCompositionView final {
    public:
        /** @brief Catalog scope shared by the persistent tab and its drawing. */
        static constexpr GuiLocalizationScope kTextScope{"workspace"};

        /** @brief Releases the retained layer lease and disposable row and path data. */
        void Detach();

        /** @brief Draws the World Composition activity icon.
         * @param drawList Activity bar draw list.
         * @param position Icon origin.
         * @param size Icon bounds.
         * @param color Resolved activity state color.
         */
        static void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color);

        /** @brief Draws the current publication and captures one user request.
         * @param frame Borrowed publication; the cache may retain its layer lease.
         * @param documentActionsBlocked True when a workspace action already occupies this frame's command.
         * @param context Theme and localization services for the current draw.
         * @return An owned request carrying the evidence displayed when generated, or an empty result.
         */
        [[nodiscard]] WorldCompositionRequest Draw(const WorldCompositionFrame &frame, bool documentActionsBlocked,
                                                   const EditorGuiContext &context);

    private:
        /** @brief Draws source admission and error state; returns whether a source is available. */
        [[nodiscard]] bool DrawAdmission(const WorldCompositionFrame &frame, WorldCompositionRequest &request, bool blocked,
                                         const EditorGuiContext &context);
        /** @brief Draws close and filters for the displayed source. */
        void DrawFilters(const WorldCompositionFrame &frame, WorldCompositionRequest &request, bool blocked,
                         const EditorGuiContext &context);
        /** @brief Draws cooked index mount and unmount controls and their status. */
        void DrawStreamingMount(const WorldCompositionFrame &frame, WorldCompositionRequest &request, bool blocked,
                                const EditorGuiContext &context);
        /** @brief Draws the active operation and offers exact revision and operation-fenced requests. */
        static void DrawBakeControls(const WorldCompositionFrame &frame, WorldCompositionRequest &request, bool blocked,
                                     const EditorGuiContext &context);
        /** @brief Draws the canonical layer outliner and cached source rows. */
        void DrawTables(const WorldCompositionFrame &frame, WorldCompositionRequest &request, bool blocked,
                        const EditorGuiContext &context);
        /** @brief Rebuilds bounded rows and column headings after the source, filter, or locale changes. */
        void RefreshRows(const WorldCompositionFrame &frame, const EditorGuiContext &context);

        std::string indexPath_;
        std::string path_;
        std::shared_ptr<const std::vector<WorldStreaming::WorldLayerDescriptor>> sourceLayers_;
        WorldBrowserQuery query_;
        WorldBrowserQuery draft_;
        std::vector<const char *> layerLabels_;
        std::array<Ui::TableColumn, 5> layerColumns_;
        std::array<Ui::TableColumn, 5> cellColumns_;
        ImVec4 textColor_{};
        std::string localeLabel_;
        std::vector<Ui::TableRow> layers_;
        std::vector<Ui::TableRow> cells_;
    };
}  // namespace Horo::Editor
