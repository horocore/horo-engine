#include "InputMappingPanel.h"

#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Editor/EditorSettingsStore.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/docking/WorkspacePathText.h"

#include <imgui.h>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves the canonical profile files using current native workspace metadata. */
        const InputMappingProfileResolver kResolveWorkspaceProfile = [](const std::filesystem::path &projectRoot) {
            const auto home = ResolveEditorSettingsHomeDirectory();
            if (projectRoot.empty())
                return Input::ResolveBindingProfilePaths({}, home);
            const auto metadata = Application::LoadProjectMetadata(projectRoot);
            if (metadata.HasError())
                return Result<Input::BindingProfilePaths>::Failure(metadata.ErrorValue());
            return Input::ResolveBindingProfilePaths(projectRoot, home, metadata.Value().projectId);
        };
    }  // namespace

    /** @copydoc IWorkspacePanel::OnAttach */
    void InputMappingPanel::OnAttach(PanelContext &context) {
        input_ = context.inputRouter;
    }

    /** @copydoc IWorkspacePanel::OnDetach */
    void InputMappingPanel::OnDetach() {
        presentation_.Detach();
        input_ = nullptr;
    }

    /** @copydoc IWorkspacePanel::OnPresentationHidden */
    void InputMappingPanel::OnPresentationHidden(EditorWorkspaceViewCommandData &) {
        presentation_.CancelPresentation();
    }

    /** @copydoc IWorkspacePanel::DrawIcon */
    void InputMappingPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const ImVec2 center{position.x + size.x * 0.5F, position.y + size.y * 0.5F};
        drawList->AddCircle(center, 6.0F, color, 16, 1.5F);
        drawList->AddLine({center.x - 9.0F, center.y}, {center.x + 9.0F, center.y}, color, 1.5F);
        drawList->AddCircleFilled({center.x - 4.0F, center.y}, 2.0F, color);
        drawList->AddCircleFilled({center.x + 5.0F, center.y}, 2.0F, color);
    }

    /** @copydoc IWorkspacePanel::DrawPanel */
    void InputMappingPanel::DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                      EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        if (projectRootText_ != viewModel.projectRoot) {
            presentation_.CancelPresentation();
            projectRoot_ = WorkspaceNativePath(viewModel.projectRoot);
            projectRootText_ = viewModel.projectRoot;
        }
        auto request = presentation_.Draw(position, size, input_, {projectRoot_, kResolveWorkspaceProfile}, context);
        if (request) {
            command.command = EditorWorkspaceViewCommand::OpenGyroscopeBinding;
            command.gyroscopeBinding = std::move(request);
        }
    }
}  // namespace Horo::Editor
