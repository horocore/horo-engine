include_guard(GLOBAL)

add_library(HoroMeshData INTERFACE)
add_library(HoroEngine::MeshData ALIAS HoroMeshData)
target_compile_features(HoroMeshData INTERFACE cxx_std_20)
target_link_libraries(HoroMeshData INTERFACE HoroEngine::Foundation)
set_target_properties(HoroMeshData PROPERTIES EXPORT_NAME MeshData)
