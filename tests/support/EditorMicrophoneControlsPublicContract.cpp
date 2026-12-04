#include "Horo/Editor/EditorMicrophoneControls.h"
#include "Horo/Editor/EditorMicrophoneMonitorSettings.h"

#include <type_traits>

static_assert(std::is_abstract_v<Horo::Editor::IEditorMicrophonePermission>);
static_assert(std::is_abstract_v<Horo::Editor::IEditorMicrophoneRecorder>);
static_assert(std::is_abstract_v<Horo::Editor::IEditorMicrophoneMonitor>);
static_assert(std::is_copy_constructible_v<Horo::Editor::EditorMicrophoneMonitorOption>);
