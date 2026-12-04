add_executable(HoroAssetImportModalLifecycleTests unit/editor/AssetImportModalLifecycleTests.cpp)
target_link_libraries(HoroAssetImportModalLifecycleTests PRIVATE
    HoroEngine::EditorAssetImportModal HoroEngine::ProjectAssetImportApplication HoroEngine::PlatformFileStorage
    HoroEditorGuiContext HoroEngine::EditorSettings HoroEngine::EditorTheme)
add_dependencies(HoroAssetImportModalLifecycleTests HoroEditorAssetImportModalPublicHeaderConsumer)
horo_register_catch_test(HoroAssetImportModalLifecycleTests LABELS "native;unit;editor;asset-import;headless")

set(asset_import_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/asset-import-test-headers")
foreach(header IN ITEMS editor/modals/asset_import/AssetImportSourcePreview.h editor/renderer/EditorUiTextures.h)
    horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/${header}" "${asset_import_test_headers}/${header}")
endforeach()
add_executable(HoroAssetImportModalPresentationTests
    unit/editor/AssetImportModalPresentationTests.cpp
    unit/editor/AssetImportSourcePreviewTests.cpp)
target_include_directories(HoroAssetImportModalPresentationTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${asset_import_test_headers}")
target_link_libraries(HoroAssetImportModalPresentationTests PRIVATE
    HoroEngine::EditorAssetImportModal HoroEditorGuiContext HoroEngine::EditorSettings HoroEngine::EditorTheme)
horo_register_catch_test(HoroAssetImportModalPresentationTests LABELS "native;unit;editor;asset-import;headless")

set(gui_renderer_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/gui-renderer-test-headers")
foreach(header IN ITEMS editor/renderer/EditorGuiComposition.h editor/renderer/EditorGuiRenderer.h editor/renderer/EditorRendererErrors.h)
    horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/${header}" "${gui_renderer_test_headers}/${header}")
endforeach()
add_executable(HoroEditorGuiCompositionTests unit/editor/EditorGuiCompositionTests.cpp)
target_include_directories(HoroEditorGuiCompositionTests PRIVATE "${gui_renderer_test_headers}")
target_link_libraries(HoroEditorGuiCompositionTests PRIVATE HoroEngine::RenderApi HoroThirdParty::ImGui)
horo_register_catch_test(HoroEditorGuiCompositionTests LABELS "native;unit;editor;headless")

foreach(target IN ITEMS HoroAssetImportModalLifecycleTests HoroAssetImportModalPresentationTests HoroEditorGuiCompositionTests)
    horo_collect_linked_targets(presentation_test_dependencies "${target}")
    foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroRuntime HoroRenderOpenGL HoroRenderVulkan HoroRenderMetal HoroRenderD3D12)
        if(dependency IN_LIST presentation_test_dependencies)
            message(FATAL_ERROR "${target} reaches GUI composition, runtime, or a renderer backend via ${dependency}")
        endif()
    endforeach()
endforeach()
