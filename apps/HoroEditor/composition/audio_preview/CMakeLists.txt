add_library(HoroEditorAudioPreviewInternal STATIC EXCLUDE_FROM_ALL
    EditorAudioPreviewHost.cpp
    EditorAudioPreviewDecode.cpp
    EditorAudioPreviewPreparation.cpp)
target_compile_features(HoroEditorAudioPreviewInternal PUBLIC cxx_std_20)

set(preview_headers "${CMAKE_CURRENT_BINARY_DIR}/include")
foreach(header IN ITEMS EditorAudioPreviewHost.h EditorAudioPreviewPreparation.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${preview_headers}/${header}")
endforeach()
target_include_directories(HoroEditorAudioPreviewInternal PUBLIC "$<BUILD_INTERFACE:${preview_headers}>")
target_link_libraries(HoroEditorAudioPreviewInternal
    PUBLIC HoroEngine::EditorAudioPreview HoroAudioFrontendComposition
    PRIVATE HoroEngine::AudioImport HoroEngine::AudioNull)

if(TARGET HoroAudioSdl3)
    add_library(HoroEditorMicrophoneMonitorInternal STATIC EXCLUDE_FROM_ALL EditorMicrophoneMonitor.cpp)
    target_compile_features(HoroEditorMicrophoneMonitorInternal PUBLIC cxx_std_20)
    set(monitor_headers "${CMAKE_CURRENT_BINARY_DIR}/monitor_include")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/EditorMicrophoneMonitor.h"
        "${monitor_headers}/EditorMicrophoneMonitor.h")
    target_include_directories(HoroEditorMicrophoneMonitorInternal PUBLIC "$<BUILD_INTERFACE:${monitor_headers}>")
    target_link_libraries(HoroEditorMicrophoneMonitorInternal
        PUBLIC HoroEditorPresentationContracts HoroEngine::AudioApi HoroEngine::Foundation
        PRIVATE HoroEditorAudioPreviewInternal HoroEngine::AudioSdl3)
endif()
