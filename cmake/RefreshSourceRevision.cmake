cmake_minimum_required(VERSION 3.25)

include("${CMAKE_CURRENT_LIST_DIR}/HoroSourceRevision.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroExtensionSdk.cmake")

horo_read_source_revision(HORO_SOURCE_REVISION "${HORO_SOURCE_ROOT}")
horo_write_source_revision_header("${HORO_SOURCE_REVISION_HEADER}")
horo_render_extension_sdk_provenance("${HORO_SOURCE_ROOT}" "${HORO_EXTENSION_SDK_PACKAGE_DIR}")
