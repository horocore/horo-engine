add_executable(HoroOpenGLHostAdmissionInternalConsumer support/OpenGLHostAdmissionInternalConsumer.cpp)
target_link_libraries(HoroOpenGLHostAdmissionInternalConsumer PRIVATE HoroOpenGLHostAdmissionInternal)
add_test(NAME HoroOpenGLHostAdmissionInternalConsumer COMMAND HoroOpenGLHostAdmissionInternalConsumer)
set_tests_properties(HoroOpenGLHostAdmissionInternalConsumer PROPERTIES LABELS "unit;headless;sonar-coverage")
add_executable(HoroRenderOpenGLTests
        support/AllocationProbe.cpp
        unit/runtime/renderer/OpenGLRenderBackendTests.cpp
        unit/runtime/renderer/OpenGLCommandAdaptationTests.cpp
        unit/runtime/renderer/OpenGLShaderRealizationTests.cpp
        unit/runtime/renderer/OpenGLSamplerRealizationTests.cpp
        unit/runtime/renderer/OpenGLMaterialBindingTests.cpp
        unit/runtime/renderer/OpenGLRenderBackendQualificationTests.cpp
        unit/runtime/renderer/OpenGLRenderResourceTests.cpp
        unit/runtime/renderer/OpenGLRenderGraphTests.cpp
)

target_compile_features(HoroRenderOpenGLTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderOpenGLTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/opengl
        ${PROJECT_SOURCE_DIR}/src/runtime/renderer/frontend
        ${PROJECT_SOURCE_DIR}/tests/support
)
target_link_libraries(HoroRenderOpenGLTests
        PRIVATE
        HoroEngine::RenderFrontend
        HoroEngine::RenderOpenGL
        HoroOpenGLHostAdmissionInternal
)
if(TARGET HoroVfxApi)
    target_sources(HoroRenderOpenGLTests PRIVATE unit/runtime/renderer/OpenGLVfxDrawIntegrationTests.cpp)
    target_link_libraries(HoroRenderOpenGLTests PRIVATE HoroEngine::VfxApi)
endif()
horo_register_catch_test(HoroRenderOpenGLTests LABELS "native")
