include_guard(GLOBAL)
include(FetchContent)

# Portable package paths need Unicode normalization and full case folding.
set(HORO_UTF8PROC_REVISION "d7bf128df773c2a1a7242eb80e51e91a769fc985")
set(UTF8PROC_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(UTF8PROC_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    utf8proc
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/utf8proc-build"
    GIT_REPOSITORY https://github.com/JuliaStrings/utf8proc.git
    GIT_TAG "${HORO_UTF8PROC_REVISION}"
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(utf8proc)
