#include "InspectorComponentCard.h"
#include "InspectorComponentWidgets.h"
#include "definitions/physics/TriggerVolumeFields.h"
#include "definitions/scene/CameraFields.h"
#include "definitions/scene/LightFields.h"

namespace Horo::Editor::InspectorComponentWidgets {
    using namespace InspectorPanelDetail;

    /** @copydoc DrawCamera */
    InspectorCameraEdit DrawCamera(std::optional<Runtime::CameraComponent> &camera, const EditorGuiContext &context) {
        if (!camera.has_value())
            return {};

        Ui::Card card(Ui::CardProps{.id = "##CameraCard"});
        const ComponentTitleBarResult header =
            DrawComponentTitleBar(card, context.localization.Get("editor", "workspace.inspector.camera").c_str(),
                                  {.enabled = camera->enabled}, context);
        if (header.resetRequested) {
            const bool enabled = camera->enabled;
            camera = Runtime::CameraComponent{};
            camera->enabled = enabled;
        }
        if (header.toggleEnabledRequested)
            camera->enabled = !camera->enabled;
        const bool cancelRequested = IsInspectorCardEscapeRequested();
        if (!card.BeginBody())
            return {.cancelRequested = cancelRequested,
                    .committed = header.resetRequested || header.toggleEnabledRequested,
                    .removeRequested = header.removeRequested};
        ImGui::BeginDisabled(!camera->enabled);
        const auto fields = InspectorFields::Draw(*camera, context);
        const bool committed = fields.committed || header.resetRequested || header.toggleEnabledRequested;
        ImGui::EndDisabled();
        card.Finish();
        return {.cancelRequested = cancelRequested, .committed = committed, .removeRequested = header.removeRequested};
    }

    /** @copydoc DrawLight */
    InspectorLightEdit DrawLight(std::optional<Runtime::LightComponent> &light, const EditorGuiContext &context) {
        if (!light.has_value())
            return {};

        Ui::Card card(Ui::CardProps{.id = "##LightCard"});
        const ComponentTitleBarResult header =
            DrawComponentTitleBar(card, context.localization.Get("editor", "workspace.inspector.light").c_str(),
                                  {.enabled = light->enabled}, context);
        if (header.resetRequested) {
            const bool enabled = light->enabled;
            light = Runtime::LightComponent{};
            light->enabled = enabled;
        }
        if (header.toggleEnabledRequested)
            light->enabled = !light->enabled;
        const bool cancelRequested = IsInspectorCardEscapeRequested();
        if (!card.BeginBody())
            return {.committed = header.resetRequested || header.toggleEnabledRequested,
                    .cancelRequested = cancelRequested,
                    .removeRequested = header.removeRequested};
        ImGui::BeginDisabled(!light->enabled);
        const auto fields = InspectorFields::Draw(*light, context);
        const bool changed = fields.changed;
        const bool committed = fields.committed || header.resetRequested || header.toggleEnabledRequested;
        ImGui::EndDisabled();
        card.Finish();
        return {
            .changed = changed,
            .committed = committed,
            .cancelRequested = cancelRequested,
            .removeRequested = header.removeRequested,
        };
    }

    /** @copydoc DrawTriggerVolume */
    InspectorTriggerVolumeEdit DrawTriggerVolume(std::optional<Runtime::TriggerVolumeComponent> &volume, const EditorGuiContext &context) {
        if (!volume.has_value())
            return {};

        Ui::Card card(Ui::CardProps{.id = "##TriggerVolumeCard"});
        const ComponentTitleBarResult header =
            DrawComponentTitleBar(card, context.localization.Get("editor", "workspace.inspector.trigger_volume").c_str(),
                                  {.enabled = volume->enabled}, context);
        if (header.resetRequested) {
            const bool enabled = volume->enabled;
            volume = Runtime::TriggerVolumeComponent{};
            volume->enabled = enabled;
        }
        if (header.toggleEnabledRequested)
            volume->enabled = !volume->enabled;
        const bool cancelRequested = IsInspectorCardEscapeRequested();
        if (!card.BeginBody())
            return {.cancelRequested = cancelRequested,
                    .committed = header.resetRequested || header.toggleEnabledRequested,
                    .removeRequested = header.removeRequested};
        ImGui::BeginDisabled(!volume->enabled);

        const auto fields = InspectorFields::Draw(*volume, context);

        ImGui::EndDisabled();
        card.Finish();
        return {.cancelRequested = cancelRequested,
                .committed = fields.committed || header.resetRequested || header.toggleEnabledRequested,
                .removeRequested = header.removeRequested};
    }

}  // namespace Horo::Editor::InspectorComponentWidgets
