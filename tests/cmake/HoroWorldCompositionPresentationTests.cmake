target_sources(HoroEditorWorldDocumentTypesPublicHeaderConsumer PRIVATE support/WorldDocumentTypesHeaderBoundary.cpp)

add_executable(HoroWorldBrowserMetadataTests unit/editor/WorldBrowserMetadataTests.cpp)
target_link_libraries(HoroWorldBrowserMetadataTests PRIVATE HoroEditorWorldBrowserInternal)
add_dependencies(HoroWorldBrowserMetadataTests HoroEditorWorldDocumentTypesPublicHeaderConsumer HoroWorldPartitionModelPublicHeaderConsumer)
horo_register_catch_test(HoroWorldBrowserMetadataTests LABELS "unit;editor;world;headless;native")

add_executable(HoroWorldCompositionPresentationTests unit/editor/WorldCompositionPresentationTests.cpp)
target_include_directories(HoroWorldCompositionPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/helpers")
target_link_libraries(HoroWorldCompositionPresentationTests PRIVATE
    HoroEditorWorldCompositionPresentationInternal HoroEditorWorldLayerPresentationInternal
    HoroEngine::EditorDataBus HoroEngine::EditorSettings)
add_dependencies(HoroWorldCompositionPresentationTests HoroEditorWorldDocumentTypesPublicHeaderConsumer HoroWorldPartitionModelPublicHeaderConsumer)
horo_register_catch_test(HoroWorldCompositionPresentationTests LABELS "unit;editor;world;headless;native")

add_executable(HoroWorldLayerOutlinerRenderTests unit/editor/WorldLayerOutlinerRenderTests.cpp)
target_link_libraries(HoroWorldLayerOutlinerRenderTests PRIVATE
    HoroEditorWorldLayerPresentationInternal HoroEngine::EditorSettings HoroEngine::EditorTheme)
horo_register_catch_test(HoroWorldLayerOutlinerRenderTests LABELS "native;headless;editor;world")

foreach(target IN ITEMS HoroWorldBrowserMetadataTests HoroWorldCompositionPresentationTests HoroWorldLayerOutlinerRenderTests)
    horo_collect_linked_targets(dependencies "${target}")
    foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroEditorWorldWorkspace HoroWorldStreaming HoroEditorSceneDocument
            HoroAssetRuntime HoroRenderOpenGL HoroRenderMetal HoroRenderVulkan HoroRenderD3D12)
        if(dependency IN_LIST dependencies)
            message(FATAL_ERROR "${target} reaches a host, runtime, or editable document via ${dependency}")
        endif()
    endforeach()
endforeach()
