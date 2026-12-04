add_library(HoroEditorInspectorPhysicsFieldsInternal INTERFACE)
target_link_libraries(HoroEditorInspectorPhysicsFieldsInternal INTERFACE
    HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization
    HoroEngine::Foundation HoroEngine::PhysicsModel)

set(_horo_physics_field_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-inspector-physics-fields")
foreach(header IN ITEMS InspectorFieldSchema.h InspectorAction.h
        definitions/physics/BoxColliderFields.h definitions/physics/CapsuleColliderFields.h
        definitions/physics/DistanceJointFields.h definitions/physics/PlaneColliderFields.h
        definitions/physics/RigidBodyFields.h definitions/physics/SphereColliderFields.h)
    set(path "editor/screens/workspace/panels/inspector/component_fields/${header}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${path}" "${_horo_physics_field_headers}/${path}")
endforeach()
target_include_directories(HoroEditorInspectorPhysicsFieldsInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_physics_field_headers}>")
