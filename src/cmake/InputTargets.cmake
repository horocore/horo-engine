add_library(HoroInput STATIC
        runtime/input/InputAccessibility.cpp
        runtime/input/InputAccessibilityRouter.cpp
        runtime/input/InputAccessibilityProfile.cpp
        runtime/input/InputGyroscope.cpp
        runtime/input/RawInputCollector.cpp
        runtime/input/Input.cpp
        runtime/input/InputBindingCapture.cpp
        runtime/input/InputCollection.cpp
        runtime/input/InputErrors.cpp
)
add_library(HoroEngine::Input ALIAS HoroInput)
target_compile_features(HoroInput PUBLIC cxx_std_20)
target_include_directories(HoroInput PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroInput PUBLIC HoroEngine::FoundationCore HoroEngine::InputPresentation
    PRIVATE nlohmann_json::nlohmann_json)
