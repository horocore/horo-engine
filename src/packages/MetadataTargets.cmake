include("${CMAKE_CURRENT_LIST_DIR}/ResolutionTargets.cmake")

add_library(HoroPackages STATIC
        packages/cache/PackageCache.cpp
        packages/cache/PackageCachePublisherEnvelope.cpp
        packages/resolver/PackageMigration.cpp
        packages/resolver/PackageRequest.cpp
        packages/validation/PackagePath.cpp
        packages/validation/PackageArchive.cpp
        packages/validation/PackageFileManifest.cpp
        packages/validation/PackageValidationDetail.cpp
)
add_library(HoroEngine::Packages ALIAS HoroPackages)
target_compile_features(HoroPackages PUBLIC cxx_std_20)
target_link_libraries(HoroPackages PUBLIC HoroEngine::Foundation HoroEngine::SecurityEnvelope HoroEngine::PackageResolution
    PRIVATE utf8proc nlohmann_json::nlohmann_json miniz)
