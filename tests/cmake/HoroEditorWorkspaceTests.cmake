add_executable(HoroWorkspaceLayoutTests
        unit/editor/WorkspaceLayoutTests.cpp
)
target_compile_features(HoroWorkspaceLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroWorkspaceLayoutTests PRIVATE HoroEngine::EditorWorkspaceLayoutModel)
add_dependencies(HoroWorkspaceLayoutTests HoroEditorWorkspaceLayoutModelPublicHeaderConsumer)

add_executable(HoroActivityBarLayoutTests
        unit/editor/ActivityBarLayoutTests.cpp
)
target_compile_features(HoroActivityBarLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroActivityBarLayoutTests PRIVATE HoroEngine::EditorWorkspaceLayoutModel)

add_executable(HoroEditorSelectionModelTests
        unit/editor/EditorSelectionModelTests.cpp
)
target_compile_features(HoroEditorSelectionModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorSelectionModelTests PRIVATE HoroEditorSelectionStateInternal)

add_executable(HoroEditorViewportModelTests
        unit/editor/EditorViewportModelTests.cpp
)
target_compile_features(HoroEditorViewportModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorViewportModelTests PRIVATE HoroEditorViewportStateInternal)

add_executable(HoroWorkspaceDockRoutingTests unit/editor/WorkspaceDockRoutingTests.cpp)
target_link_libraries(HoroWorkspaceDockRoutingTests PRIVATE HoroEditorWorkspaceDockRoutingInternal)
add_dependencies(HoroWorkspaceDockRoutingTests HoroWorkspaceCommandContractsPublicHeaderConsumer)
horo_register_catch_test(HoroWorkspaceDockRoutingTests LABELS "unit;editor;workspace;headless")

if(HORO_ISOLATED_BUILD_MODULE)
    foreach(test_target HoroWorkspaceLayoutTests HoroActivityBarLayoutTests
            HoroEditorSelectionModelTests HoroEditorViewportModelTests)
        horo_register_catch_test(${test_target} LABELS "unit;editor;workspace;headless")
    endforeach()
endif()
