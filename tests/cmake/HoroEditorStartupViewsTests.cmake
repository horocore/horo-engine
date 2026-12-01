add_executable(HoroEditorWelcomeProjectListTests unit/editor/WelcomeProjectListTests.cpp)
add_executable(HoroEditorStartupViewsTests unit/editor/StartupViewPresentationTests.cpp)

foreach(target IN ITEMS HoroEditorWelcomeProjectListTests HoroEditorStartupViewsTests)
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(${target} PRIVATE HoroEditorStartupViewsInternal HoroEngine::EditorTheme
        HoroEngine::EditorSettings HoroEngine::EditorDataBus HoroEngine::Input)
    add_dependencies(${target} HoroEditorGuiContextPublicHeaderConsumer HoroEditorStartupViewModelPublicHeaderConsumer)
    horo_register_catch_test(${target} LABELS "native;editor;headless")
endforeach()

add_executable(HoroProjectCreationViewPresentationTests unit/editor/ProjectCreationViewPresentationTests.cpp)
target_include_directories(HoroProjectCreationViewPresentationTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(HoroProjectCreationViewPresentationTests PRIVATE HoroEditorProjectCreationViewInternal
    HoroEngine::EditorSettings HoroEngine::EditorDataBus)
horo_register_catch_test(HoroProjectCreationViewPresentationTests LABELS "native;editor;headless")

if(HORO_ISOLATED_BUILD_MODULE)
    include(cmake/HoroEditorProjectCreationControllerTests.cmake)
endif()
