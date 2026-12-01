include(editor/screens/workspace/panels/inspector/contributions/PresentationTargets.cmake)

add_library(HoroEditorInspectorContributionProjectionInternal STATIC
    editor/screens/workspace/panels/inspector/contributions/InspectorContributionProjection.cpp)
target_compile_features(HoroEditorInspectorContributionProjectionInternal PRIVATE cxx_std_20)
target_link_libraries(HoroEditorInspectorContributionProjectionInternal PRIVATE
    HoroEngine::Extensions HoroEngine::EditorSceneEditPreparation HoroEngine::SceneSourceModel HoroEngine::GameplayAuthoringModel)

set(_horo_inspector_projection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-inspector-contribution-projection")
foreach(_header IN ITEMS
        editor/core/project_model/SceneObjectPresentation.h
        editor/screens/workspace/extensions/InspectorProviderApproval.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_header}" "${_horo_inspector_projection_headers}/${_header}")
endforeach()
target_include_directories(HoroEditorInspectorContributionProjectionInternal PRIVATE "${_horo_inspector_projection_headers}")
