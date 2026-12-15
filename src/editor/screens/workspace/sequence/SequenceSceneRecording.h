#pragma once

/** @file SequenceSceneRecording.h @brief Capture committed authoring changes in the armed sequence. */

namespace Horo::Editor {
    class WorkspacePanelHost;
    struct EditorWorkspaceViewModel;
    struct EditorWorkspaceViewCommandData;

    /** @brief End outstanding scene gestures before play, document replacement or arming another sequence. */
    void StopSequenceRecording(EditorWorkspaceViewModel &view);

    /** @brief Route a successfully committed scene command to the focused recording session. */
    void RecordSequenceSceneCommand(EditorWorkspaceViewModel &view, WorkspacePanelHost &host,
                                    const EditorWorkspaceViewCommandData &command);
}  // namespace Horo::Editor
