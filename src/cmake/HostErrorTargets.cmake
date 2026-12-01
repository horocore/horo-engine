add_library(HoroHostErrors STATIC hosts/ErrorTranslation.cpp)
add_library(HoroEngine::HostErrors ALIAS HoroHostErrors)
target_compile_features(HoroHostErrors PUBLIC cxx_std_20)
target_link_libraries(HoroHostErrors PUBLIC HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)
