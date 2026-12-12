add_library(HoroEditorPhysicsMaterialInternal STATIC editor/physics/material/PhysicsMaterialEditSession.cpp)
target_compile_features(HoroEditorPhysicsMaterialInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPhysicsMaterialInternal PUBLIC HoroEngine::PhysicsAuthoring)
set(_horo_material_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-physics-material")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/physics/material/PhysicsMaterialEditSession.h"
    "${_horo_material_headers}/PhysicsMaterialEditSession.h")
target_include_directories(HoroEditorPhysicsMaterialInternal INTERFACE "$<BUILD_INTERFACE:${_horo_material_headers}>")
