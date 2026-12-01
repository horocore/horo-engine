#include "editor/screens/workspace/panels/world_composition/WorldCompositionTab.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/docking/DefaultWorkspacePanelFactories.h"
#include "editor/screens/workspace/world/WorldLayerOutliner.h"

#include <array>
#include <utility>

namespace Horo::Editor {
    /** @copydoc RouteWorldLayerOutlinerIntent */
    void RouteWorldLayerOutlinerIntent(WorldLayerIntent intent, EditorWorkspaceViewCommandData &command) {
        using enum WorldLayerAction;
        if (intent.action == None)
            return;
        command.command =
            intent.action == Create ? EditorWorkspaceViewCommand::OpenCreateWorldLayer : EditorWorkspaceViewCommand::WorldLayerAuthoring;
        command.worldLayerIntent = std::move(intent);
    }

    /** @copydoc CreateWorldCompositionPanel */
    std::shared_ptr<IWorkspacePanel> CreateWorldCompositionPanel() {
        return std::make_shared<WorldCompositionTab>();
    }

    /** @copydoc WorldCompositionTab::OnDetach */
    void WorldCompositionTab::OnDetach() {
        source_.reset();
        path_.clear();
        indexPath_.clear();
        layers_.clear();
        cells_.clear();
        localeLabel_.clear();
        layerLabels_.clear();
    }

    /** @copydoc WorldCompositionTab::DrawIcon */
    void WorldCompositionTab::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const auto inset = size.x * 0.2F;
        drawList->AddRect({position.x + inset, position.y + inset}, {position.x + size.x - inset, position.y + size.y - inset}, color);
        drawList->AddLine({position.x + size.x * 0.5F, position.y + inset}, {position.x + size.x * 0.5F, position.y + size.y - inset},
                          color);
        drawList->AddLine({position.x + inset, position.y + size.y * 0.5F}, {position.x + size.x - inset, position.y + size.y * 0.5F},
                          color);
    }

    /** @copydoc WorldCompositionTab::RefreshRows */
    void WorldCompositionTab::RefreshRows(const EditorWorkspaceViewModel &vm, const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return WorldCompositionTab::kTextScope.Text(context.localization, key);
        };
        if (source_ == vm.worldDocument && query_ == vm.worldBrowserQuery && localeLabel_ == text("world.closed"))
            return;
        source_ = vm.worldDocument;
        query_ = vm.worldBrowserQuery;
        localeLabel_ = text("world.closed");
        layers_.clear();
        cells_.clear();
        layerLabels_.clear();
        layerLabels_.push_back(text("world.all_layers").c_str());
        if (source_)
            for (const auto &layer : source_->document.layers)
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
        if (!vm.worldBrowser || vm.worldBrowser->source != vm.worldDocument)
            return;
        const auto status = [&](const std::uint32_t total, const std::uint32_t open) -> const std::string & {
            if (open == 0)
                return text("world.closed");
            return text(open == total ? "world.open" : "world.mixed");
        };
        for (const auto &layer : vm.worldBrowser->layers)
            layers_.push_back({.cells = {{layer.descriptor.name},
                                         {std::to_string(layer.descriptor.id.Value())},
                                         {status(layer.objects, layer.openObjects)},
                                         {std::to_string(layer.objects)},
                                         {std::to_string(layer.alwaysPresentObjects)}}});
        for (const auto &cell : vm.worldBrowser->cells) {
            const auto &id = cell.id;
            cells_.push_back({.cells = {{std::to_string(id.x) + ", " + std::to_string(id.y) + ", " + std::to_string(id.z)},
                                        {std::to_string(id.layer.Value())},
                                        {std::to_string(id.lod)},
                                        {status(cell.objects, cell.openObjects)},
                                        {std::to_string(cell.objects)}}});
        }
    }

    /** @copydoc WorldCompositionTab::DrawAdmission */
    bool WorldCompositionTab::DrawAdmission(const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &command,
                                            const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return WorldCompositionTab::kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        Ui::SectionTitle(text("panel.world_composition").c_str(), fonts);
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.source_hint"), Theme::Muted(), fonts);
        static_cast<void>(Ui::InputTextControl("##world_source", path_, 4096, fonts,
                                               {.hint = text("world.path").c_str(), .componentSize = Ui::ComponentSize::Medium}));
        if (Ui::Button({.label = text("world.open_source").c_str(), .enabled = !path_.empty(), .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::OpenWorldCompositionSource;
            command.stringPayload = path_;
            command.worldDocumentFence = vm.worldDocument ? std::optional{vm.worldDocument->fence} : std::nullopt;
        }
        if (vm.worldDocumentError) {
            Ui::ErrorText(text("world.error").c_str(), fonts);
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, vm.worldDocumentError->code.Value(), Theme::Text(), fonts);
        }
        if (!vm.worldDocument) {
            source_.reset();
            layers_.clear();
            cells_.clear();
            layerLabels_.clear();
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.no_document"), Theme::Muted(), fonts);
            return false;
        }
        return true;
    }

    /** @copydoc WorldCompositionTab::DrawFilters */
    void WorldCompositionTab::DrawFilters(const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &command,
                                          const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return WorldCompositionTab::kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        ImGui::BeginDisabled(command.command != EditorWorkspaceViewCommand::None);
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, vm.worldDocumentSource, Theme::Text(), fonts);
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.authoring_status"), Theme::Muted(), fonts);
        if (Ui::Button({.label = text("world.close_source").c_str(), .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::CloseWorldComposition;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        ImGui::EndDisabled();
        ImGui::BeginDisabled(command.command != EditorWorkspaceViewCommand::None);
        RefreshRows(vm, context);
        draft_ = vm.worldBrowserQuery;
        auto &query = draft_;
        static_cast<void>(Ui::InputTextControl("##world_search", query.search, 257, fonts,
                                               {.hint = text("world.search").c_str(), .componentSize = Ui::ComponentSize::Medium}));
        const std::array<const char *, 4> labels{text("world.all").c_str(), text("world.open").c_str(), text("world.closed").c_str(),
                                                 text("world.mixed").c_str()};
        int status = static_cast<int>(query.status);
        if (Ui::ComboControl("##world_status", &status, labels.data(), static_cast<int>(labels.size()), fonts))
            query.status = static_cast<WorldBrowserStatus>(status);
        int layerIndex{};
        for (std::size_t index = 0; index < vm.worldDocument->document.layers.size(); ++index)
            if (query.layer == vm.worldDocument->document.layers[index].id)
                layerIndex = static_cast<int>(index + 1);
        if (Ui::ComboControl("##world_layer", &layerIndex, layerLabels_.data(), static_cast<int>(layerLabels_.size()), fonts))
            query.layer = layerIndex == 0 ? std::nullopt
                                          : std::optional{vm.worldDocument->document.layers[static_cast<std::size_t>(layerIndex - 1)].id};
        if (query != vm.worldBrowserQuery) {
            command.command = EditorWorkspaceViewCommand::QueryWorldComposition;
            command.worldBrowserQuery = query;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        ImGui::EndDisabled();
        DrawStreamingMount(vm, command, context);
    }

    /** @copydoc WorldCompositionTab::DrawStreamingMount */
    void WorldCompositionTab::DrawStreamingMount(const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &command,
                                                 const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return WorldCompositionTab::kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("streaming.inspection"), Theme::Muted(), fonts);
        ImGui::BeginDisabled(command.command != EditorWorkspaceViewCommand::None);
        static_cast<void>(Ui::InputTextControl("##streaming_index", indexPath_, 4097, fonts,
                                               {.hint = text("streaming.index_path").c_str(), .componentSize = Ui::ComponentSize::Medium}));
        if (Ui::Button({.label = text("streaming.mount").c_str(), .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::MountWorldStreamingPreview;
            command.stringPayload = indexPath_;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        if (Ui::Button({.label = text("streaming.unmount").c_str(), .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::UnmountWorldStreamingPreview;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        ImGui::EndDisabled();
        if (vm.worldStreamingPreparing)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("streaming.preparing"), Theme::Muted(), fonts);
        if (!vm.worldStreamingIndexPath.empty())
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, vm.worldStreamingIndexPath, Theme::Text(), fonts);
        if (vm.worldStreamingMountError) {
            Ui::ErrorText(text("streaming.mount_failed").c_str(), fonts);
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, vm.worldStreamingMountError->code.Value(), Theme::Text(), fonts);
        }
    }

    /** @copydoc WorldCompositionTab::DrawTables */
    void WorldCompositionTab::DrawTables(const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &command,
                                         const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return WorldCompositionTab::kTextScope.Text(context.localization, key);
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
        ImGui::BeginDisabled(command.command != EditorWorkspaceViewCommand::None);
        RouteWorldLayerOutlinerIntent(DrawWorldLayerOutliner(*vm.worldDocument, context), command);
        ImGui::EndDisabled();
        if (vm.worldLayerFailure)
            Ui::ErrorText(text("world.error").c_str(), fonts);
        Ui::SectionTitle(text("world.layers").c_str(), fonts);
        static_cast<void>(Ui::DrawTable({.id = "##world_layers", .componentSize = Ui::ComponentSize::Medium, .selectableCells = false},
                                        layerColumns_, layers_, fonts));
        Ui::SectionTitle(text("world.cells").c_str(), fonts);
        static_cast<void>(Ui::DrawTable({.id = "##world_cells", .componentSize = Ui::ComponentSize::Medium, .selectableCells = false},
                                        cellColumns_, cells_, fonts));
        if (!vm.worldDocumentError && layers_.empty() && cells_.empty())
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("world.no_matches"), Theme::Muted(), fonts);
    }

    /** @copydoc WorldCompositionTab::DrawBakeControls */
    void WorldCompositionTab::DrawBakeControls(const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &command,
                                               const EditorGuiContext &context) {
        const auto text = [&](const char *key) -> const std::string & {
            return WorldCompositionTab::kTextScope.Text(context.localization, key);
        };
        const auto &fonts = context.theme.fonts;
        ImGui::BeginDisabled(command.command != EditorWorkspaceViewCommand::None);
        if (Ui::Button({.label = text("world.bake").c_str(),
                        .enabled = vm.worldBakeAvailable && !vm.worldBakeOperation.has_value(),
                        .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::BakeWorldCells;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        if (Ui::Button({.label = text("world.validate").c_str(),
                        .enabled = vm.worldBakeAvailable && !vm.worldBakeOperation,
                        .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::ValidateWorldCells;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        if (vm.worldBakeOperation.has_value() && Ui::Button({.label = text("world.cancel_bake").c_str(), .font = fonts.sans})) {
            command.command = EditorWorkspaceViewCommand::CancelWorldBake;
            command.worldBakeOperation = vm.worldBakeOperation;
            command.worldDocumentFence = vm.worldDocument->fence;
        }
        ImGui::EndDisabled();
        const char *bakeStatusKey = "world.bake_needed";
        if (vm.worldBakeOperation.has_value())
            bakeStatusKey = "world.bake_running";
        else if (vm.worldBakeCurrent)
            bakeStatusKey = "world.bake_current";
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, text(bakeStatusKey), Theme::Muted(), fonts);
    }

    /** @copydoc WorldCompositionTab::DrawPanel */
    void WorldCompositionTab::DrawPanel(const ImVec2 &, const ImVec2 &, const EditorWorkspaceViewModel &vm,
                                        EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        if (!DrawAdmission(vm, command, context))
            return;
        DrawFilters(vm, command, context);
        DrawBakeControls(vm, command, context);
        DrawTables(vm, command, context);
    }
}  // namespace Horo::Editor
