include_guard(GLOBAL)
include(HoroDependencyDirection)

# Document edits, history and source persistence are headless capabilities.
# Hosts compose the execution, asset processing and rendering layers.
function(horo_verify_editor_scene_document_boundary root)
    horo_collect_linked_targets(targets "${root}")
    foreach(target IN LISTS targets)
        if(target MATCHES "^Horo(Editor(DesignSystem|ControlMetadataInternal|Gui.*|PresentationContracts|ModalHost|GlobalDock.*|SequenceTimeline)|ThirdPartyImGui.*)$")
            message(FATAL_ERROR "Editor scene document dependency violation: ${root} reaches UI target ${target}")
        elseif(target IN_LIST ARGN
                OR target MATCHES "^Horo(Render.*|RuntimeScene.*|RuntimeUi(Core)?|WorldStreaming|Gui|Editor|EditorModel|EditorServices)$"
                OR target MATCHES "^Horo(AI|AISceneIntegration|GameplayApi|GameplayRuntime|NetworkApi|NetworkProjectPolicy|NetworkRuntime|Application|Security|Assets|ThirdPartyUfbx|AudioApi|NavigationApi)$"
                OR target MATCHES "^Horo(CliHost|Mcp.*|Platform|PrimitiveMesh|XR.*)$"
                OR target STREQUAL "horo-engine" OR target STREQUAL "mbedcrypto")
            message(FATAL_ERROR "Editor scene document dependency violation: ${root} reaches ${target}")
        endif()
    endforeach()
endfunction()

# Expose the headless authoring targets as one build entry point. Each library
# keeps its own headers and link interface for consumers.
function(horo_configure_editor_core_build)
    set(core_targets
        HoroEditorSceneDocument
        HoroEditorScenePersistence
        HoroEditorDocumentRecovery
        HoroEditorSourceSnapshots
        HoroEditorSourceInteraction
        HoroEditorSourceDocuments
        HoroEditorChangeProposals
        HoroEditorNavigationSettingsWorkflow
        HoroEditorAnimationDocument
        HoroEditorMixerDocument
        HoroEditorPCGDocumentSessions
        HoroPCGSceneBake
        HoroScenePrefabProjection
        HoroWorkspaceCommandContracts)
    foreach(target IN LISTS core_targets)
        if(NOT TARGET "${target}")
            message(FATAL_ERROR "Editor Core build target is missing its ${target} component")
        endif()
        horo_verify_editor_scene_document_boundary("${target}")
    endforeach()
    horo_verify_isolated_links(HoroEditorSceneFileWatchInternal
        HoroEditorScenePersistenceValuesInternal HoroEditorDocumentRevisionInternal
        HoroFoundation HoroFoundationCore HoroSceneSourceFilesInternal)
    horo_verify_editor_scene_document_boundary(HoroEditorPrefabHierarchy HoroScenePrefabProjection HoroSceneSource)
    add_custom_target(HoroEditorCore DEPENDS ${core_targets} HoroEditorPrefabHierarchy)
    if(HORO_INSTALL_EDITOR_CORE_SDK)
        include(HoroEditorCoreSdk)
        horo_install_editor_core_sdk(${core_targets})
    endif()
endfunction()

# These authoring operations consume definitions and source contracts without
# starting a Scene or executing gameplay.
function(horo_verify_editor_prefab_authoring_boundaries)
    foreach(root HoroBehaviorRegistry HoroEditorPrefabCreationInternal HoroEditorPrefabAssetPreviewInternal)
        horo_collect_linked_targets(dependencies "${root}")
        foreach(forbidden HoroRuntimeScene HoroRuntimeSceneService HoroRuntimeSceneCore HoroGameplayRuntime
                HoroSceneRuntimeConversion HoroRenderApi HoroRuntimeUi HoroEditorPlaySceneHostInternal)
            if(forbidden IN_LIST dependencies)
                message(FATAL_ERROR "${root} reaches ${forbidden}. Use the prefab authoring contracts.")
            endif()
        endforeach()
    endforeach()
    foreach(root HoroPrefabDocumentSessionInternal HoroEditorPrefabApplyInternal)
        horo_collect_linked_targets(dependencies "${root}")
        foreach(forbidden HoroRuntimeScene HoroRuntimeSceneService HoroGameplayRuntime HoroSceneRuntimeConversion
                HoroEditorPlaySceneHostInternal HoroEditorPlaySceneCompositionInternal HoroRenderApi HoroRuntimeUi)
            if(forbidden IN_LIST dependencies)
                message(FATAL_ERROR "${root} reaches ${forbidden}. Compose stage resources in the product host.")
            endif()
        endforeach()
    endforeach()
endfunction()

# The Play host consumes model values and the Scene lifecycle. The Play session
# and product composition select and run execution providers.
function(horo_verify_editor_play_host_boundary)
    if(NOT TARGET HoroEditorPlaySceneHostInternal)
        return()
    endif()
    horo_collect_linked_targets(play_host_dependencies HoroEditorPlaySceneHostInternal)
    foreach(runtime HoroAI HoroAnimationApi HoroGameplayRuntime HoroGameplayModuleHost HoroNavigationAuthoringModel HoroPhysics
            HoroPhysicsAuthoring HoroRuntime HoroRuntimeScene HoroSaveCanonicalData HoroVfxApi HoroVfxRenderData)
        if(runtime IN_LIST play_host_dependencies)
            message(FATAL_ERROR "Editor Play host reaches ${runtime}. Keep execution in the session or product composition.")
        endif()
    endforeach()
endfunction()

# Viewport extraction projects scene values. Hosts own simulation, devices and
# committed World origin, so those modules must stay outside its build closure.
function(horo_verify_editor_render_extraction_boundary)
    horo_collect_linked_targets(publication_dependencies HoroEditorWorkspaceViewportPublicationInternal)
    foreach(forbidden HoroGui HoroGuiScreenHost HoroEditorGuiContext HoroThirdPartyImGui HoroPlatformDesktop
            HoroEditorViewportOpenGL HoroEditorViewportMetal HoroEditorViewportVulkan HoroXROpenXR)
        if(forbidden IN_LIST publication_dependencies)
            message(FATAL_ERROR "Workspace viewport publication reaches host or backend target ${forbidden}")
        endif()
    endforeach()

    foreach(target HoroEditorViewportSnapshotInternal HoroEditorAssetViewportPlacementInternal HoroEditorPrefabDropGeometryInternal)
        horo_collect_linked_targets(placement_dependencies "${target}")
        foreach(forbidden HoroRuntimeScene HoroRuntimeSceneService HoroRuntimeSceneCore HoroEditorSceneDocument
                HoroEditorRenderExtraction HoroRenderApi)
            if(forbidden IN_LIST placement_dependencies)
                message(FATAL_ERROR "${target} reaches ${forbidden}. Use the detached viewport or placement contract.")
            endif()
        endforeach()
        if(NOT target STREQUAL "HoroEditorPrefabDropGeometryInternal" AND HoroRuntimeSceneDefinition IN_LIST placement_dependencies)
            message(FATAL_ERROR "${target} reaches Scene definitions. Keep definition conversion in the prefab geometry owner.")
        endif()
    endforeach()
    foreach(target HoroEditorViewportScene HoroEditorViewportPickingInternal HoroWorldRenderOrigin
            HoroSceneRenderExtraction HoroEditorRenderExtraction)
        horo_collect_linked_targets(scene_dependencies "${target}")
        if(HoroRenderApi IN_LIST scene_dependencies)
            message(FATAL_ERROR "${target} reaches the backend API. Link the scene data contract.")
        endif()
    endforeach()

    horo_collect_linked_targets(targets HoroEditorRenderExtraction)
    set(product_targets
        HoroAI HoroGameplayApi HoroNetworkApi HoroNetworkProjectPolicy HoroNetworkPreviewPreferences HoroRuntimeUi HoroRuntimeUiCore
        HoroAudioApi HoroAudioSceneExtraction HoroNavigationApi
        HoroWorldStreaming HoroWorldRenderOrigin HoroSceneModel HoroRenderGraphInspection HoroShaderCompilation
        HoroSaveAutomation HoroSaveInteraction HoroSaveTestCompositions HoroAssets HoroThirdPartyUfbx
        HoroEditorSceneDocument HoroEditorSceneEditPreparation HoroEditorXrSceneInternal HoroSceneSource)
    foreach(target IN LISTS product_targets)
        if(target IN_LIST targets)
            message(FATAL_ERROR "Editor viewport dependency violation: HoroEditorRenderExtraction reaches ${target}")
        endif()
    endforeach()
endfunction()
