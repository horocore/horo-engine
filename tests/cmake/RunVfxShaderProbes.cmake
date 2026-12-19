# Optional developer probes. Run in a build directory with a Vulkan ICD and the Python vulkan package.
cmake_minimum_required(VERSION 3.25)
find_program(glslang NAMES glslangValidator REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(probes "${CMAKE_CURRENT_LIST_DIR}/../integration/renderer")
set(shaders "${CMAKE_CURRENT_LIST_DIR}/../../assets/shaders/runtime")
set(output "${CMAKE_CURRENT_BINARY_DIR}/vfx-probes")
file(MAKE_DIRECTORY "${output}")
foreach(shader IN ITEMS vfx_gpu_draw vfx_gpu_ordered_draw vfx_instanced)
    execute_process(COMMAND "${glslang}" -D -V -S comp -e Check "-I${shaders}"
                    "${probes}/${shader}_probe.hlsl" -o "${output}/${shader}.spv"
                    COMMAND_ERROR_IS_FATAL ANY)
endforeach()
execute_process(COMMAND "${glslang}" -D -V -S comp -e VfxGpuSortMain
                "${shaders}/vfx_gpu_sort.hlsl" -o "${output}/vfx_gpu_sort.spv"
                COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "HORO_VFX_PROBE_DIR=${output}"
                "${Python3_EXECUTABLE}" -m pytest -q -rs -s --junitxml "${output}/results.xml" "${probes}/test_vfx_gpu_sort.py"
                COMMAND_ERROR_IS_FATAL ANY)
