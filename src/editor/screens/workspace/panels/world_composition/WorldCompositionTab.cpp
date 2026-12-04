#include "editor/screens/workspace/panels/world_composition/WorldCompositionTab.h"

#include "Horo/Editor/PartitionedWorldSnapshot.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "editor/screens/workspace/docking/DefaultWorkspacePanelFactories.h"
#include "editor/screens/workspace/world/WorldLayerOutliner.h"

#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Translates the selected panel request to the existing workspace routes. */
        struct WorkspaceRequestWriter {
            EditorWorkspaceViewCommandData &command;

            void operator()(std::monostate) const {}

            void operator()(WorldCompositionOpenSource request) const {
                command.command = EditorWorkspaceViewCommand::OpenWorldCompositionSource;
                command.stringPayload = std::move(request.path);
                command.worldDocumentFence = request.expected;
            }

            void operator()(const WorldCompositionCloseSource &request) const {
                command.command = EditorWorkspaceViewCommand::CloseWorldComposition;
                command.worldDocumentFence = request.expected;
            }

            void operator()(WorldCompositionBrowse request) const {
                command.command = EditorWorkspaceViewCommand::QueryWorldComposition;
                command.worldBrowserQuery = std::move(request.query);
                command.worldDocumentFence = request.expected;
            }

            void operator()(WorldCompositionMountPreview request) const {
                command.command = EditorWorkspaceViewCommand::MountWorldStreamingPreview;
                command.stringPayload = std::move(request.path);
                command.worldDocumentFence = request.expected;
            }

            void operator()(const WorldCompositionUnmountPreview &request) const {
                command.command = EditorWorkspaceViewCommand::UnmountWorldStreamingPreview;
                command.worldDocumentFence = request.expected;
            }

            void operator()(const WorldCompositionBake &request) const {
                command.command = request.mode == WorldCompositionBake::Mode::Bake ? EditorWorkspaceViewCommand::BakeWorldCells
                                                                                   : EditorWorkspaceViewCommand::ValidateWorldCells;
                command.worldDocumentFence = request.expected;
            }

            void operator()(const WorldCompositionCancelBake &request) const {
                command.command = EditorWorkspaceViewCommand::CancelWorldBake;
                command.worldBakeOperation = request.operation;
                command.worldDocumentFence = request.expected;
            }

            void operator()(WorldLayerIntent intent) const {
                RouteWorldLayerOutlinerIntent(std::move(intent), command);
            }
        };
    }  // namespace

    /** @copydoc RouteWorldLayerOutlinerIntent */
    void RouteWorldLayerOutlinerIntent(WorldLayerIntent intent, EditorWorkspaceViewCommandData &command) {
        using enum WorldLayerAction;
        if (intent.action == None)
            return;
        if (intent.action == Create) {
            command.worldDocumentFence = intent.expected;
            command.worldLayerIntent.reset();
            command.command = EditorWorkspaceViewCommand::OpenCreateWorldLayer;
            return;
        }
        command.worldLayerIntent = std::make_shared<const WorldLayerIntent>(std::move(intent));
        command.command = EditorWorkspaceViewCommand::WorldLayerAuthoring;
    }

    /** @copydoc CreateWorldCompositionPanel */
    std::shared_ptr<IWorkspacePanel> CreateWorldCompositionPanel() {
        return std::make_shared<WorldCompositionTab>();
    }

    /** @copydoc WorldCompositionTab::OnDetach */
    void WorldCompositionTab::OnDetach() {
        view_.Detach();
    }

    /** @copydoc WorldCompositionTab::DrawIcon */
    void WorldCompositionTab::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        WorldCompositionView::DrawIcon(drawList, position, size, color);
    }

    /** @copydoc WorldCompositionTab::DrawPanel */
    void WorldCompositionTab::DrawPanel(const ImVec2 &, const ImVec2 &, const EditorWorkspaceViewModel &vm,
                                        EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const auto &world = vm.World();
        const auto &source = world.document;
        std::optional<WorldLayerOutlinerFrame> document;
        if (source) {
            document.emplace(WorldLayerOutlinerFrame{
                .fence = source->fence,
                .layers = {source, &source->document.layers},
                .layerFilter = source->layerFilter,
                .currentLayer = source->currentLayer,
                .layerUndoCount = source->layerUndoCount,
                .layerRedoCount = source->layerRedoCount,
            });
        }
        const WorldCompositionFrame frame{
            .document = document ? &*document : nullptr,
            .browserQuery = world.browserQuery,
            .browser = source && world.browser && world.browser->source == source ? &*world.browser : nullptr,
            .documentSource = world.documentSource,
            .documentError = world.documentError ? &*world.documentError : nullptr,
            .layerFailed = world.layerFailure.has_value(),
            .streamingIndexPath = world.streamingIndexPath,
            .streamingMountError = world.streamingMountError ? &*world.streamingMountError : nullptr,
            .streamingPreparing = world.streamingPreparing,
            .bakeAvailable = world.bakeAvailable,
            .bakeOperation = world.bakeOperation,
            .bakeCurrent = world.bakeCurrent,
        };
        const bool commandPending = command.command != EditorWorkspaceViewCommand::None;
        std::visit(WorkspaceRequestWriter{command}, view_.Draw(frame, commandPending, context));
    }
}  // namespace Horo::Editor
