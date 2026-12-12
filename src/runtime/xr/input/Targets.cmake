# Explicit host-composed XR/Input adapter; neither core module depends back on it.
add_library(HoroXRInputBindings STATIC ${CMAKE_CURRENT_LIST_DIR}/XRActionBindings.cpp ${CMAKE_CURRENT_LIST_DIR}/XRInputProjection.cpp)
add_library(HoroEngine::XRInputBindings ALIAS HoroXRInputBindings)
target_compile_features(HoroXRInputBindings PUBLIC cxx_std_20)
target_link_libraries(HoroXRInputBindings PUBLIC HoroEngine::XRCoreApi HoroEngine::Input)
