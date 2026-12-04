add_library(HoroProjectMigrationCore STATIC
    application/project_migration/ProjectMigrationRegistry.cpp
    application/project_migration/ProjectMigrationExecution.cpp)
add_library(HoroEngine::ProjectMigrationCore ALIAS HoroProjectMigrationCore)
target_compile_features(HoroProjectMigrationCore PUBLIC cxx_std_20)
target_link_libraries(HoroProjectMigrationCore
    PUBLIC HoroEngine::ProjectCompatibility HoroEngine::Foundation
    PRIVATE HoroProjectErrorContractsInternal HoroEngine::SecureMemory HoroEngine::SecurityCore)
