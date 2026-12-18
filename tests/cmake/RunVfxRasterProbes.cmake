# Run from a configured Linux build with EGL, glslang, SPIRV-Cross, pytest, ModernGL and Python vulkan.
cmake_minimum_required(VERSION 3.25)
find_program(glslang NAMES glslangValidator REQUIRED)
find_program(cross NAMES spirv-cross REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(probes "${CMAKE_CURRENT_LIST_DIR}/../integration/renderer")
set(shader "${CMAKE_CURRENT_LIST_DIR}/../../assets/shaders/runtime/vfx_instanced.hlsl")
set(output "${CMAKE_CURRENT_BINARY_DIR}/vfx-raster")
file(MAKE_DIRECTORY "${output}")
execute_process(COMMAND "${CMAKE_COMMAND}" --build . --target HoroVfxRasterInputs COMMAND_ERROR_IS_FATAL ANY)
find_program(raster_inputs NAMES HoroVfxRasterInputs PATHS "${CMAKE_CURRENT_BINARY_DIR}/bin"
             "${CMAKE_CURRENT_BINARY_DIR}/tests" NO_DEFAULT_PATH REQUIRED)
execute_process(COMMAND "${raster_inputs}"
                OUTPUT_FILE "${output}/inputs.txt" COMMAND_ERROR_IS_FATAL ANY)
function(compile_stage name stage entry define)
    execute_process(COMMAND "${glslang}" -D -V -S "${stage}" -e "${entry}" "-D${define}"
                    "${shader}" -o "${output}/${name}.spv" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${cross}" "${output}/${name}.spv" --version 450
                    OUTPUT_FILE "${output}/${name}.glsl" COMMAND_ERROR_IS_FATAL ANY)
endfunction()
compile_stage(mesh vert VSMain HORO_VFX_PLANAR_ATLAS=0)
compile_stage(atlas vert VSMain HORO_VFX_PLANAR_ATLAS=1)
compile_stage(color frag PSMain HORO_VFX_MASKED=0)
compile_stage(mask frag PSMain HORO_VFX_MASKED=1)
get_filename_component(runtime "${shader}" DIRECTORY)
function(compile_particle name source stage entry)
    execute_process(COMMAND "${glslang}" -D -V -S "${stage}" -e "${entry}"
                    "${runtime}/${source}.hlsl" -o "${output}/${name}.spv" COMMAND_ERROR_IS_FATAL ANY)
endfunction()
compile_particle(sort vfx_gpu_sort comp VfxGpuSortMain)
compile_particle(ordered vfx_gpu_ordered_draw vert VfxGpuOrderedVSMain)
compile_particle(direct vfx_gpu_draw vert VfxGpuVSMain)
compile_particle(particle vfx_gpu_draw frag VfxGpuPSMain)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "HORO_RASTER_DIR=${output}"
                "${Python3_EXECUTABLE}" -m pytest -q -rs -s --junitxml "${output}/results.xml" "${probes}/test_vfx_raster.py" "${probes}/test_vfx_vulkan_raster.py"
                COMMAND_ERROR_IS_FATAL ANY)
