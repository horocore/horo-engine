include_guard(GLOBAL)
include(HoroDependencyDirection)

function(horo_configure_editor_modals_build)
    horo_verify_isolated_links(HoroEditorModalHost HoroEditorDataBus HoroEditorLocalization HoroFoundation
        HoroInput HoroInputPresentation HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal nlohmann_json)
    horo_verify_isolated_links(HoroEditorBuildReleaseModalSessionInternal HoroReleaseVerification
        HoroProjectVersion HoroFoundation nlohmann_json)
    horo_verify_isolated_links(HoroEditorGameplayBehaviorAuthoringInternal HoroFoundation)

    set(presentations HoroEditorGameplayBehaviorModalInternal HoroEditorPrefabReviewModalInternal)
    foreach(modal IN LISTS presentations)
        horo_verify_isolated_links("${modal}"
            HoroEditorGameplayBehaviorAuthoringInternal HoroEditorPrefabReviewContractsInternal
            HoroEditorModalHost HoroEditorGuiContext HoroEditorFormRowsInternal HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme
            HoroEditorIcons HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
            HoroEditorServiceErrorsInternal HoroEditorDataBus HoroEditorLocalization HoroAssetIdentity HoroFoundation
            HoroInput HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
    endforeach()

    horo_verify_isolated_links(HoroEditorPrefabCreationModalInternal
        HoroEditorPrefabCreationIntentInternal HoroSceneIdentity HoroEditorModalHost HoroEditorGuiContext
        HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorControlMetadataInternal
        HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal HoroEditorDataBus HoroEditorLocalization HoroAssetIdentity HoroFoundation
        HoroInput HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)

    horo_verify_isolated_links(HoroEditorSaveLoadManagerModalInternal
        HoroEditorPlaySaveBindingInternal HoroSaveManagerProjection HoroSaveCatalog HoroSaveApi HoroSaveSceneContracts
        HoroEditorModalHost HoroEditorGuiContext HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme
        HoroEditorIcons HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal
        HoroEditorDataBus HoroEditorLocalization HoroAssetIdentity HoroFoundation HoroInput HoroInputPresentation
        HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)

    horo_verify_isolated_links(HoroEditorSceneComparisonValuesInternal HoroSceneIdentity)
    horo_verify_isolated_links(HoroEditorSceneConflictCompareModalInternal
        HoroEditorSceneComparisonValuesInternal HoroSceneIdentity HoroEditorModalHost HoroEditorGuiContext
        HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorControlMetadataInternal
        HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal HoroEditorDataBus HoroEditorLocalization HoroAssetIdentity
        HoroFoundation HoroInput HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal
        HoroThirdPartyImGui nlohmann_json)

    set(source_close_presentation)
    if(TARGET HoroEditorSourceDocumentCloseModalInternal)
        set(source_close_presentation HoroEditorSourceDocumentCloseModalInternal)
        horo_verify_isolated_links(HoroEditorSourceDocumentCloseModalInternal
            HoroEditorSourceSnapshots HoroWorkspaceCommandContracts
            HoroEditorModalHost HoroEditorGuiContext HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme
            HoroEditorIcons HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
            HoroEditorServiceErrorsInternal HoroEditorDataBus HoroEditorLocalization HoroAssetIdentity HoroFoundation
            HoroInput HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
    endif()

    add_custom_target(HoroEditorModals DEPENDS
        HoroEditorModalHost HoroEditorBuildReleaseModalSessionInternal HoroEditorPrefabCreationModalInternal
        HoroEditorSaveLoadManagerModalInternal HoroEditorSceneConflictCompareModalInternal
        ${presentations} ${source_close_presentation})
endfunction()
