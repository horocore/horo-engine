add_library(HoroPrefab STATIC
        runtime/prefab/PrefabMetrics.cpp
        runtime/prefab/CookedPrefab.cpp
        runtime/prefab/CookedPrefabCodec.cpp
        runtime/prefab/PrefabErrors.cpp
        runtime/prefab/PrefabIdentity.cpp
        runtime/prefab/PrefabLimits.cpp
)
add_library(HoroEngine::Prefab ALIAS HoroPrefab)
target_compile_features(HoroPrefab PUBLIC cxx_std_20)
target_link_libraries(HoroPrefab PUBLIC HoroEngine::Foundation HoroEngine::AssetCatalog HoroEngine::GameplayAuthoringModel)
target_link_libraries(HoroPrefab PUBLIC HoroEngine::ProjectVersion)

# Inert source-model data; keeps Scene models independent from executable authoring services.
add_library(HoroPrefabOverrideModel INTERFACE)
add_library(HoroEngine::PrefabOverrideModel ALIAS HoroPrefabOverrideModel)
target_compile_features(HoroPrefabOverrideModel INTERFACE cxx_std_20)
target_link_libraries(HoroPrefabOverrideModel INTERFACE HoroEngine::Prefab HoroEngine::ProjectVersion)

add_library(HoroPrefabAuthoring STATIC
        runtime/prefab/PrefabAssetDependencyClosure.cpp
        runtime/prefab/PrefabDependencyGraph.cpp
        runtime/prefab/PrefabExpansionCache.cpp
        runtime/prefab/PrefabDiagnostics.cpp
        runtime/prefab/PrefabDebugSnapshot.cpp
        runtime/prefab/PrefabDocumentBehaviorComposition.cpp
        runtime/prefab/PrefabDocumentCanonical.cpp
        runtime/prefab/PrefabDocumentCanonicalInput.cpp
        runtime/prefab/PrefabDocumentOverrideLayers.cpp
        runtime/prefab/PrefabDocument.cpp
        runtime/prefab/PrefabHierarchyOverrides.cpp
        runtime/prefab/PrefabHierarchyResolution.cpp
        runtime/prefab/PrefabDocumentSerialization.cpp
        runtime/prefab/PrefabSceneIdentityRemap.cpp
        runtime/prefab/PrefabSourceResolver.cpp
        runtime/prefab/PrefabSourceOverrideLayers.cpp
        runtime/prefab/PrefabSourcePreflight.cpp
        runtime/prefab/PrefabValueSnapshot.cpp
        runtime/prefab/PrefabTemplateCook.cpp
)
add_library(HoroEngine::PrefabAuthoring ALIAS HoroPrefabAuthoring)
target_compile_features(HoroPrefabAuthoring PUBLIC cxx_std_20)
target_include_directories(HoroPrefabAuthoring PRIVATE ${PROJECT_SOURCE_DIR}/src/foundation/json)
target_link_libraries(HoroPrefabAuthoring PUBLIC HoroEngine::Prefab HoroEngine::ProjectVersion HoroEngine::PrefabOverrideModel HoroEngine::AssetCatalog
        PRIVATE nlohmann_json::nlohmann_json HoroJsonEncodingInternal)

target_sources(HoroPrefabAuthoring PRIVATE
    runtime/prefab/PrefabSourceValueOverrides.cpp
)

horo_add_prefab_override_targets()
