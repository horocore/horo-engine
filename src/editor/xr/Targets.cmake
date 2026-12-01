# The application XR host uses the typed geometry port. This target owns the
# adapters that borrow the live Editor document and call viewport extraction.
set(HORO_EDITOR_XR_SCENE_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_xr_scene_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_XR_SCENE_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/xr/EditorXrTrackingRoot.h" "${HORO_EDITOR_XR_SCENE_HEADERS}/EditorXrTrackingRoot.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/xr/EditorXrSceneGeometry.h" "${HORO_EDITOR_XR_SCENE_HEADERS}/EditorXrSceneGeometry.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/xr/EditorXrTrackingRoot.h"
    "${HORO_EDITOR_XR_SCENE_HEADERS}/editor/renderer/xr/EditorXrTrackingRoot.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/xr/EditorXrSceneGeometry.h"
    "${HORO_EDITOR_XR_SCENE_HEADERS}/editor/renderer/xr/EditorXrSceneGeometry.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/xr/EditorXrSceneSourcePort.h"
    "${HORO_EDITOR_XR_SCENE_HEADERS}/editor/renderer/xr/EditorXrSceneSourcePort.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/xr/EditorSimulatorSceneSource.h" "${HORO_EDITOR_XR_SCENE_HEADERS}/EditorSimulatorSceneSource.h")
add_library(HoroEditorXrSceneInternal STATIC editor/xr/EditorSimulatorSceneSource.cpp editor/xr/EditorXrSceneGeometry.cpp)
target_compile_features(HoroEditorXrSceneInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorXrSceneInternal PUBLIC "${HORO_EDITOR_XR_SCENE_HEADERS}")
target_link_libraries(HoroEditorXrSceneInternal
    PUBLIC HoroEngine::FoundationCore HoroEngine::RenderSceneData HoroEngine::SceneIdentity
    PRIVATE HoroEngine::EditorRenderExtraction HoroEngine::EditorSceneDocument HoroEngine::EditorSceneRuntimeConversion
        HoroEngine::PrimitiveMesh HoroEngine::RuntimeSceneCore HoroEngine::RuntimeSceneDefinition HoroEngine::SceneSource HoroEngine::XRApi)

# Simulator controls and copied presentation state stay usable without the GUI.
add_library(HoroEditorXRSimulatorModel STATIC editor/xr/EditorXRSimulatorModel.cpp)
add_library(HoroEngine::EditorXRSimulatorModel ALIAS HoroEditorXRSimulatorModel)
target_compile_features(HoroEditorXRSimulatorModel PUBLIC cxx_std_20)
target_link_libraries(HoroEditorXRSimulatorModel PUBLIC HoroEngine::XRSimulator)
