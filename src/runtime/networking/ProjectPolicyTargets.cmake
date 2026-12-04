include("${CMAKE_CURRENT_LIST_DIR}/PreviewPreferenceTargets.cmake")

add_library(HoroNetworkProjectPolicy STATIC
    "${CMAKE_CURRENT_LIST_DIR}/api/NetworkAddress.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NetworkErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NetworkProjectSettings.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NetworkProjectSettingsSchema.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NetworkProjectSettingsErrors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NetworkReplicationInventoryCodec.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/ReplicationDeclarationPolicy.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/ReplicationDescriptor.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/ReplicationDescriptorRegistry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/TransportCapabilities.cpp")
add_library(HoroEngine::NetworkProjectPolicy ALIAS HoroNetworkProjectPolicy)
target_compile_features(HoroNetworkProjectPolicy PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkProjectPolicy PUBLIC HoroEngine::Foundation HoroEngine::NetworkPreviewPreferences)
target_include_directories(HoroNetworkProjectPolicy PRIVATE $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)
