add_library(HoroEditorMenuPlatformInternal STATIC editor/menu/EditorMenuPlatform.cpp)
target_compile_features(HoroEditorMenuPlatformInternal PRIVATE cxx_std_20)
target_link_libraries(HoroEditorMenuPlatformInternal
    PUBLIC HoroEngine::EditorMenuModel
    PRIVATE HoroEngine::Foundation HoroEngine::PlatformDesktop)

if(APPLE)
    set(menu_source editor/menu/macos/EditorMenuPlatformMac.mm)
    set_source_files_properties(${menu_source} PROPERTIES LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++")
    target_sources(HoroEditorMenuPlatformInternal PRIVATE ${menu_source})
    target_link_libraries(HoroEditorMenuPlatformInternal PRIVATE HoroEngine::EditorLocalization "-framework AppKit")
    unset(menu_source)
endif()
