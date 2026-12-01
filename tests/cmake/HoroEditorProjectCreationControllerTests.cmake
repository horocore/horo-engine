add_executable(HoroProjectCreationControllerTests unit/editor/ProjectCreationControllerTests.cpp)
target_link_libraries(HoroProjectCreationControllerTests PRIVATE
    HoroEngine::EditorProjectCreationController HoroEditorRendererAvailabilityInternal)
add_dependencies(HoroProjectCreationControllerTests HoroEditorProjectCreationControllerPublicHeaderConsumer)

add_executable(HoroRendererAvailabilityTests unit/editor/RendererAvailabilityTests.cpp)
target_link_libraries(HoroRendererAvailabilityTests PRIVATE HoroEditorRendererAvailabilityInternal)

if(HORO_ISOLATED_BUILD_MODULE)
    foreach(target IN ITEMS HoroProjectCreationControllerTests HoroRendererAvailabilityTests)
        horo_register_catch_test(${target} LABELS "native;editor;headless")
    endforeach()
endif()
