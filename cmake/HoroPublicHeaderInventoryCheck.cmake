cmake_minimum_required(VERSION 3.25)

include("${CMAKE_CURRENT_LIST_DIR}/HoroTargetBoundaries.cmake")
horo_public_header_inventory_is_current(inventory_current)
if(NOT inventory_current)
    include("${HORO_HEADER_OWNERSHIP_REGISTRY}")
endif()
file(CONFIGURE OUTPUT "${HORO_HEADER_INVENTORY_STAMP}" CONTENT "valid\n" @ONLY)
