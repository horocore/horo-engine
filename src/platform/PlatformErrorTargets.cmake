add_library(HoroPlatformErrors STATIC "${CMAKE_CURRENT_LIST_DIR}/PlatformErrors.cpp")
add_library(HoroEngine::PlatformErrors ALIAS HoroPlatformErrors)
target_compile_features(HoroPlatformErrors PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformErrors PUBLIC HoroEngine::Foundation)
