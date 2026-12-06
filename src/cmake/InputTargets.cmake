include("${CMAKE_CURRENT_LIST_DIR}/InputActionSources.cmake")
add_library(HoroInput STATIC runtime/input/RawInputCollector.cpp ${HORO_INPUT_ACTION_SOURCES})
add_library(HoroEngine::Input ALIAS HoroInput)
target_compile_features(HoroInput PUBLIC cxx_std_20)
target_include_directories(HoroInput PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroInput PUBLIC HoroEngine::FoundationCore HoroEngine::InputPresentation
    PRIVATE nlohmann_json::nlohmann_json)
