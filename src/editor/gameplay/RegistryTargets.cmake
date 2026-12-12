# Only inert field descriptors cross into the inspector. Module loaders stay in the registry.
add_library(HoroEditorReplicationInspectorInternal INTERFACE)
target_link_libraries(HoroEditorReplicationInspectorInternal INTERFACE HoroEngine::NetworkProjectPolicy)
set(_horo_replication_inspector_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/replication-inspector")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ReplicationInspectorProjection.h"
    "${_horo_replication_inspector_headers}/editor/gameplay/ReplicationInspectorProjection.h")
target_include_directories(HoroEditorReplicationInspectorInternal INTERFACE "$<BUILD_INTERFACE:${_horo_replication_inspector_headers}>")

add_library(HoroEditorProjectGameplayRegistryInternal STATIC
    editor/gameplay/ProjectGameplayRegistry.cpp
    editor/gameplay/ProjectGameplayRegistryReplication.cpp
    editor/gameplay/ProjectGameplayRegistrySave.cpp)
target_compile_features(HoroEditorProjectGameplayRegistryInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorProjectGameplayRegistryInternal
    PUBLIC HoroEditorReplicationInspectorInternal HoroEngine::GameplayAuthoringModel HoroEngine::GameplayRuntime HoroEngine::GameplayModuleHost
        HoroEngine::GameplayLua HoroEngine::NetworkApi
    PRIVATE HoroEngine::AI HoroEngine::AssetSourcePublication HoroEngine::ProjectNetworkSettings
        HoroEngine::SaveApi nlohmann_json::nlohmann_json)

set(_horo_gameplay_registry_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-gameplay-registry")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ProjectGameplayRegistry.h"
    "${_horo_gameplay_registry_headers}/editor/gameplay/ProjectGameplayRegistry.h")
target_include_directories(HoroEditorProjectGameplayRegistryInternal INTERFACE "${_horo_gameplay_registry_headers}")
