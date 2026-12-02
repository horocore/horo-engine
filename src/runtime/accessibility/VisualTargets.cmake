add_library(HoroVisualAccessibility STATIC
    "${CMAKE_CURRENT_LIST_DIR}/VisualAccessibility.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/VisualAccessibilitySettings.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/VisualSafetySettings.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Contrast.cpp")
add_library(HoroEngine::VisualAccessibility ALIAS HoroVisualAccessibility)
target_compile_features(HoroVisualAccessibility PUBLIC cxx_std_20)
target_link_libraries(HoroVisualAccessibility PUBLIC HoroEngine::Foundation)
