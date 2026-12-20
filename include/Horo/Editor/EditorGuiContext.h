#pragma once

/** @file EditorGuiContext.h
 * @brief Borrowed GUI services, theme and optional drawing registry.
 */

namespace Horo {
    class EngineDataBus;
}

namespace Horo::Input {
    class InputRouter;
}

namespace Horo::Editor::GuiLive {
    class IRegistry;
}

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor {
    /** @brief Window actions routed to the host on the main thread. */
    enum class EditorWindowAction {
        None,
        Minimize,
        ToggleMaximize,
        Close
    };

    /** @brief Host-owned workspace caption. The view publishes drag bounds in GUI coordinates each frame. */
    struct EditorWindowCaption {
        float height{};
        float dragStart{};
        float dragEnd{};
        bool maximized{};
        EditorWindowAction action{};
    };

    class EditorDataBus;
    class NotificationService;
    class ILocalizationService;
    class IEditorMicrophoneMonitor;
    class IEditorMicrophonePermission;
    class IEditorMicrophoneRecorder;
    class UpdateExperienceSession;
    struct EditorSettingsSnapshot;
    struct EditorPlayCaptionPreview;

    /** @brief Provides theme configuration and font atlas access for the GUI. */
    struct ThemeContext {
        const Theme::Fonts &fonts;
        const GuiLive::IRegistry *liveReload = nullptr; /**< Borrowed; outlives every GUI frame using this context. */
    };

    /**
     * @brief Consolidated read-only context required by editor UI rendering passes.
     *
     * Groups common immutable services, buses, and settings snapshots, avoiding
     * parameter bloat in GUI components while decoupling them from global state.
     */
    struct EditorGuiContext {
        EngineDataBus &engineEvents;
        EditorDataBus &editorEvents;
        ILocalizationService &localization;
        const ThemeContext &theme;
        const EditorSettingsSnapshot &settings;
        UpdateExperienceSession *updates = nullptr;      /**< Borrowed host-owned update workflow, when configured. */
        const Input::InputRouter *inputRouter = nullptr; /**< Borrowed host-owned effective binding authority, outliving GUI draws. */
        IEditorMicrophonePermission *microphonePermission = nullptr; /**< Optional host-owned microphone permission controls. */
        IEditorMicrophoneRecorder *microphoneRecorder = nullptr;     /**< Optional host-owned project recording controls. */
        const EditorPlayCaptionPreview *playCaptions = nullptr;      /**< Owner-lane desktop Play HUD preview. */
        IEditorMicrophoneMonitor *microphoneMonitor = nullptr;       /**< Optional host-owned local listening controls. */
        EditorWindowCaption *caption = nullptr;                      /**< Optional host-owned custom workspace title bar. */
    };
}  // namespace Horo::Editor
