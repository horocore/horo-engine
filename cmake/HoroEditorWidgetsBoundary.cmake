include_guard(GLOBAL)
include(HoroDependencyDirection)

function(horo_configure_editor_widgets_build)
    set(design_system_dependencies
        HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
        HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroFoundation
        HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal
        HoroThirdPartyImGui nlohmann_json)
    horo_verify_isolated_links(HoroEditorDesignSystem ${design_system_dependencies})
    horo_verify_isolated_links(HoroEditorUiTable
        HoroEditorTheme HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
    horo_verify_isolated_links(HoroEditorSequenceTimeline
        HoroEditorDesignSystem HoroEditorSequenceTimelineModel HoroCinematicSequenceAsset
        HoroAssetIdentity ${design_system_dependencies})
    horo_verify_isolated_links(HoroEditorSequenceDocumentViewInternal
        HoroWorkspaceCommandContracts HoroEditorLocalization HoroEditorSequenceTimeline
        HoroEditorDesignSystem HoroEditorSequenceTimelineModel HoroCinematicSequenceAsset
        HoroAssetIdentity ${design_system_dependencies})
    horo_verify_isolated_links(HoroEditorSnackbar
        HoroEditorDesignSystem HoroEditorGuiContext HoroAssetIdentity HoroEditorNotifications
        HoroEditorDataBus HoroHostErrors ${design_system_dependencies})
    horo_verify_isolated_links(HoroEditorStatusBarInternal
        HoroEditorStatusBarModel HoroEditorDesignSystem HoroEditorLocalization ${design_system_dependencies})
    horo_verify_isolated_links(HoroEditorThemeLiveReloadInternal
        HoroEditorTheme HoroEditorDataBus HoroFoundation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
    horo_verify_isolated_links(HoroEditorWorkspaceToolbarInternal
        HoroEditorPlayStateInternal HoroEditorDesignSystem HoroEditorLocalization ${design_system_dependencies})
    add_custom_target(HoroEditorWidgets
        DEPENDS HoroEditorDesignSystem HoroEditorUiTable HoroEditorSequenceTimeline HoroEditorSequenceDocumentViewInternal
            HoroEditorSnackbar HoroEditorStatusBarInternal HoroEditorThemeLiveReloadInternal
            HoroEditorAccessibilityContrastViewInternal HoroEditorWorkspaceToolbarInternal)
endfunction()
