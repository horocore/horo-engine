target_sources(HoroPCGPublicHeaderConsumer PRIVATE support/PCGNodeCatalogPublicHeaderConsumer.cpp)

add_executable(HoroPCGTests
        support/AllocationProbe.cpp
        unit/runtime/pcg/PCGNodeCatalogTests.cpp
        unit/runtime/pcg/PCGPointTransformationTests.cpp
        unit/runtime/pcg/PCGPointNoiseTests.cpp
        unit/runtime/pcg/PCGPointGenerationSettingsTests.cpp
        unit/runtime/pcg/PCGPointGenerationTests.cpp
        unit/runtime/pcg/PCGPointFilteringTests.cpp
        unit/runtime/pcg/PCGPointFilterCodecTests.cpp
        unit/runtime/pcg/PCGCpuEvaluatorTests.cpp
        unit/runtime/pcg/PCGCookedPlanTests.cpp
        unit/runtime/pcg/PCGPointCloudWorkspaceTests.cpp
        unit/runtime/pcg/PCGGraphAssetTests.cpp
        unit/runtime/pcg/PCGGraphValidationTests.cpp
        unit/runtime/pcg/PCGGenerationPlanTests.cpp
        unit/runtime/pcg/PCGIdentityTests.cpp
        unit/runtime/pcg/PCGPointSchemaTests.cpp
        unit/runtime/pcg/PCGProvenanceTests.cpp
        unit/runtime/pcg/PCGSpatialSnapshotTests.cpp
        unit/runtime/pcg/PCGRegistryTests.cpp
        unit/runtime/pcg/PCGAsyncOperationTests.cpp
)
target_compile_features(HoroPCGTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGTests PRIVATE HoroEngine::PCG)
target_include_directories(HoroPCGTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/pcg/api)
horo_register_catch_test(HoroPCGTests LABELS "unit;pcg;headless")

add_executable(HoroPCGDocumentTests
        unit/editor/PCGGraphDocumentSaveTests.cpp
        unit/editor/PCGGraphAuthoringTests.cpp
        unit/editor/PCGGraphDocumentTests.cpp
        unit/editor/PCGGraphDocumentServiceTests.cpp
        unit/editor/PCGPreviewSessionTests.cpp)
target_compile_features(HoroPCGDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGDocumentTests PRIVATE
    HoroEngine::EditorPCGDocumentSessions HoroEngine::EditorSourceDocuments HoroEngine::PlatformFileStorage
    HoroEngine::ProjectMutationGuard)
add_dependencies(HoroPCGDocumentTests
    HoroAssetSourceTypesPublicHeaderConsumer HoroEditorDocumentRecoveryRecordPublicHeaderConsumer
    HoroEditorPCGDocumentPublicHeaderConsumer HoroEditorPCGDocumentSessionsPublicHeaderConsumer)
horo_register_catch_test(HoroPCGDocumentTests LABELS "unit;editor;pcg;headless;sonar-coverage;ci-windows")

add_executable(HoroPCGWorkspaceModelTests unit/editor/PCGWorkspaceModelTests.cpp)
target_link_libraries(HoroPCGWorkspaceModelTests PRIVATE HoroEditorPCGWorkspaceModelInternal)
horo_register_catch_test(HoroPCGWorkspaceModelTests LABELS "unit;editor;pcg;headless;ci-windows;sonar-coverage"
    WINDOWS_FOCUSED_OWNER HoroEditorPCGWorkspaceModelInternal LINUX_FOCUSED)

if(TARGET HoroEditorPCGPreviewPresentationInternal)
    add_executable(HoroPCGPreviewTests unit/editor/PCGPreviewPresentationTests.cpp)
    target_include_directories(HoroPCGPreviewTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/helpers" "${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/pcg")
    target_link_libraries(HoroPCGPreviewTests PRIVATE
        HoroEditorPCGPreviewPresentationInternal HoroEditorPCGPreviewSandboxInternal
        HoroEngine::EditorPCGDocumentSessions HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroPCGPreviewTests LABELS "unit;editor;pcg;headless;native;sonar-coverage")
endif()

add_executable(HoroPCGDocumentPublicHeaderConsumer support/PCGDocumentPublicHeaderConsumer.cpp)
target_compile_features(HoroPCGDocumentPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPCGDocumentPublicHeaderConsumer PRIVATE HoroEngine::EditorPCGDocumentSessions)
add_test(NAME HoroPCGDocumentPublicHeaderConsumer COMMAND HoroPCGDocumentPublicHeaderConsumer)
set_tests_properties(HoroPCGDocumentPublicHeaderConsumer PROPERTIES LABELS "unit;editor;pcg;headless;public_headers;ci-windows")
