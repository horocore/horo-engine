add_library(HoroEditorInspectorRegistryInternal STATIC
    editor/screens/workspace/panels/inspector/add_component/AddComponentRegistry.cpp
    editor/screens/workspace/panels/inspector/add_component/BuiltinAddComponentDefinitions.cpp)
target_compile_features(HoroEditorInspectorRegistryInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInspectorRegistryInternal PUBLIC
    HoroEngine::Foundation HoroEngine::GameplayAuthoringModel HoroEngine::SceneSourceModel HoroEngine::PhysicsAuthoring)
set(_horo_inspector_registry_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-inspector-registry")
foreach(header
        editor/core/document/SceneComponentType.h
        editor/core/project_model/SceneObjectPresentation.h
        editor/screens/workspace/panels/inspector/add_component/AddComponentRegistry.h
        editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorDraft.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_inspector_registry_headers}/${header}")
endforeach()
target_include_directories(HoroEditorInspectorRegistryInternal INTERFACE "${_horo_inspector_registry_headers}")

if(HORO_BUILD_EDITOR_GUI)
    add_library(HoroEditorInspectorFieldsInternal INTERFACE)
    target_link_libraries(HoroEditorInspectorFieldsInternal INTERFACE
        HoroEditorPresentationContracts HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization
        HoroEngine::Foundation HoroEngine::PhysicsAuthoring HoroEngine::SceneAuthoring)
    set(_horo_inspector_fields_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-inspector-fields")
    foreach(header InspectorFieldSchema.h
            definitions/character/CharacterGeometryFields.h definitions/character/CharacterMovementFields.h
            definitions/physics/BoxColliderFields.h definitions/physics/CapsuleColliderFields.h
            definitions/physics/DistanceJointFields.h definitions/physics/PlaneColliderFields.h
            definitions/physics/RigidBodyFields.h definitions/physics/SphereColliderFields.h
            definitions/physics/TriggerVolumeFields.h definitions/scene/AudioListenerFields.h
            definitions/scene/AudioSourceFields.h definitions/scene/CameraFields.h definitions/scene/LightFields.h)
        set(path "editor/screens/workspace/panels/inspector/component_fields/${header}")
        horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${path}" "${_horo_inspector_fields_headers}/${path}")
    endforeach()
    target_include_directories(HoroEditorInspectorFieldsInternal INTERFACE "${_horo_inspector_fields_headers}")
endif()
