#pragma once

#include "Horo/Application/GameplayBuildContracts.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "editor/screens/workspace/docking/BuildDiagnosticNavigation.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.h"

#include <array>
#include <cstdint>
#include <imgui.h>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    struct EditorGuiContext;
    struct GlobalDockPaneMetrics;
    struct GlobalDockPaneRegions;

    /** @brief User actions produced while rendering a build output frame. */
    struct BuildOutputInteraction {
        BuildOutputNavigation navigation;
        std::optional<Application::GameplayBuildSessionId> cancelBuild;
    };

    /** @brief Stateful Build Output tab hosted by the global bottom dock. */
    class GlobalDockBuildOutputPane : public LocalizedGui {
    public:
        /** @brief Catalog scope for this embedded dock surface. */
        static constexpr GuiLocalizationScope kTextScope{"workspace.global_dock.build_output"};

        /** @brief Creates a pane with its required localization scope. */
        GlobalDockBuildOutputPane() : LocalizedGui(kTextScope) {}

        /** @brief Coarse status filter applied to typed build-output records. */
        enum class StatusFilter : std::uint8_t {
            All,
            Ok,
            Failed,
            Cached,
            Errors,
            Warning,
        };

        /** @brief Theme-independent semantic color role for a projected build status. */
        enum class BuildStatusColorRole : std::uint8_t {
            Positive,
            Error,
            Muted,
            Warning,
            Accent,
            Default,
            Count
        };

        /** @brief Stable presentation metadata derived from a typed build-output record. */
        struct BuildStatusPresentation {
            BuildStatusColorRole colorRole;
            std::string_view technicalText;
            std::string_view localizationKey;

            [[nodiscard]] friend constexpr bool operator==(const BuildStatusPresentation &, const BuildStatusPresentation &) = default;
        };

        /** @brief Binds the shared typed build-output query source. */
        void Attach(const IBuildOutputQuery *buildOutputQuery);

        /** @brief Releases the shared query source and transient state. */
        void Detach() noexcept;

        /** @brief Draws the Build Output toolbar and per-asset cook result stream.
         * @param contentOrigin Top-left screen position of the pane.
         * @param contentWidth Available width of the pane.
         * @param context Borrowed GUI services for the current frame.
         * @param activeBuild Borrowed snapshot of the active build, if any.
         * @return Navigation or cancellation requested during the frame. */
        [[nodiscard]] BuildOutputInteraction Draw(const ImVec2 &contentOrigin, float contentWidth, const EditorGuiContext &context,
                                                  const std::optional<Application::GameplayBuildSnapshot> &activeBuild);

        /** @brief Projects immutable record indices through the active status and text filters. */
        [[nodiscard]] static std::vector<std::size_t> ProjectRecords(std::span<const BuildOutputRecord> records, StatusFilter statusFilter,
                                                                     std::string_view search);

        /**
         * @brief Projects a typed build-output record into theme-independent status metadata.
         * @param record Build-output record to classify.
         * @return Exact semantic color role, technical text, and localization key for the record.
         */
        [[nodiscard]] static BuildStatusPresentation ProjectStatusPresentation(const BuildOutputRecord &record) noexcept;

    private:
        struct ToolbarStatusChipLayout {
            float x;
            float controlY;
            float scale;
            float gap;
            const EditorGuiContext *context;
            GlobalDockToolbarChipProps allProps;
            GlobalDockToolbarChipProps errorProps;
            GlobalDockToolbarChipProps warningProps;
            float allWidth;
            float errorWidth;
            float warningWidth;
            float fixedWidth;
        };

        [[nodiscard]] bool RefreshSnapshot();
        void RebuildFilter();
        [[nodiscard]] static bool PassesStatusFilter(const BuildOutputRecord &record, StatusFilter filter) noexcept;
        void DrawToolbar(const GlobalDockPaneRegions &regions, const GlobalDockPaneMetrics &metrics, const EditorGuiContext &context,
                         std::size_t errorCount, std::size_t warningCount);
        [[nodiscard]] float DrawToolbarStatus(const GlobalDockPaneRegions &regions, const GlobalDockPaneMetrics &metrics,
                                              const EditorGuiContext &context, std::size_t errorCount, std::size_t warningCount,
                                              float controlY);
        [[nodiscard]] ToolbarStatusChipLayout ResolveToolbarStatusChipLayout(const EditorGuiContext &context, std::size_t errorCount,
                                                                             std::size_t warningCount, float scale, float gap) const;
        float DrawToolbarStatusChips(const ToolbarStatusChipLayout &layout);
        void DrawToolbarTargets(const GlobalDockPaneMetrics &metrics, const EditorGuiContext &context, float x, float controlY);
        void DrawTableHeader(const GlobalDockPaneRegions &regions, const GlobalDockPaneMetrics &metrics, const EditorGuiContext &context,
                             float scale) const;
        [[nodiscard]] BuildOutputNavigation DrawTableRows(const GlobalDockPaneRegions &regions, const GlobalDockPaneMetrics &metrics,
                                                          const EditorGuiContext &context, bool snapshotChanged);
        void DrawTableRow(const BuildOutputRecord &record, std::size_t visibleIndex, const GlobalDockPaneRegions &regions,
                          const GlobalDockPaneMetrics &metrics, const EditorGuiContext &context, BuildOutputNavigation &navigation,
                          ImDrawList &drawList) const;
        [[nodiscard]] bool DrawActiveBuild(const Application::GameplayBuildSnapshot &snapshot, const GlobalDockPaneRegions &regions,
                                           const GlobalDockPaneMetrics &metrics, const EditorGuiContext &context, float height) const;

        const IBuildOutputQuery *m_buildOutputQuery{nullptr};
        BuildOutputSnapshot m_snapshot;
        std::uint64_t m_revision{};
        std::array<char, 160> m_search{};
        std::vector<std::size_t> m_filteredIndices;
        bool m_filterDirty{true};
        bool m_initialFollowTail{true};
        int m_targetSelection{};
        int m_configurationSelection{};

        StatusFilter m_statusFilter{StatusFilter::All};
    };
}  // namespace Horo::Editor
