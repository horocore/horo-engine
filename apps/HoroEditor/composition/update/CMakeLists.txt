add_library(HoroEditorUpdateHostInternal STATIC EXCLUDE_FROM_ALL
    ConfiguredEditorUpdateBackend.cpp
    ConfiguredEditorUpdateManifestSource.cpp)
target_compile_features(HoroEditorUpdateHostInternal PUBLIC cxx_std_20)

set(update_host_headers "${CMAKE_CURRENT_BINARY_DIR}/include")
foreach(header IN ITEMS ConfiguredEditorUpdateBackend.h ConfiguredEditorUpdateManifestSource.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${update_host_headers}/${header}")
endforeach()
target_include_directories(HoroEditorUpdateHostInternal PUBLIC "$<BUILD_INTERFACE:${update_host_headers}>")
target_link_libraries(HoroEditorUpdateHostInternal
    PUBLIC HoroEditorUpdateSessionInternal HoroEngine::UpdateDiscovery HoroEngine::UpdateDownload
    PRIVATE CURL::libcurl)
