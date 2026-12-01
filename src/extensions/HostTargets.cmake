add_library(HoroExtensions STATIC
        extensions/discovery/DiscoveryPaths.cpp
        extensions/discovery/DiscoveryPlan.cpp
        extensions/discovery/DiscoveryRootPolicy.cpp
        extensions/host/ExtensionManagerRecovery.cpp
        extensions/host/ExtensionManager.cpp
        extensions/host/ExtensionManagerRetirement.cpp
        extensions/host/ExtensionPlatformProviderCopy.cpp
        extensions/host/ExtensionRetirement.cpp
        extensions/host/EditorRegistrationRetirement.cpp
        extensions/host/EditorSurfaceContext.cpp
        extensions/host/EditorActivityAbiConversion.cpp
        extensions/host/EditorActivitySession.cpp
        extensions/host/EditorActivityAction.cpp
        extensions/host/EditorPageHost.cpp
        extensions/manifest/EditorViewportDefinition.cpp
        extensions/host/EditorViewportHost.cpp
        extensions/host/EditorViewportNativeSession.cpp
        extensions/host/EditorInspectorHost.cpp
        extensions/host/EditorInspectorNativeSession.cpp
        extensions/host/EditorInspectorAbiConversion.cpp
        extensions/host/EditorPageOperations.cpp
        extensions/host/EditorPageWork.cpp
        extensions/host/EditorPageAbiConversion.cpp
        extensions/host/EditorPageNativeOperations.cpp
        extensions/host/EditorPageNativeSession.cpp
        extensions/manifest/EditorPageDefinition.cpp
        extensions/manifest/EditorInspectorDefinition.cpp
        extensions/host/EditorSurfaceRegistry.cpp
        extensions/host/EditorSurfaceRegistryOperations.cpp
        extensions/host/EditorSurfaceRegistryRecovery.cpp
        extensions/host/EditorSurfaceRegistryPersistence.cpp
        extensions/host/EditorSurfaceRegistryInternal.h
        extensions/host/EditorCommandRegistry.cpp
        extensions/host/ExtensionActivationTransaction.cpp
        extensions/host/ExtensionModuleResolution.cpp
        extensions/host/ExtensionModuleSelection.cpp
        extensions/host/HeadlessExtensionHost.cpp
        extensions/host/ExtensionAbiValidation.cpp
        extensions/host/ExtensionAbiConformance.cpp
        extensions/registry/ApplicationCapabilityRegistry.cpp
        extensions/registry/ProcessObserverRegistry.cpp
        extensions/registry/BackendServiceRegistry.cpp
        extensions/registry/BackendOperationRegistry.cpp
        extensions/registry/BackendOperationRegistryInternal.h
        extensions/registry/BackendOperationValidation.h
        extensions/manifest/ExtensionManifestParser.cpp
        extensions/manifest/ExtensionManifestJson.cpp
        extensions/manifest/EditorSurfaceDescriptor.cpp
        extensions/script/ScriptValue.cpp
        extensions/script/ScriptValueValidation.cpp
        extensions/script/ScriptValueCodec.cpp
        extensions/script/ScriptValueCodecInternal.h
        extensions/script/ScriptValueWire.cpp
        extensions/script/ScriptInvocationInternal.cpp
        extensions/script/ScriptInvocationInternal.h
        extensions/script/ScriptInvocationRegistration.cpp
        extensions/script/ScriptInvocation.cpp
        extensions/script/ScriptCapabilityContext.cpp
        extensions/script/ScriptCapabilityContextInternal.h
        extensions/registry/ExtensionActivationState.cpp
        extensions/registry/EditorSurfaceContextErrors.cpp
        extensions/registry/EditorCommandErrors.cpp
        extensions/registry/ScriptInvocationErrors.cpp
        extensions/registry/ExtensionInventory.cpp
        extensions/capabilities/asset_pipeline_points/ExternalAssetImporter.cpp
        extensions/capabilities/asset_pipeline_points/ExtensionModuleLifetime.cpp
        extensions/capabilities/asset_pipeline_points/ExternalAssetImporterConversion.cpp
        extensions/capabilities/asset_cooker/AssetCookerErrors.cpp
        extensions/capabilities/asset_cooker/AssetCookerRegistry.cpp
        extensions/capabilities/project_validator/ProjectValidatorRegistry.cpp
        extensions/capabilities/pipeline_step/PipelineStepRegistry.cpp
        extensions/capabilities/toolchain_provider/ToolchainProviderRegistry.cpp
)

target_sources(HoroExtensions PRIVATE
        extensions/host/NativeExtensionServiceShape.cpp
        extensions/host/NativeExtensionServiceCalls.cpp
        extensions/host/NativeExtensionServicePublication.cpp
        extensions/host/NativeExtensionServiceAbi.cpp
        extensions/host/NativeExtensionScriptSession.cpp
        extensions/host/ExtensionReferenceConformance.cpp)

add_library(HoroEngine::Extensions ALIAS HoroExtensions)

target_compile_features(HoroExtensions PUBLIC cxx_std_20)
target_link_libraries(HoroExtensions
        PUBLIC HoroEngine::Foundation HoroEngine::ExtensionSchema HoroEngine::ExtensionEditorForms HoroEngine::ExtensionEditorIcons
               HoroEngine::PlatformDynamicLibrary HoroEngine::PlatformProcessContract HoroEngine::SecurityCore
               HoroEngine::AssetImporterCatalog HoroEngine::AssetCookCache
        PRIVATE HoroEngine::PlatformFileStorage nlohmann_json::nlohmann_json
)
