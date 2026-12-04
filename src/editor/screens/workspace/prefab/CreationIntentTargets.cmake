add_library(HoroEditorPrefabCreationIntentInternal INTERFACE)
target_link_libraries(HoroEditorPrefabCreationIntentInternal INTERFACE HoroEngine::SceneIdentity)

set(_horo_prefab_intent_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-creation-intent")
set(_horo_prefab_intent_header editor/screens/workspace/prefab/assets/PrefabCreationIntent.h)
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_prefab_intent_header}"
    "${_horo_prefab_intent_headers}/${_horo_prefab_intent_header}")
target_include_directories(HoroEditorPrefabCreationIntentInternal INTERFACE "$<BUILD_INTERFACE:${_horo_prefab_intent_headers}>")
