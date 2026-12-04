add_library(HoroEditorGameplayBehaviorModalInternal STATIC
    editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.cpp)
target_compile_features(HoroEditorGameplayBehaviorModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGameplayBehaviorModalInternal PUBLIC
    HoroEditorGuiContext HoroEngine::EditorModalHost HoroEngine::EditorDesignSystem
    HoroEditorGameplayBehaviorAuthoringInternal
    PRIVATE HoroEditorFormRowsInternal)

set(_horo_behavior_modal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-gameplay-behavior-modal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/GameplayBehaviorFilenameModal.h"
    "${_horo_behavior_modal_headers}/editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.h")
target_include_directories(HoroEditorGameplayBehaviorModalInternal INTERFACE "${_horo_behavior_modal_headers}")
