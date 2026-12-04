add_library(HoroVfxSimulationData STATIC "${CMAKE_CURRENT_LIST_DIR}/ParticleSimulationData.cpp")
add_library(HoroEngine::VfxSimulationData ALIAS HoroVfxSimulationData)
target_compile_features(HoroVfxSimulationData PUBLIC cxx_std_20)
target_link_libraries(HoroVfxSimulationData PUBLIC HoroEngine::Foundation)
