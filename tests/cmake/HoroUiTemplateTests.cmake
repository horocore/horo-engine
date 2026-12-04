add_executable(HoroUiTemplateGraphTests unit/ui_templates/UiTemplateDependencyGraphTests.cpp)
target_link_libraries(HoroUiTemplateGraphTests PRIVATE HoroEngine::UiTemplateGraph)
horo_register_catch_test(HoroUiTemplateGraphTests LABELS "unit;runtime_ui;template;headless")

add_executable(HoroUiTemplateInstancesTests
    unit/ui_templates/UiTemplateModelTests.cpp
    unit/ui_templates/UiTemplateExpansionTests.cpp
    unit/ui_templates/UiTemplateDocumentOwnerTests.cpp
    unit/ui_templates/UiTemplateArtifactTests.cpp
    unit/ui_templates/UiTemplateRecordCodecTests.cpp)
target_link_libraries(HoroUiTemplateInstancesTests PRIVATE HoroEngine::UiTemplateInstances nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroUiTemplateInstancesTests LABELS "unit;runtime_ui;template;headless")
