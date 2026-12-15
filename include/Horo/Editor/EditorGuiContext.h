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
    };
}  // namespace Horo::Editor
