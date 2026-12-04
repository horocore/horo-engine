add_library(HoroPackagePublisherEvidence STATIC
    "${CMAKE_CURRENT_LIST_DIR}/PackagePublisherEvidence.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/PackagePublisherVerificationErrors.cpp")
add_library(HoroEngine::PackagePublisherEvidence ALIAS HoroPackagePublisherEvidence)
target_compile_features(HoroPackagePublisherEvidence PUBLIC cxx_std_20)
target_link_libraries(HoroPackagePublisherEvidence PUBLIC HoroEngine::FoundationCore)
