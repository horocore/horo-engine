# One-header host contract; never installed or exposed by RenderOpenGL.
add_library(HoroOpenGLHostAdmissionInternal INTERFACE)
target_compile_features(HoroOpenGLHostAdmissionInternal INTERFACE cxx_std_20)
target_include_directories(HoroOpenGLHostAdmissionInternal INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/opengl_host/include)

add_library(HoroRenderOpenGL STATIC
        runtime/renderer/modules/opengl/OpenGLBackendModule.cpp
        runtime/renderer/modules/opengl/OpenGLCommandFunctions.cpp
        runtime/renderer/modules/opengl/OpenGLShaderRealization.cpp
        runtime/renderer/modules/opengl/OpenGLPipelineRealization.cpp
        runtime/renderer/modules/opengl/OpenGLMaterialExecution.cpp
        runtime/renderer/modules/opengl/OpenGLSamplerRealization.cpp
        runtime/renderer/modules/opengl/OpenGLContextAdmission.cpp
        runtime/renderer/modules/opengl/OpenGLExecutionState.cpp
    runtime/renderer/modules/opengl/OpenGLExecutionAdapter.cpp
    runtime/renderer/modules/opengl/OpenGLGraphWorkloads.cpp
    runtime/renderer/modules/opengl/OpenGLVfxGraphWorkloads.cpp
        runtime/renderer/modules/opengl/OpenGLRenderBackend.cpp
        runtime/renderer/modules/opengl/OpenGLRenderBackendErrors.cpp
        runtime/renderer/modules/opengl/OpenGLRenderBackendResources.inl
        runtime/renderer/modules/opengl/OpenGLRenderBackendGraph.inl
)
add_library(HoroEngine::RenderOpenGL ALIAS HoroRenderOpenGL)

target_compile_features(HoroRenderOpenGL PUBLIC cxx_std_20)
target_compile_definitions(HoroRenderOpenGL PRIVATE GL_SILENCE_DEPRECATION)
target_link_libraries(HoroRenderOpenGL
        PUBLIC
        HoroEngine::RenderBackendRegistry
        PRIVATE
        HoroThirdParty::Glad
        OpenGL::GL
)
