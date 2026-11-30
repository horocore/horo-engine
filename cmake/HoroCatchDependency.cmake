include_guard(GLOBAL)
include(FetchContent)

if(BUILD_TESTING)
    set(HORO_CATCH2_REVISION "6ee0826dcae55ed1e06b2c5701981221e979e1e6")
    set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
    set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        Catch2
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/catch2-build"
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG "${HORO_CATCH2_REVISION}"
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
    # Ensure Catch2 sees the same C++ standard as the rest of the project.
    # Without this the library defaults to C++14 on AppleClang/MSVC and
    # misses StringMaker<std::string_view>, while tests built with cxx_std_20
    # expect it — linker error on macOS/Windows.
    if(TARGET Catch2)
        target_compile_features(Catch2 PRIVATE cxx_std_20)
    endif()
    if(TARGET Catch2WithMain)
        target_compile_features(Catch2WithMain PRIVATE cxx_std_20)
    endif()
endif()
