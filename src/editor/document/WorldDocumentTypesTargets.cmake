add_library(HoroEditorWorldDocumentTypes STATIC editor/document/WorldDocumentErrors.cpp)
add_library(HoroEngine::EditorWorldDocumentTypes ALIAS HoroEditorWorldDocumentTypes)
target_compile_features(HoroEditorWorldDocumentTypes PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldDocumentTypes PUBLIC
    HoroEngine::WorldPartitionModel HoroEngine::FoundationCore HoroEngine::AssetIdentity)

set(_horo_world_document_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-world-document-types")
foreach(header IN ITEMS
        editor/document/WorldLayerIntent.h
        editor/screens/workspace/viewport/WorldSourceToolCommand.h
        editor/screens/workspace/world/WorldWorkspacePresentation.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_world_document_headers}/${header}")
endforeach()
target_include_directories(HoroEditorWorldDocumentTypes INTERFACE "$<BUILD_INTERFACE:${_horo_world_document_headers}>")
