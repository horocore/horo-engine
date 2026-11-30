add_library(HoroInputPresentation STATIC
    "${PROJECT_SOURCE_DIR}/src/runtime/input/InputPresentation.cpp")
add_library(HoroEngine::InputPresentation ALIAS HoroInputPresentation)
target_compile_features(HoroInputPresentation PUBLIC cxx_std_20)
