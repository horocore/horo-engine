add_library(HoroEditorDataBus STATIC
    editor/core/workspace/EditorDataBus.cpp
    editor/core/workspace/EditorSurfaceEventContext.cpp)
add_library(HoroEngine::EditorDataBus ALIAS HoroEditorDataBus)
target_compile_features(HoroEditorDataBus PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDataBus PUBLIC HoroEngine::FoundationCore)

add_library(HoroEditorEngineEventBridge STATIC editor/core/workspace/EditorEngineEventBridge.cpp)
add_library(HoroEngine::EditorEngineEventBridge ALIAS HoroEditorEngineEventBridge)
target_compile_features(HoroEditorEngineEventBridge PUBLIC cxx_std_20)
target_link_libraries(HoroEditorEngineEventBridge PUBLIC HoroEngine::EditorDataBus HoroEngine::Foundation)
