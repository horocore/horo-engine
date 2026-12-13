# Shell startup registers the built-in mesh import providers.
add_library(HoroBuiltinAssetImportersInternal INTERFACE)
set(_horo_builtin_importer_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/builtin-asset-importers")
set(_horo_obj_importer_header runtime/assets/importer/builtin/obj_mesh/ObjMeshImporter.h)
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_obj_importer_header}"
    "${_horo_builtin_importer_headers}/${_horo_obj_importer_header}")
target_include_directories(HoroBuiltinAssetImportersInternal INTERFACE "$<BUILD_INTERFACE:${_horo_builtin_importer_headers}>")
target_link_libraries(HoroBuiltinAssetImportersInternal INTERFACE HoroEngine::BuiltinMeshImporters)

add_library(HoroGuiScreenHost STATIC
    editor/screens/GuiScreenHost.cpp
    editor/screens/GuiScreenFixedDispatch.cpp
    editor/screens/NavigationErrors.cpp
    editor/screens/EditorPageFileStore.cpp
    editor/modals/extension_pages/EditorPageModal.cpp
    editor/modals/extension_pages/EditorPageThemeCapture.cpp)
add_library(HoroEngine::GuiScreenHost ALIAS HoroGuiScreenHost)
target_compile_features(HoroGuiScreenHost PUBLIC cxx_std_20)
target_link_libraries(HoroGuiScreenHost
    PUBLIC HoroEditorGuiContext HoroEngine::EditorLocalization HoroEngine::EditorMenuModel HoroEngine::EditorRouteContracts
        HoroEngine::EditorServiceRegistry HoroEngine::EditorStatusBarModel HoroEngine::EditorWorkspacePanelRegistry
        HoroEngine::ExtensionSchema HoroEngine::Foundation HoroEngine::RuntimeFrame
    PRIVATE HoroEngine::EditorAssetImportModal HoroEngine::AssetImporterCatalog HoroEngine::EditorAudioPreview
        HoroEngine::EditorCollisionSettings HoroEngine::EditorDesignSystem HoroEngine::EditorModalHost
        HoroEngine::EditorProjectCreation HoroEngine::EditorSettings HoroEngine::EditorTheme HoroEngine::EditorUiLayout
        HoroEngine::Extensions HoroEngine::ExtensionMarketplace HoroEngine::GameplayBuild HoroEngine::Input
        HoroPlatformErrors HoroEngine::PlatformFileStorage HoroEngine::ProjectAssetImportApplication HoroEngine::ProjectMutationGuard
        HoroEditorBuildReleasePresentationInternal HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
        HoroEditorInputActionsInternal HoroEditorMicrophoneControls HoroEditorRendererAvailabilityInternal
        HoroEditorSettingsPresentationInternal HoroEditorStatusBarInternal HoroEditorTerrainAssetFormatInternal
        HoroEditorUpdateSessionInternal HoroBuiltinAssetImportersInternal HoroScriptModuleHostInternal HoroThirdParty::ImGui)

# Screen implementations share typed navigation errors and production chrome with GUI qualification tests.
add_library(HoroGuiScreenHostSupportInternal INTERFACE)
set(_horo_screen_host_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-screen-host")
foreach(header IN ITEMS
    editor/screens/NavigationErrors.h
    editor/screens/LeaveConfirmationView.h
    editor/screens/EditorPageFileStore.h
    editor/modals/extension_pages/EditorPageModal.h
    editor/modals/extension_pages/EditorPageThemeCapture.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_screen_host_headers}/${header}")
endforeach()
target_include_directories(HoroGuiScreenHostSupportInternal INTERFACE "$<BUILD_INTERFACE:${_horo_screen_host_headers}>")
target_link_libraries(HoroGuiScreenHostSupportInternal INTERFACE HoroEngine::GuiScreenHost HoroEngine::Extensions
    HoroEngine::PlatformFileStorage HoroEditorSettingsPresentationInternal)

# The modal consumes the typed setup port independently of the product renderer.
add_library(HoroEditorXrSetupModalInternal STATIC
    editor/modals/xr_setup/XrSetupModal.cpp
    editor/modals/xr_setup/XrSetupObservationView.cpp)
target_compile_features(HoroEditorXrSetupModalInternal PUBLIC cxx_std_20)
set(_horo_xr_setup_modal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-xr-setup-modal")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/modals/xr_setup/XrSetupModal.h"
    "${_horo_xr_setup_modal_headers}/editor/modals/xr_setup/XrSetupModal.h")
target_include_directories(HoroEditorXrSetupModalInternal INTERFACE "$<BUILD_INTERFACE:${_horo_xr_setup_modal_headers}>")
target_link_libraries(HoroEditorXrSetupModalInternal
    PUBLIC HoroEditorGuiContext HoroEditorPlayXrHostInterface HoroEngine::EditorModalHost
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::XRRuntime)

# The executable supplies these exact adapters when its product services are available.
add_library(HoroEditorScreenProductAdaptersInternal STATIC
    editor/screens/GuiScreenHostGameplayRetirement.cpp
    editor/screens/GuiScreenHostXrSetup.cpp)
target_compile_features(HoroEditorScreenProductAdaptersInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorScreenProductAdaptersInternal
    PUBLIC HoroEngine::GuiScreenHost
    PRIVATE HoroEditorGuiContext HoroEditorPlaySaveRetirementInternal HoroEditorXrSetupModalInternal
        HoroEngine::EditorDesignSystem HoroEngine::EditorModalHost HoroEngine::EditorServiceRegistry
        HoroEngine::EditorUiLayout HoroEngine::GameplayModuleHost HoroEngine::XRRuntime)

set(_horo_screen_product_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-screen-product-adapters")
foreach(header IN ITEMS GuiScreenHostGameplayRetirement.h GuiScreenHostXrSetup.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_screen_product_headers}/editor/screens/${header}")
endforeach()
target_include_directories(HoroEditorScreenProductAdaptersInternal INTERFACE "$<BUILD_INTERFACE:${_horo_screen_product_headers}>")
