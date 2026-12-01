include(editor/screens/workspace/panels/viewport/CoreTargets.cmake)

if(HORO_BUILD_EDITOR_GUI)
    include(editor/screens/workspace/panels/viewport/visualizers/light/Targets.cmake)
    include(editor/screens/workspace/panels/viewport/gizmo/GeometryTargets.cmake)
    include(editor/screens/workspace/panels/viewport/gizmo/ControllerTargets.cmake)
    include(editor/screens/workspace/panels/viewport/interaction/InteractionTargets.cmake)
    include(editor/screens/workspace/panels/viewport/PresentationTargets.cmake)
endif()
