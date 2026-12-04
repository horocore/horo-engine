add_library(HoroUiTemplateGraph STATIC
    ui_templates/UiTemplateDependencyGraph.cpp
    ui_templates/UiTemplateErrors.cpp)
add_library(HoroEngine::UiTemplateGraph ALIAS HoroUiTemplateGraph)
target_compile_features(HoroUiTemplateGraph PUBLIC cxx_std_20)
target_link_libraries(HoroUiTemplateGraph PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::PackageResolution)

add_library(HoroUiTemplateInstances STATIC
    ui_templates/UiTemplateModel.cpp
    ui_templates/UiTemplateCatalog.cpp
    ui_templates/UiTemplateBudget.cpp
    ui_templates/UiTemplateExpansion.cpp
    ui_templates/UiTemplateParameterValidation.cpp
    ui_templates/UiTemplateDocumentOwner.cpp
    ui_templates/UiTemplateDocumentPublication.cpp
    ui_templates/UiTemplateDocumentProjection.cpp
    ui_templates/UiTemplateArtifact.cpp
    ui_templates/UiTemplateSource.cpp
    ui_templates/UiTemplateValueCodec.cpp
    ui_templates/UiTemplateStyleCodec.cpp
    ui_templates/UiTemplateLocalizationCodec.cpp
    ui_templates/UiTemplateBindingCodec.cpp
    ui_templates/UiTemplateRecordCodec.cpp
    ui_templates/UiTemplateRichCodec.cpp
    ui_templates/UiTemplateDocumentPersistence.cpp
    ui_templates/UiTemplateSchemaCodec.cpp)
add_library(HoroEngine::UiTemplateInstances ALIAS HoroUiTemplateInstances)
target_compile_features(HoroUiTemplateInstances PUBLIC cxx_std_20)
target_link_libraries(HoroUiTemplateInstances PUBLIC HoroEngine::UiTemplateGraph HoroEngine::RuntimeUiCore
    PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json)
