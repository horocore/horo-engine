include(editor/project_model/CreationControllerTargets.cmake)
add_library(HoroEditorProjectMetadataInternal STATIC editor/project_model/ProjectMetadata.cpp)
target_compile_features(HoroEditorProjectMetadataInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorProjectMetadataInternal PUBLIC HoroEngine::ProjectCompatibility HoroEditorRendererAvailabilityInternal)

set(_horo_editor_project_metadata_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-project-metadata")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ProjectMetadata.h"
    "${_horo_editor_project_metadata_headers}/editor/project_model/ProjectMetadata.h")
target_include_directories(HoroEditorProjectMetadataInternal INTERFACE "${_horo_editor_project_metadata_headers}")

add_library(HoroEditorProjectIntegrity STATIC editor/project_model/ProjectIntegrityValidatorService.cpp)
add_library(HoroEngine::EditorProjectIntegrity ALIAS HoroEditorProjectIntegrity)
target_compile_features(HoroEditorProjectIntegrity PUBLIC cxx_std_20)
target_link_libraries(HoroEditorProjectIntegrity
    PUBLIC HoroEngine::Foundation
    PRIVATE HoroEngine::PlatformFileStorage HoroEditorServiceErrorsInternal)

add_library(HoroEditorProjectSessionIdentity INTERFACE)
add_library(HoroEngine::EditorProjectSessionIdentity ALIAS HoroEditorProjectSessionIdentity)
target_compile_features(HoroEditorProjectSessionIdentity INTERFACE cxx_std_20)

add_library(HoroEditorRouteContracts STATIC editor/project_model/GuiRoute.cpp)
add_library(HoroEngine::EditorRouteContracts ALIAS HoroEditorRouteContracts)
target_compile_features(HoroEditorRouteContracts PUBLIC cxx_std_20)
target_link_libraries(HoroEditorRouteContracts PUBLIC HoroEngine::EditorProjectSessionIdentity)

include(editor/project_model/StartupViewModelTargets.cmake)
add_library(HoroEditorRecentProjects STATIC editor/project_model/RecentProject.cpp)
add_library(HoroEngine::EditorRecentProjects ALIAS HoroEditorRecentProjects)
target_compile_features(HoroEditorRecentProjects PUBLIC cxx_std_20)
target_link_libraries(HoroEditorRecentProjects PUBLIC HoroEngine::ProjectCompatibility HoroEngine::EditorStartupViewModel)

add_library(HoroEditorWelcome STATIC editor/project_model/WelcomeController.cpp)
add_library(HoroEngine::EditorWelcome ALIAS HoroEditorWelcome)
target_compile_features(HoroEditorWelcome PUBLIC cxx_std_20)
target_include_directories(HoroEditorWelcome PRIVATE ${HORO_GENERATED_DIR})
target_link_libraries(HoroEditorWelcome
    PUBLIC HoroEngine::EditorRecentProjects HoroEngine::EditorRouteContracts
    PRIVATE HoroEngine::EditorSettingsStore HoroEngine::PlatformFileStorage nlohmann_json::nlohmann_json)
add_dependencies(HoroEditorWelcome HoroBuildInfo)

add_library(HoroEditorProjectOpen STATIC
    editor/project_model/ProjectOpenService.cpp
    editor/project_model/RecentProjectInspectionService.cpp)
add_library(HoroEngine::EditorProjectOpen ALIAS HoroEditorProjectOpen)
target_compile_features(HoroEditorProjectOpen PUBLIC cxx_std_20)
target_link_libraries(HoroEditorProjectOpen
    PUBLIC HoroEngine::ProjectMigrations HoroEngine::PlatformServicesAuthoring
        HoroEngine::ProjectSurfaceSettings HoroEngine::Foundation
        HoroEngine::EditorProjectSessionIdentity HoroEngine::EditorRecentProjects
    PRIVATE HoroEngine::ProjectCompatibility HoroEngine::AssetSourcePublication HoroEngine::EditorScenePersistence
        HoroEngine::PlatformFileStorage HoroEngine::ProjectMutationGuard
        HoroEditorProjectMetadataInternal HoroEditorServiceErrorsInternal nlohmann_json::nlohmann_json)

add_library(HoroEditorProjectCreation STATIC editor/project_model/ProjectCreationService.cpp)
add_library(HoroEngine::EditorProjectCreation ALIAS HoroEditorProjectCreation)
target_compile_features(HoroEditorProjectCreation PUBLIC cxx_std_20)
target_link_libraries(HoroEditorProjectCreation
    PUBLIC HoroEngine::Foundation HoroEngine::EditorProjectCreationController
    PRIVATE HoroEngine::ProjectCompatibility HoroEngine::EditorCollisionSettings HoroEngine::Input HoroEngine::SceneSource
        HoroEngine::PlatformFileStorage HoroEngine::PlatformServicesAuthoring HoroEngine::ProjectSurfaceSettings
        HoroEngine::SecureMemory HoroEngine::SecurityCore HoroEditorProjectMetadataInternal HoroEditorServiceErrorsInternal)
