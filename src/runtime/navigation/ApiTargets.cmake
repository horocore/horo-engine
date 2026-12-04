include("${CMAKE_CURRENT_LIST_DIR}/AuthoringTargets.cmake")

add_library(HoroNavigationApi STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/NavMeshData.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationBakeFingerprint.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationBakeInput.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationBakeInputSnapshot.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationCapabilities.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationLinkValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationLinkValidationSnapshot.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationLinkBoundaryAnchors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationOutcomes.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationProjectProfiles.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationTileDependencies.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationTileArtifact.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationTileSetCodec.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NavigationTileSetProfileCodec.cpp
)
add_library(HoroEngine::NavigationApi ALIAS HoroNavigationApi)
target_compile_features(HoroNavigationApi PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationApi PUBLIC HoroEngine::Foundation HoroEngine::NavigationAuthoringModel)
