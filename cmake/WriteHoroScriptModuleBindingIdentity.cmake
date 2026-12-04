cmake_minimum_required(VERSION 3.25)

file(STRINGS "${INPUT_MANIFEST}" inputs)
set(source_identity "horo.module-binding-source.v1\n")
foreach(input IN LISTS inputs)
    file(SHA256 "${SOURCE_ROOT}/${input}" hash)
    string(APPEND source_identity "${input}:${hash}\n")
endforeach()
string(SHA256 binding_sha "${source_identity}")
file(CONFIGURE OUTPUT "${OUTPUT_HEADER}"
    CONTENT "#pragma once\n#define HORO_SCRIPT_MODULE_BINDING_SHA256 \"@binding_sha@\"\n" @ONLY)
