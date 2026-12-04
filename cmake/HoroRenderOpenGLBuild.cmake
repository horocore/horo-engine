include(HoroRenderBuildProfile)
include(HoroRendererCoreDependencies)
horo_populate_renderer_opengl()
horo_add_native_renderer_profile(HoroRenderOpenGL runtime/renderer/modules/opengl/Targets.cmake
    cmake/HoroRenderOpenGLTests.cmake
    FRONTEND_TESTS
    DEPENDENCIES HoroThirdPartyGlad OpenGL::GL OpenGL::OpenGL OpenGL::GLX)
