cmake_minimum_required(VERSION 3.25)

# Use source-relative paths and the sorted inventory for checkout-independent material.
file(READ "${MATERIAL_FILE}" material)
file(STRINGS "${INPUTS_FILE}" inputs)
foreach(input IN LISTS inputs)
    file(SHA256 "${input}" digest)
    file(RELATIVE_PATH relative "${SOURCE_ROOT}" "${input}")
    string(APPEND material ";${relative}=${digest}")
endforeach()
string(SHA256 digest "${material}")
set(fingerprint "${digest}-${CONFIGURATION}")
file(CONFIGURE OUTPUT "${OUTPUT_HEADER}" CONTENT
    "#pragma once\n#define HORO_NAVIGATION_BUILD_FINGERPRINT \"@fingerprint@\"\n" @ONLY)
