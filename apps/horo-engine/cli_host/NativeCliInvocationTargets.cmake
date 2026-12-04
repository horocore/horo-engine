find_package(Threads REQUIRED)

add_library(HoroNativeCliInvocationInternal STATIC
    "${CMAKE_CURRENT_LIST_DIR}/NativeCliAdmission.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/NativeCliInvocation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/CliHostInterrupts.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/CliHostProgressPump.cpp")
target_compile_features(HoroNativeCliInvocationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroNativeCliInvocationInternal PUBLIC HoroEngine::CliHost PRIVATE Threads::Threads)

set(_horo_cli_invocation_headers "${CMAKE_CURRENT_BINARY_DIR}/native_cli_invocation_headers")
foreach(header IN ITEMS NativeCliAdmission.h NativeCliInvocation.h CliHostProgressPump.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_cli_invocation_headers}/${header}")
endforeach()
target_include_directories(HoroNativeCliInvocationInternal PUBLIC "$<BUILD_INTERFACE:${_horo_cli_invocation_headers}>")
