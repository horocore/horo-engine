#include "WorldCompositionView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "editor/screens/workspace/world/WorldLayerOutliner.h"

#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Keeps the action's keyboard identity stable when the displayed language changes. */
        bool Action(const char *key, const bool enabled, const EditorGuiContext &context) {
            const auto label = WorldCompositionView::kTextScope.Text(context.localization, key) + "###" + key;
            return Ui::Button({.label = label.c_str(), .enabled = enabled, .font = context.theme.fonts.sans});
        }

        /** @brief Returns whether this frame already contains a request from the panel. */
        [[nodiscard]] bool HasRequest(const WorldCompositionRequest &request) {
            return !std::holds_alternative<std::monostate>(request);
        }
    }  // namespace

    /** @copydoc WorldCompositionView::Detach */
    void WorldCompositionView::Detach() {
        sourceLayers_.reset();
        path_.clear();
        indexPath_.clear();
        layers_.clear();
        cells_.clear();
        localeLabel_.clear();
        layerLabels_.clear();
    }

    /** @copydoc WorldCompositionView::DrawIcon */
    void WorldCompositionView::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const auto inset = size.x * 0.2F;
        drawList->AddRect({position.x + inset, position.y + inset}, {position.x + size.x - inset, position.y + size.y - inset}, color);
        drawList->AddLine({position.x + size.x * 0.5F, position.y + inset}, {position.x + size.x * 0.5F, position.y + size.y - inset},
                          color);
        drawList->AddLine({position.x + inset, position.y + size.y * 0.5F}, {position.x + size.x - inset, position.y + size.y * 0.5F},
                          color);
    }

    /** @copydoc WorldCompositionView::RefreshRows */
    void WorldCompositionView::RefreshRows(const WorldCompositionFrame &frame, const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        if (sourceLayers_ == frame.document->layers && query_ == frame.browserQuery && localeLabel_ == text("world.closed"))
            return;
        sourceLayers_ = frame.document->layers;
        query_ = frame.browserQuery;
        localeLabel_ = text("world.closed");
        layers_.clear();
        cells_.clear();
        layerLabels_.clear();
        layerLabels_.push_back(text("world.all_layers").c_str());
        for (const auto &layer : *sourceLayers_)
            layerLabels_.push_back(layer.name.c_str());
        layerColumns_ = {{{"name", text("world.layer")},
                          {"id", text("world.id")},
                          {"status", text("world.status")},
                          {"objects", text("world.objects")},
                          {"always", text("world.always_present")}}};
        cellColumns_ = {{{"coordinate", text("world.coordinate")},
                         {"layer", text("world.layer")},
                         {"lod", text("world.lod")},
                         {"status", text("world.status")},
                         {"objects", text("world.objects")}}};
        textColor_ = {};
        if (!frame.browser)
            return;
        const auto status = [&](const std::uint32_t total, const std::uint32_t open) -> const std::string & {
            if (open == 0)
                return text("world.closed");
            return text(open == total ? "world.open" : "world.mixed");
        };
        for (const auto &layer : frame.browser->layers)
            layers_.push_back({.cells = {{layer.descriptor.name},
                                         {std::to_string(layer.descriptor.id.Value())},
                                         {status(layer.objects, layer.openObjects)},
                                         {std::to_string(layer.objects)},
                                         {std::to_string(layer.alwaysPresentObjects)}}});
        for (const auto &cell : frame.browser->cells) {
            const auto &id = cell.id;
            cells_.push_back({.cells = {{std::to_string(id.x) + ", " + std::to_string(id.y) + ", " + std::to_string(id.z)},
                                        {std::to_string(id.layer.Value())},
                                        {std::to_string(id.lod)},
                                        {status(cell.objects, cell.openObjects)},
                                        {std::to_string(cell.objects)}}});
        }
    }

    /** @copydoc WorldCompositionView::DrawAdmission */
    bool WorldCompositionView::DrawAdmission(const WorldCompositionFrame &frame, WorldCompositionRequest &request, const bool blocked,
                                             const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        Ui::SectionTitle(text("panel.world_composition").c_str(), fonts);
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.source_hint"), Theme::Muted(), fonts);
        static_cast<void>(Ui::InputTextControl("##world_source", path_, 4096, fonts,
                                               {.hint = text("world.path").c_str(), .componentSize = Ui::ComponentSize::Medium}));
        if (Action("world.open_source", !blocked && !path_.empty(), context))
            request = WorldCompositionOpenSource{path_, frame.document ? std::optional{frame.document->fence} : std::nullopt};
        if (frame.documentError) {
            Ui::ErrorText(text("world.error").c_str(), fonts);
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, frame.documentError->code.Value(), Theme::Text(), fonts);
        }
        if (!frame.document) {
            sourceLayers_.reset();
            layers_.clear();
            cells_.clear();
            layerLabels_.clear();
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.no_document"), Theme::Muted(), fonts);
            return false;
        }
        return true;
    }

    /** @copydoc WorldCompositionView::DrawFilters */
    void WorldCompositionView::DrawFilters(const WorldCompositionFrame &frame, WorldCompositionRequest &request, const bool blocked,
                                           const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        ImGui::BeginDisabled(blocked);
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, frame.documentSource, Theme::Text(), fonts);
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.authoring_status"), Theme::Muted(), fonts);
        if (Action("world.close_source", !blocked, context))
            request = WorldCompositionCloseSource{frame.document->fence};
        ImGui::EndDisabled();
        const bool filtersBlocked = blocked || HasRequest(request);
        ImGui::BeginDisabled(filtersBlocked);
        RefreshRows(frame, context);
        draft_ = frame.browserQuery;
        auto &query = draft_;
        static_cast<void>(Ui::InputTextControl("##world_search", query.search, 257, fonts,
                                               {.hint = text("world.search").c_str(), .componentSize = Ui::ComponentSize::Medium}));
        const std::array<const char *, 4> labels{text("world.all").c_str(), text("world.open").c_str(), text("world.closed").c_str(),
                                                 text("world.mixed").c_str()};
        int status = static_cast<int>(query.status);
        if (Ui::ComboControl("##world_status", &status, labels.data(), static_cast<int>(labels.size()), fonts))
            query.status = static_cast<WorldBrowserStatus>(status);
        const auto &layers = *frame.document->layers;
        int layerIndex{};
        for (std::size_t index = 0; index < layers.size(); ++index)
            if (query.layer == layers[index].id)
                layerIndex = static_cast<int>(index + 1);
        if (Ui::ComboControl("##world_layer", &layerIndex, layerLabels_.data(), static_cast<int>(layerLabels_.size()), fonts))
            query.layer = layerIndex == 0 ? std::nullopt : std::optional{layers[static_cast<std::size_t>(layerIndex - 1)].id};
        if (!filtersBlocked && query != frame.browserQuery)
            request = WorldCompositionBrowse{query, frame.document->fence};
        ImGui::EndDisabled();
    }

    /** @copydoc WorldCompositionView::DrawStreamingMount */
    void WorldCompositionView::DrawStreamingMount(const WorldCompositionFrame &frame, WorldCompositionRequest &request, const bool blocked,
                                                  const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("streaming.inspection"), Theme::Muted(), fonts);
        ImGui::BeginDisabled(blocked);
        static_cast<void>(Ui::InputTextControl("##streaming_index", indexPath_, 4097, fonts,
                                               {.hint = text("streaming.index_path").c_str(), .componentSize = Ui::ComponentSize::Medium}));
        if (Action("streaming.mount", !blocked, context))
            request = WorldCompositionMountPreview{indexPath_, frame.document->fence};
        if (Action("streaming.unmount", !blocked && !HasRequest(request), context))
            request = WorldCompositionUnmountPreview{frame.document->fence};
        ImGui::EndDisabled();
        if (frame.streamingPreparing)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("streaming.preparing"), Theme::Muted(), fonts);
        if (!frame.streamingIndexPath.empty())
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, frame.streamingIndexPath, Theme::Text(), fonts);
        if (frame.streamingMountError) {
            Ui::ErrorText(text("streaming.mount_failed").c_str(), fonts);
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, frame.streamingMountError->code.Value(), Theme::Text(), fonts);
        }
    }

    /** @copydoc WorldCompositionView::DrawTables */
    void WorldCompositionView::DrawTables(const WorldCompositionFrame &frame, WorldCompositionRequest &request, const bool blocked,
                                          const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        const auto color = Theme::Text();
        if (textColor_.x != color.x || textColor_.y != color.y || textColor_.z != color.z || textColor_.w != color.w) {
            textColor_ = color;
            for (auto *rows : {&layers_, &cells_})
                for (auto &row : *rows)
                    for (auto &cell : row.cells)
                        cell.color = color;
        }
        ImGui::BeginDisabled(blocked);
        auto layer = DrawWorldLayerOutliner(*frame.document, context);
        ImGui::EndDisabled();
        if (!blocked && layer.action != WorldLayerAction::None)
            request = std::move(layer);
        if (frame.layerFailed)
            Ui::ErrorText(text("world.error").c_str(), fonts);
        Ui::SectionTitle(text("world.layers").c_str(), fonts);
        static_cast<void>(Ui::DrawTable({.id = "##world_layers", .componentSize = Ui::ComponentSize::Medium, .selectableCells = false},
                                        layerColumns_, layers_, fonts));
        Ui::SectionTitle(text("world.cells").c_str(), fonts);
        static_cast<void>(Ui::DrawTable({.id = "##world_cells", .componentSize = Ui::ComponentSize::Medium, .selectableCells = false},
                                        cellColumns_, cells_, fonts));
        if (!frame.documentError && layers_.empty() && cells_.empty())
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.no_matches"), Theme::Muted(), fonts);
    }

    /** @copydoc WorldCompositionView::DrawBakeControls */
    void WorldCompositionView::DrawBakeControls(const WorldCompositionFrame &frame, WorldCompositionRequest &request, const bool blocked,
                                                const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        const bool available = !blocked && frame.bakeAvailable && !frame.bakeOperation;
        if (Action("world.bake", available, context))
            request = WorldCompositionBake{WorldCompositionBake::Mode::Bake, frame.document->fence};
        if (Action("world.validate", available && !HasRequest(request), context))
            request = WorldCompositionBake{WorldCompositionBake::Mode::Validate, frame.document->fence};
        if (frame.bakeOperation && Action("world.cancel_bake", !blocked, context))
            request = WorldCompositionCancelBake{*frame.bakeOperation, frame.document->fence};
        const char *bakeStatusKey = "world.bake_needed";
        if (frame.bakeOperation)
            bakeStatusKey = "world.bake_running";
        else if (frame.bakeCurrent)
            bakeStatusKey = "world.bake_current";
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text(bakeStatusKey), Theme::Muted(), fonts);
    }

    /** @copydoc WorldCompositionView::Draw */
    WorldCompositionRequest WorldCompositionView::Draw(const WorldCompositionFrame &frame, const bool documentActionsBlocked,
                                                       const EditorGuiContext &context) {
        WorldCompositionRequest request;
        if (!DrawAdmission(frame, request, documentActionsBlocked, context))
            return request;
        const auto blocked = [&] {
            return documentActionsBlocked || HasRequest(request);
        };
        DrawFilters(frame, request, blocked(), context);
        DrawStreamingMount(frame, request, blocked(), context);
        DrawBakeControls(frame, request, blocked(), context);
        DrawTables(frame, request, blocked(), context);
        return request;
    }
}  // namespace Horo::Editor
