add_library(HoroReleaseVerification STATIC
    application/release/DistributionModel.cpp
    application/release/ReleaseArtifactManifest.cpp
    application/release/ReleaseCandidateVerification.cpp
    application/release/ReleaseArtifactVerification.cpp
    application/release/ReleaseChecksums.cpp
    application/release/ReleaseErrors.cpp
    application/release/ReleaseJobTracker.cpp
    application/release/ReleaseProfile.cpp
    application/release/ReleasePreflight.cpp
    application/release/ReleaseVersion.cpp)
add_library(HoroEngine::ReleaseVerification ALIAS HoroReleaseVerification)
target_compile_features(HoroReleaseVerification PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseVerification PUBLIC HoroEngine::Foundation HoroEngine::ProjectVersion
    PRIVATE nlohmann_json::nlohmann_json)
