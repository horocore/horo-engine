#pragma once

/** @file EditorXRSimulatorPanelView.h @brief Synthetic XR controls and the Play actions selected by the user. */

#include "EditorPlayState.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/Editor/XRSimulatorModel.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

struct ImDrawList;
struct ImVec2;

namespace Horo::Editor {
    struct EditorGuiContext;

    /** @brief One optional action routed to the canonical workspace Play owner. */
    enum class XRSimulatorPlayAction : std::uint8_t {
        None,
        Setup,
        Stop,
        Bind,
        Release,
        Start,
        Resume,
        Pause,
        Step
    };

    /** @brief Draws and retains the simulator's presentation on the UI lane. */
    class XRSimulatorPanelView final {
    public:
        /** @brief Creates a view with an empty import and the default capture filename.
         * @param textScope Catalog scope used by simulator controls.
         */
        explicit XRSimulatorPanelView(GuiLocalizationScope textScope);

        /** @brief Accepts the workspace's mounted synthetic controls and artifact capabilities.
         * @param model Borrowed UI model until detachment, or null if unavailable.
         * @param artifacts Weak project-bound scenario and capture access.
         */
        void Attach(XRSimulatorModel *model, std::weak_ptr<IXRSimulatorArtifacts> artifacts) noexcept;
        /** @brief Releases the mounted capabilities and clears status. */
        void Detach() noexcept;

        /** @brief Draws the simulator icon. @param drawList UI draw target. @param position Icon origin.
         * @param size Icon bounds. @param color Current activity icon color.
         */
        static void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, unsigned int color);

        /** @brief Presents the workspace's selected XR controls without opening a native session during drawing.
         * @param playState Current workspace Play projection. @param context Borrowed GUI services for this frame.
         * @param hasSelection Whether the workspace has a candidate tracking root.
         * @param source Current Play selection. This does not imply a connected headset.
         * @return Play action to route after this draw.
         */
        [[nodiscard]] XRSimulatorPlayAction Draw(EditorPlayState playState, const EditorGuiContext &context, bool hasSelection = false,
                                                 EditorPlayViewSource source = EditorPlayViewSource::AuthoredCamera);

    private:
        /** @brief Offers only actions valid for the selected native host's current Play state. */
        XRSimulatorPlayAction DrawHeadsetPlay(EditorPlayState state, const EditorGuiContext &context) const;
        /** @brief Drops any retained operation feedback. */
        void ClearStatus();
        /** @brief Preserves a failure even when its optional detail is empty. */
        void ReportError(const Error &error);
        /** @brief Retains the result message for presentation. */
        void ResultMessage(const Result<void> &result);
        /** @brief Draws the current Play controls and returns the selected action. */
        [[nodiscard]] XRSimulatorPlayAction DrawPlay(const XRSimulatorView &snapshot, EditorPlayState playState,
                                                     const EditorGuiContext &context);
        /** @brief Draws and submits a changed pose or movement draft. */
        void DrawControls(const XRSimulatorView &snapshot, const EditorGuiContext &context);
        /** @brief Draws tracked hand controls and submits a changed hand draft. */
        void DrawHands(const XRSimulatorView &snapshot, const EditorGuiContext &context);
        /** @brief Draws synthetic session events and tracking loss. */
        void DrawEvents(const XRSimulatorView &snapshot, const EditorGuiContext &context);
        /** @brief Presents scenario import and capture export through the mounted project port. */
        void DrawArtifacts(const XRSimulatorView &snapshot, const EditorGuiContext &context);
        /** @brief Presents recorder state and capture commands. */
        void DrawCapture(const XRSimulatorView &snapshot, const EditorGuiContext &context);
        /** @brief Submits a command tied to the currently observed session. */
        void Apply(const XRSimulatorView &snapshot, XRSimulatorCommandKind kind);
        /** @brief Emphasis for the current simulator action. */
        enum class ActionStyle { Secondary, Primary };
        /** @brief Displays a full-width localized control. */
        [[nodiscard]] bool Button(const EditorGuiContext &context, const char *key,
                                  ActionStyle style = ActionStyle::Secondary) const;
        /** @brief Reads and admits a scenario against the exact session. */
        void ImportScenario(const XR::XRSessionId &session, IXRSimulatorArtifacts &port);
        /** @brief Exports a capture and reports committed publication separately from durability. */
        void ExportCapture(const XR::XRSessionId &session, IXRSimulatorArtifacts &port);

        GuiLocalizationScope textScope_;
        XRSimulatorModel *model_{};
        std::weak_ptr<IXRSimulatorArtifacts> artifacts_;
        std::array<char, 256> importPath_{};
        std::array<char, 96> captureName_{};
        XR::XRSessionId statusSession_{};
        std::string status_;
        bool hasError_{};
        int selectedJoint_{};
    };
}  // namespace Horo::Editor
