include("${CMAKE_CURRENT_LIST_DIR}/GraphCodecTargets.cmake")

add_library(HoroAnimationCookedAssets STATIC
        ${CMAKE_CURRENT_LIST_DIR}/cooked/AnimationCookedErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/cooked/AnimationCookedFormat.cpp
        ${CMAKE_CURRENT_LIST_DIR}/cooked/AnimationCookedPayload.cpp
        ${CMAKE_CURRENT_LIST_DIR}/cooked/AnimationCookedStrings.cpp)
add_library(HoroEngine::AnimationCookedAssets ALIAS HoroAnimationCookedAssets)
target_compile_features(HoroAnimationCookedAssets PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationCookedAssets
        PUBLIC HoroEngine::AnimationApi HoroEngine::AssetCatalog HoroEngine::Foundation
        PRIVATE utf8proc)

set(_horo_animation_clip_payload_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_clip_payload_headers")
file(MAKE_DIRECTORY "${_horo_animation_clip_payload_headers}")
file(GENERATE OUTPUT "${_horo_animation_clip_payload_headers}/AnimationClipPayloadBinding.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_LIST_DIR}/cooked/AnimationClipPayloadBinding.h\"\n")
add_library(HoroAnimationClipPayloadBindingInternal INTERFACE)
target_include_directories(HoroAnimationClipPayloadBindingInternal INTERFACE
        "$<BUILD_INTERFACE:${_horo_animation_clip_payload_headers}>")
target_link_libraries(HoroAnimationClipPayloadBindingInternal INTERFACE HoroEngine::AnimationCookedAssets)

# Offline source codecs share the canonical portable field codec through one
# non-installed header contract; no runtime target acquires a JSON dependency.
set(_horo_animation_cooked_field_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_cooked_field_headers")
file(MAKE_DIRECTORY "${_horo_animation_cooked_field_headers}")
file(GENERATE OUTPUT "${_horo_animation_cooked_field_headers}/AnimationCookedFields.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_LIST_DIR}/cooked/AnimationCookedFields.h\"\n")
add_library(HoroAnimationCookedFieldsInternal INTERFACE)
target_include_directories(HoroAnimationCookedFieldsInternal INTERFACE
        "$<BUILD_INTERFACE:${_horo_animation_cooked_field_headers}>")
target_link_libraries(HoroAnimationCookedFieldsInternal INTERFACE HoroEngine::AnimationCookedAssets)

add_library(HoroAnimationAssetSourceCodec STATIC
        ${CMAKE_CURRENT_LIST_DIR}/source/AnimationAssetSource.cpp
        ${CMAKE_CURRENT_LIST_DIR}/source/AnimationAssetSourceTransport.cpp)
add_library(HoroEngine::AnimationAssetSourceCodec ALIAS HoroAnimationAssetSourceCodec)
target_compile_features(HoroAnimationAssetSourceCodec PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationAssetSourceCodec
        PUBLIC HoroEngine::AnimationCookedAssets
        PRIVATE HoroAnimationCookedFieldsInternal nlohmann_json::nlohmann_json)

set(_horo_animation_source_internal_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_source_internal_headers")
file(MAKE_DIRECTORY "${_horo_animation_source_internal_headers}")
foreach(header AnimationAssetSourceInternal.h AnimationGraphSourceInternal.h)
    file(GENERATE OUTPUT "${_horo_animation_source_internal_headers}/${header}"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_LIST_DIR}/source/${header}\"\n")
endforeach()
add_library(HoroAnimationSourceCodecInternal INTERFACE)
target_include_directories(HoroAnimationSourceCodecInternal INTERFACE
        "$<BUILD_INTERFACE:${_horo_animation_source_internal_headers}>")
target_link_libraries(HoroAnimationSourceCodecInternal INTERFACE
        HoroEngine::AnimationAssetSourceCodec HoroEngine::AnimationGraphSourceCodec
        HoroAnimationCookedFieldsInternal nlohmann_json::nlohmann_json)
