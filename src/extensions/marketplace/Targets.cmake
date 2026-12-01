add_library(HoroExtensionMarketplace STATIC EXCLUDE_FROM_ALL extensions/marketplace/ExtensionMarketplace.cpp)
add_library(HoroEngine::ExtensionMarketplace ALIAS HoroExtensionMarketplace)
target_compile_features(HoroExtensionMarketplace PUBLIC cxx_std_20)
target_link_libraries(HoroExtensionMarketplace
    PUBLIC HoroEngine::Foundation
    PRIVATE HoroEngine::Extensions nlohmann_json::nlohmann_json CURL::libcurl miniz)
