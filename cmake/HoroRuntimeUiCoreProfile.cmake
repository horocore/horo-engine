include(HoroUtf8procDependency)

set(horo_runtime_ui_core_fragments
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/PlatformFileApiPathTarget.cmake
    cmake/AssetRuntimeTargets.cmake
    cmake/SceneIdentityTargets.cmake
    foundation/time/DurationTargets.cmake
    runtime/ui/AccessibilityTargets.cmake
    runtime/ui/CaptionTargets.cmake
    runtime/ui/SceneContractTargets.cmake
    runtime/ui/CoreTargets.cmake)
set(horo_runtime_ui_core_dependencies
    HoroSceneIdentity HoroFoundation HoroAssetRuntime HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity
    HoroCaptionTransport HoroUiSceneContracts HoroUiAccessibilityTypes HoroUiPaintResources nlohmann_json utf8proc)
