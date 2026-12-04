add_library(HoroPackageResolution STATIC
    packages/resolver/PackageDependencyResolver.cpp
    packages/resolver/PackageLockfile.cpp)
add_library(HoroEngine::PackageResolution ALIAS HoroPackageResolution)
target_compile_features(HoroPackageResolution PUBLIC cxx_std_20)
target_link_libraries(HoroPackageResolution PUBLIC HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)
