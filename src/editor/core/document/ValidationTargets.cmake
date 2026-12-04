add_library(HoroEditorSceneDocumentValidationInternal STATIC editor/core/document/SceneDocumentValidation.cpp)
target_compile_features(HoroEditorSceneDocumentValidationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneDocumentValidationInternal
    PRIVATE HoroEngine::SceneComponentValues HoroEngine::AudioSceneModel HoroEngine::FoundationCore)

set(_horo_scene_validation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-validation")
horo_forward_build_header(
    "${CMAKE_CURRENT_SOURCE_DIR}/editor/core/document/SceneDocumentValidation.h"
    "${_horo_scene_validation_headers}/editor/core/document/SceneDocumentValidation.h")
target_include_directories(HoroEditorSceneDocumentValidationInternal
    PUBLIC "$<BUILD_INTERFACE:${_horo_scene_validation_headers}>")
