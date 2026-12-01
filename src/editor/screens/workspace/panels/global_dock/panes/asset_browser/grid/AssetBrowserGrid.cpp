#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserGrid.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/ErrorCode.h"
#include "editor/screens/workspace/ai/AiAssetPresentation.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserLabels.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPaneLayout.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserToolbar.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserActions.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <ranges>
#include <string>

namespace Horo::Editor {
    namespace {
        constexpr float CardRadius = 6.0F;

        [[nodiscard]] float HeaderFontSize() {
            return Theme::TextPx::Label();
        }

        [[nodiscard]] float CardFontSize() {
            return Theme::TextPx::Label();
        }

        constexpr float PreviewRowHeight = 20.0F;

        [[nodiscard]] ImFont *ResolveFont(ImFont *preferred) {
            return preferred != nullptr ? preferred : ImGui::GetFont();
        }

        [[nodiscard]] std::optional<AssetSceneDragPayload> AssetReferenceFromPayload(const ImGuiPayload *payload) {
            if (payload == nullptr || !payload->IsDataType(AssetSceneDragPayloadType) || payload->Data == nullptr ||
                payload->DataSize != sizeof(AssetSceneDragPayload)) {
                return std::nullopt;
            }
            AssetSceneDragPayload reference;
            std::memcpy(&reference, payload->Data, sizeof(reference));
            if (reference.absolutePath.back() != '\0')
                return std::nullopt;
            return reference;
        }

        [[nodiscard]] std::optional<std::string> AbsoluteAssetPathFromPayload(const ImGuiPayload *payload) {
            const std::optional<AssetSceneDragPayload> reference = AssetReferenceFromPayload(payload);
            if (!reference.has_value())
                return std::nullopt;
            const std::filesystem::path path{reference->absolutePath.data()};
            if (!path.is_absolute())
                return std::nullopt;
            return path.lexically_normal().string();
        }

        void HandleDirectoryDragDropTarget(const ContentBrowserEntry &entry, const ImVec2 &cardMin, const float cardWidth,
                                           const float cardHeight, ImDrawList *drawList, const AssetBrowserCommandSink &emit) {
            if (entry.kind != ContentBrowserEntryKind::Directory || !ImGui::BeginDragDropTarget()) {
                return;
            }
            const ImGuiPayload *acceptedPayload =
                ImGui::AcceptDragDropPayload(AssetSceneDragPayloadType,
                                             ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
            if (const std::optional<std::string> source = AbsoluteAssetPathFromPayload(acceptedPayload); source.has_value()) {
                const bool copy = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper;
                const bool validTarget = copy || std::filesystem::path{*source}.parent_path() != std::filesystem::path{entry.absolutePath};
                drawList->AddRect(cardMin, {cardMin.x + cardWidth, cardMin.y + cardHeight},
                                  Theme::U32(validTarget ? Theme::Accent() : Theme::Err()), CardRadius, 0, 2.0F);
                if (validTarget && acceptedPayload->IsDelivery()) {
                    emit(AssetBrowserInteractionSession::Transfer(*source, entry.absolutePath,
                                                                  copy ? ContentBrowserTransferMode::Copy
                                                                       : ContentBrowserTransferMode::Move));
                }
            }
            ImGui::EndDragDropTarget();
        }

        void HandleAssetDragDropSource(const ContentBrowserEntry &entry, const ILocalizationService &localization,
                                       const AssetSceneDropFence &fence) {
            if (entry.kind != ContentBrowserEntryKind::Asset || !ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                return;
            }
            AssetSceneDragPayload payload = MakeAssetSceneDragPayload(entry.assetId, entry.assetType, entry.absolutePath, entry.registered);
            payload.fence = fence;
            ImGui::SetDragDropPayload(AssetSceneDragPayloadType, &payload, sizeof(payload), ImGuiCond_Once);
            ImGui::TextUnformatted(entry.displayName.c_str());
            const bool copy = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeySuper;
            ImGui::TextColored(Theme::Dim(), "%s", AssetBrowserText.Text(localization, copy ? "action.copy" : "action.move_here").c_str());
            ImGui::EndDragDropSource();
        }

        void DrawAssetLocationRail(const ImVec2 minimum, const float height, const ContentBrowserDirectory &directory,
                                   const AssetBrowserCommandSink &emit, const EditorGuiContext &context) {
            using enum Ui::UiIcon;
            ImDrawList *drawList = ImGui::GetWindowDrawList();
            const float width = AssetBrowserLayout::LocationRailWidth;
            drawList->AddRectFilled(minimum, {minimum.x + width, minimum.y + height}, Theme::U32(Theme::Bg1()));
            drawList->AddLine({minimum.x + width - 1.0F, minimum.y}, {minimum.x + width - 1.0F, minimum.y + height},
                              Theme::U32(Theme::Border()));
            for (std::size_t index = 0; index < directory.roots.size(); ++index) {
                const auto &root = directory.roots[index];
                const ImVec2 position{minimum.x, minimum.y + 6.0F + static_cast<float>(index) * 32.0F};
                ImGui::SetCursorScreenPos(position);
                ImGui::PushID(static_cast<int>(root.kind));
                if (ImGui::InvisibleButton("##location", {width - 1.0F, 30.0F}))
                    emit(AssetBrowserInteractionSession::Navigate(root.absolutePath));
                const bool hovered = ImGui::IsItemHovered();
                const bool active = root.absolutePath == directory.absoluteRootPath;
                if (active || hovered) {
                    ImVec4 fill = active ? Theme::Accent() : Theme::Text();
                    fill.w = active ? 0.055F : 0.025F;
                    drawList->AddRectFilled(position, {position.x + width - 1.0F, position.y + 30.0F}, Theme::U32(fill));
                }
                if (active)
                    drawList->AddRectFilled({position.x, position.y + 3.0F}, {position.x + 2.0F, position.y + 27.0F},
                                            Theme::U32(Theme::Accent()), 0.0F);
                constexpr float iconSize = 20.0F;
                const ImVec2 iconPosition{position.x + (width - iconSize) * 0.5F, position.y + (30.0F - iconSize) * 0.5F};
                const ImU32 iconColor = Theme::U32(active || hovered ? Theme::Text() : Theme::Dim());
                Ui::DrawEditorIcon(drawList, root.kind == ContentBrowserRootKind::Assets ? Folder : Storage, iconPosition,
                                   {iconSize, iconSize}, iconColor, context.theme.fonts.icon);
                if (hovered) {
                    const std::string &tooltip = AssetBrowserText.Text(context.localization, AssetBrowserRootLabel(root.kind));
                    Ui::ShowTooltip(tooltip.c_str(), &context.theme.fonts);
                }
                ImGui::PopID();
            }
        }

        [[nodiscard]] std::string EntrySecondaryText(const ContentBrowserEntry &entry, const ILocalizationService &localization,
                                                     const ErrorCodeDescriptor &migration,
                                                     const ContentBrowserRootKind rootKind = ContentBrowserRootKind::Assets) {
            if (entry.kind == ContentBrowserEntryKind::Directory) {
                const std::string &unit = AssetBrowserText.Text(localization, entry.containedItemCount == 1 ? "count.item" : "count.items");
                return std::format("{} {}", entry.containedItemCount, unit);
            }
            if (rootKind == ContentBrowserRootKind::NativeSources)
                return AssetBrowserText.Text(localization, "asset.native_source");
            if (entry.previewError) {
                const bool needsMigration = entry.previewError->domain.Value() == migration.domain.Value() &&
                                            entry.previewError->code.Value() == migration.code.Value();
                return AssetBrowserText.Text(localization, needsMigration ? "prefab.migration_required" : "preview.unavailable");
            }
            if (entry.previewState == ContentBrowserPreviewState::Queued)
                return AssetBrowserText.Text(localization, "preview.queued");
            if (!entry.registered)
                return AssetBrowserText.Text(localization, "asset.unregistered");
            if (entry.IsPrefab())
                return AssetBrowserText.Text(localization, "prefab.type");
            return entry.assetType;
        }

        /** @brief Presents preserved thumbnail/source diagnostics without changing asset or document authority. */
        void ShowPreviewDiagnostic(const ContentBrowserEntry &entry, const EditorGuiContext &context,
                                   const ErrorCodeDescriptor &migration) {
            if (!entry.previewError)
                return;
            const auto diagnostic = std::format("{}\n{}\n{}", EntrySecondaryText(entry, context.localization, migration),
                                                entry.previewError->code.Value(), entry.previewError->message);
            Ui::ShowTooltip(diagnostic.c_str(), &context.theme.fonts);
        }

        [[nodiscard]] const char *EmptyGridMessageKey(const ContentBrowserDirectory &directory) noexcept {
            if (directory.loadState == ContentBrowserLoadState::Loading)
                return "loading";
            if (directory.loadState == ContentBrowserLoadState::Error)
                return "unavailable";
            return directory.entries.empty() ? "empty" : "no_results";
        }

        void DrawEmptyAssetGrid(const ImVec2 gridOrigin, const float gridWidth, const float gridY, const ContentBrowserDirectory &directory,
                                const ILocalizationService &localization, ImFont *font, ImDrawList &drawList) {
            const ImVec4 color = directory.loadState == ContentBrowserLoadState::Error ? Theme::Err() : Theme::Dim();
            drawList.AddText(font, HeaderFontSize(), {gridOrigin.x, gridY}, Theme::U32(color),
                             localization.Get("editor", EmptyGridMessageKey(directory)).c_str());
            ImGui::SetCursorScreenPos({gridOrigin.x, gridY + PreviewRowHeight});
            ImGui::Dummy({gridWidth, 1.0F});
        }

        struct AssetEntryGridContext {
            ImVec2 origin;
            float width;
            float y;
            const std::vector<std::size_t> &visibleEntries;
            const ContentBrowserDirectory &directory;
            const AssetBrowserView &viewModel;
            const AssetBrowserCommandSink &emit;
            const EditorGuiContext &gui;
            AssetBrowserInteractionSession &interactionSession;
            AssetBrowserCardRenderer &cardRenderer;
            ImDrawList &drawList;
            ImFont *font;
        };

        struct AssetEntryGridMetrics {
            std::size_t columns;
            float cardWidth;
            float cardHeight;
            float previewWidth;
            float previewHeight;
            float gap;
        };

        [[nodiscard]] AssetEntryGridMetrics ResolveAssetEntryGridMetrics(const float width, const bool listView) noexcept {
            const AssetBrowserGridMetrics grid = ComputeAssetBrowserGridMetrics(width);
            if (listView) {
                return {.columns = 1U,
                        .cardWidth = std::min(720.0F, std::max(260.0F, width)),
                        .cardHeight = 48.0F,
                        .previewWidth = 54.0F,
                        .previewHeight = 47.0F,
                        .gap = 5.0F};
            }
            return {.columns = grid.columns,
                    .cardWidth = grid.cardWidth,
                    .cardHeight = AssetBrowserLayout::CardHeight,
                    .previewWidth = grid.cardWidth,
                    .previewHeight = AssetBrowserLayout::CardPreviewHeight,
                    .gap = AssetBrowserLayout::GridGap};
        }

        void DrawAssetEntry(const AssetEntryGridContext &context, const AssetEntryGridMetrics &metrics, const bool listView,
                            const std::size_t index) {
            const ContentBrowserEntry &entry = context.directory.entries[context.visibleEntries[index]];
            const std::size_t row = index / metrics.columns;
            const std::size_t column = index % metrics.columns;
            const ImVec2 interactionMin{context.origin.x + static_cast<float>(column) * (metrics.cardWidth + metrics.gap),
                                        context.y + static_cast<float>(row) * (metrics.cardHeight + metrics.gap)};
            ImGui::PushID(static_cast<int>(index));
            ImGui::SetCursorScreenPos(interactionMin);
            if (ImGui::InvisibleButton("##AssetCard", {metrics.cardWidth, metrics.cardHeight}))
                context.interactionSession.State().browse.Select(entry.absolutePath);
            if (context.interactionSession.State().browse.ConsumeReveal(entry.absolutePath))
                ImGui::SetScrollHereY(0.5F);
            const bool hovered = ImGui::IsItemHovered();
            const bool cut = context.viewModel.clipboard.mode == ContentBrowserClipboardMode::Move &&
                             context.viewModel.clipboard.absoluteSourcePath == entry.absolutePath;
            const std::optional<std::string> draggedAssetPath = AbsoluteAssetPathFromPayload(ImGui::GetDragDropPayload());
            const bool dragging = draggedAssetPath.has_value() && *draggedAssetPath == entry.absolutePath;
            const auto *presentation = entry.kind != ContentBrowserEntryKind::Directory && entry.registeredType
                                           ? FindAiAssetPresentation(entry.registeredType->Value())
                                           : nullptr;
            context.cardRenderer.Draw({.drawList = &context.drawList,
                                       .font = context.font,
                                       .iconFont = context.gui.theme.fonts.icon,
                                       .fontSize = CardFontSize(),
                                       .cardMin = {interactionMin.x, interactionMin.y - (hovered ? 1.0F : 0.0F)},
                                       .cardWidth = metrics.cardWidth,
                                       .cardHeight = metrics.cardHeight,
                                       .previewWidth = metrics.previewWidth,
                                       .previewHeight = metrics.previewHeight,
                                       .secondaryText = EntrySecondaryText(entry, context.gui.localization,
                                                                           context.viewModel.migrationRequired, context.directory.rootKind),
                                       .listView = listView,
                                       .hovered = hovered,
                                       .selected = context.interactionSession.State().browse.SelectedPath() == entry.absolutePath,
                                       .dimmed = cut || dragging,
                                       .assetIcon = presentation ? std::optional{presentation->icon} : std::nullopt},
                                      entry);
            if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                if (entry.kind == ContentBrowserEntryKind::Directory) {
                    context.emit(AssetBrowserInteractionSession::Navigate(entry.absolutePath));
                } else if (entry.kind == ContentBrowserEntryKind::Asset) {
                    context.emit(SourceOpenRequest{
                        .path = entry.absolutePath,
                        .origin = SourceOpenOrigin::AssetActivation,
                        .mode = entry.IsPrefab() ? SourceOpenMode::EmbeddedOnly : SourceOpenMode::AllowExternalFallback,
                    });
                }
            }
            if (hovered)
                ShowPreviewDiagnostic(entry, context.gui, context.viewModel.migrationRequired);
            HandleAssetDragDropSource(entry, context.gui.localization, context.viewModel.dropFence);
            HandleDirectoryDragDropTarget(entry, interactionMin, metrics.cardWidth, metrics.cardHeight, &context.drawList, context.emit);
            DrawAssetBrowserEntryActions(entry, context.viewModel, context.interactionSession, context.emit, context.gui);
            ImGui::PopID();
        }

        void DrawAssetEntries(const AssetEntryGridContext &context) {
            const bool listView = context.interactionSession.State().viewMode == AssetBrowserViewMode::List;
            const AssetEntryGridMetrics metrics = ResolveAssetEntryGridMetrics(context.width, listView);
            for (std::size_t index = 0; index < context.visibleEntries.size(); ++index)
                DrawAssetEntry(context, metrics, listView, index);
            const std::size_t rowCount = (context.visibleEntries.size() + metrics.columns - 1U) / metrics.columns;
            const float gridHeight = static_cast<float>(rowCount) * metrics.cardHeight + static_cast<float>(rowCount - 1U) * metrics.gap;
            ImGui::SetCursorScreenPos({context.origin.x, context.y + gridHeight + AssetBrowserLayout::GridPaddingBottom});
            ImGui::Dummy({context.width, 1.0F});
            HandleAssetBrowserShortcuts(context.visibleEntries, context.viewModel, context.interactionSession, context.emit);
        }

        struct AssetBrowserViewportContext {
            ImVec2 bodyOrigin;
            float bodyHeight;
            float contentWidth;
            const AssetBrowserView &viewModel;
            const AssetBrowserCommandSink &emit;
            const EditorGuiContext &context;
            AssetBrowserInteractionSession &interactionSession;
            AssetBrowserCardRenderer &cardRenderer;
            ImFont *font;
        };

        void DrawAssetBrowserGridContent(const AssetBrowserViewportContext &viewport, const ContentBrowserDirectory &directory,
                                         const std::vector<std::size_t> &visibleEntries, const ImVec2 gridViewportOrigin,
                                         const float gridViewportWidth) {
            const ILocalizationService &localization = viewport.context.localization;
            ImGui::SetCursorScreenPos(gridViewportOrigin);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0F, 0.0F});
            ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 5.0F);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, Theme::BottomDockContentSurface());
            ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, Theme::BorderStrong());
            ImGui::BeginChild("##AssetGridViewport", {gridViewportWidth, viewport.bodyHeight}, false,
                              ImGuiWindowFlags_AlwaysUseWindowPadding | ImGuiWindowFlags_NoSavedSettings);
            ImDrawList *gridDrawList = ImGui::GetWindowDrawList();
            const ImVec2 contentStart = ImGui::GetCursorScreenPos();
            const ImVec2 gridOrigin{contentStart.x + AssetBrowserLayout::GridPaddingX,
                                    contentStart.y + AssetBrowserLayout::GridPaddingTop};
            const float gridWidth = std::max(1.0F, gridViewportWidth - AssetBrowserLayout::GridPaddingX * 2.0F - 5.0F);
            float gridY = gridOrigin.y;
            if (!viewport.viewModel.operationError.empty()) {
                const std::string &errorText = localization.Get("editor", viewport.viewModel.operationError);
                gridDrawList->AddText(viewport.font, HeaderFontSize(), {gridOrigin.x, gridY}, Theme::U32(Theme::Err()), errorText.c_str());
                gridY += PreviewRowHeight + 4.0F;
            }

            if (directory.loadState != ContentBrowserLoadState::Ready || visibleEntries.empty()) {
                DrawEmptyAssetGrid(gridOrigin, gridWidth, gridY, directory, localization, viewport.font, *gridDrawList);
            } else {
                DrawAssetEntries({.origin = gridOrigin,
                                  .width = gridWidth,
                                  .y = gridY,
                                  .visibleEntries = visibleEntries,
                                  .directory = directory,
                                  .viewModel = viewport.viewModel,
                                  .emit = viewport.emit,
                                  .gui = viewport.context,
                                  .interactionSession = viewport.interactionSession,
                                  .cardRenderer = viewport.cardRenderer,
                                  .drawList = *gridDrawList,
                                  .font = viewport.font});
            }
            DrawAssetBrowserBackgroundActions(viewport.viewModel, viewport.interactionSession, viewport.emit, viewport.context);
            ImGui::EndChild();
            ImGui::PopStyleColor(3);
            ImGui::PopStyleVar(2);
        }

        void DrawAssetBrowserViewport(const AssetBrowserViewportContext &viewport) {
            const ContentBrowserDirectory &directory = viewport.viewModel.directory;
            const auto visibleEntries = viewport.interactionSession.State().browse.RefreshVisibleEntries(directory);
            viewport.cardRenderer.RetainVisible(directory, visibleEntries);

            DrawAssetLocationRail(viewport.bodyOrigin, viewport.bodyHeight, directory, viewport.emit, viewport.context);
            const ImVec2 gridViewportOrigin{viewport.bodyOrigin.x + AssetBrowserLayout::LocationRailWidth, viewport.bodyOrigin.y};
            const float gridViewportWidth = std::max(1.0F, viewport.contentWidth - AssetBrowserLayout::LocationRailWidth);
            DrawAssetBrowserGridContent(viewport, directory, visibleEntries, gridViewportOrigin, gridViewportWidth);
        }
    }  // namespace

    /** @copydoc DrawAssetBrowserGrid */
    void DrawAssetBrowserGrid(const ImVec2 &contentOrigin, const float contentWidth, const AssetBrowserView &viewModel,
                              const AssetBrowserCommandSink &emit, const EditorGuiContext &context,
                              AssetBrowserInteractionSession &interactionSession, AssetBrowserCardRenderer &cardRenderer) {
        ImDrawList *drawList = ImGui::GetWindowDrawList();
        ImFont *font = ResolveFont(context.theme.fonts.sansCompact);
        AssetBrowserInteractionState &state = interactionSession.State();
        const float contentHeight = std::max(1.0F, ImGui::GetContentRegionAvail().y);
        const float toolbarHeight = AssetBrowserLayout::ToolbarHeight;
        const float bodyHeight = std::max(1.0F, contentHeight - toolbarHeight);
        const ImVec2 contentMaximum{contentOrigin.x + contentWidth, contentOrigin.y + contentHeight};
        const ImVec2 toolbarMaximum{contentMaximum.x, contentOrigin.y + toolbarHeight};
        const ImVec2 bodyOrigin{contentOrigin.x, toolbarMaximum.y};

        drawList->AddRectFilled(contentOrigin, contentMaximum, Theme::U32(Theme::BottomDockContentSurface()));
        DrawGlobalDockToolbarSurface(contentOrigin, contentWidth, toolbarHeight);
        const ImVec2 toolbarPosition{contentOrigin.x + AssetBrowserLayout::ToolbarPaddingX,
                                     contentOrigin.y + (toolbarHeight - AssetBrowserLayout::ToolbarControlHeight) * 0.5F};
        DrawAssetBrowserToolbar(toolbarPosition, std::max(1.0F, contentWidth - AssetBrowserLayout::ToolbarPaddingX * 2.0F), viewModel, emit,
                                state, context);

        const AssetBrowserViewportContext viewport{.bodyOrigin = bodyOrigin,
                                                   .bodyHeight = bodyHeight,
                                                   .contentWidth = contentWidth,
                                                   .viewModel = viewModel,
                                                   .emit = emit,
                                                   .context = context,
                                                   .interactionSession = interactionSession,
                                                   .cardRenderer = cardRenderer,
                                                   .font = font};
        DrawAssetBrowserViewport(viewport);
    }
}  // namespace Horo::Editor
