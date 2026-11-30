include(FetchContent)

# Presets can share FETCHCONTENT_BASE_DIR for sources and population stamps.
# Each declaration keeps generated headers, objects and archives in this build.
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL "" FORCE)

if(HORO_BUILD_NETWORK_GNS)
    # The native transport and its DNS/protobuf dependencies are opt-in. None
    # is downloaded, configured, or linked by disabled/headless-null hosts.
    set(HORO_CARES_REVISION "c7a3138dcfe3bb0eaaf10c0c24c36dc66dc790ab") # v1.34.8
    set(CARES_STATIC ON CACHE BOOL "" FORCE)
    set(CARES_SHARED OFF CACHE BOOL "" FORCE)
    set(CARES_INSTALL OFF CACHE BOOL "" FORCE)
    set(CARES_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(CARES_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(horo_cares
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/horo_cares-build"
        GIT_REPOSITORY https://github.com/c-ares/c-ares.git
        GIT_TAG "${HORO_CARES_REVISION}"
        GIT_SHALLOW FALSE)
    FetchContent_MakeAvailable(horo_cares)
    # Git's Windows checkout may materialize CRLF; pin the notice content,
    # not the host-specific line-ending representation.
    file(READ "${horo_cares_SOURCE_DIR}/LICENSE.md" horo_cares_license_text)
    string(REPLACE "\r\n" "\n" horo_cares_license_text "${horo_cares_license_text}")
    string(SHA256 horo_cares_license_digest "${horo_cares_license_text}")
    if(NOT horo_cares_license_digest STREQUAL "460f5e768fda3752ca2169a95df062578a10fb126bfd65f3b9b1a1bed2f84807")
        message(FATAL_ERROR "Pinned c-ares license differs from the reviewed MIT notice")
    endif()
    install(FILES "${horo_cares_SOURCE_DIR}/LICENSE.md"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/horo-engine/licenses"
            RENAME "c-ares.txt" COMPONENT Network)

    set(HORO_PROTOBUF_REVISION "f0dc78d7e6e331b8c6bb2d5283e06aa26883ca7c") # v3.21.12
    set(protobuf_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(protobuf_BUILD_PROTOC_BINARIES ON CACHE BOOL "" FORCE)
    set(protobuf_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    # The host's MSVC targets use the dynamic CRT; protobuf defaults to /MT.
    set(protobuf_MSVC_STATIC_RUNTIME OFF CACHE BOOL "" FORCE)
    # GNS otherwise marks protobuf references as DLL imports on MSVC even
    # though this optional profile builds and links libprotobuf statically.
    set(Protobuf_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
    set(protobuf_WITH_ZLIB OFF CACHE BOOL "" FORCE)
    set(protobuf_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(horo_protobuf
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/horo_protobuf-build"
        GIT_REPOSITORY https://github.com/protocolbuffers/protobuf.git
        GIT_TAG "${HORO_PROTOBUF_REVISION}"
        GIT_SHALLOW FALSE
        SOURCE_SUBDIR .horo-no-add-subdirectory)
    FetchContent_MakeAvailable(horo_protobuf)
    # Upstream protobuf's CMake target names are fixed to `protobuf`; adding it
    # directly avoids requiring a system protoc or a preinstalled package.
    add_subdirectory("${horo_protobuf_SOURCE_DIR}" "${horo_protobuf_BINARY_DIR}")
    include(HoroProtobufCoverage)

    # GNS calls find_package(Protobuf CONFIG) to obtain protobuf_generate_cpp.
    # Give it only the already-created in-tree target and an in-tree protoc rule.
    set(_horo_protobuf_config_dir "${CMAKE_CURRENT_BINARY_DIR}/horo-gns-protobuf")
    file(MAKE_DIRECTORY "${_horo_protobuf_config_dir}")
    configure_file("${CMAKE_CURRENT_LIST_DIR}/HoroGnsProtobufConfig.cmake"
                   "${_horo_protobuf_config_dir}/ProtobufConfig.cmake" COPYONLY)
    set(Protobuf_DIR "${_horo_protobuf_config_dir}" CACHE PATH "GNS in-tree protobuf package" FORCE)

    set(HORO_GNS_REVISION "2cb93a06350bb065db53abdb0d87cf297e0bfd34") # v1.6.0
    set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ENABLE_ICE OFF CACHE BOOL "" FORCE)
    set(USE_STEAMWEBRTC OFF CACHE BOOL "" FORCE)
    set(WERROR OFF CACHE BOOL "" FORCE)
    if(WIN32)
        set(USE_CRYPTO BCrypt CACHE STRING "" FORCE)
    else()
        find_package(OpenSSL REQUIRED COMPONENTS Crypto)
        set(USE_CRYPTO OpenSSL CACHE STRING "" FORCE)
    endif()
    FetchContent_Declare(horo_gns
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/horo_gns-build"
        GIT_REPOSITORY https://github.com/ValveSoftware/GameNetworkingSockets.git
        GIT_TAG "${HORO_GNS_REVISION}"
        GIT_SHALLOW FALSE
        SOURCE_SUBDIR .horo-pristine-source-only)
    FetchContent_MakeAvailable(horo_gns)
    include(HoroGnsSelectedRoot)
    horo_prepare_gns_selected_root("${horo_gns_SOURCE_DIR}" HORO_GNS_SELECTED_SOURCE_DIR)
    add_subdirectory("${HORO_GNS_SELECTED_SOURCE_DIR}" "${horo_gns_BINARY_DIR}")
    # Upstream disables exceptions. Only the three reviewed bridge-owning native
    # TUs need unwinding for private barriers and temporary trust-map rollback.
    # Source options follow target options; preserve the effective upstream standard and unrelated TUs.
    foreach(native_tu steamnetworkingsockets_certstore.cpp clientlib/steamnetworkingsockets_connections.cpp clientlib/csteamnetworkingsockets.cpp)
        set_property(SOURCE "${HORO_GNS_SELECTED_SOURCE_DIR}/src/steamnetworkingsockets/${native_tu}"
            DIRECTORY "${HORO_GNS_SELECTED_SOURCE_DIR}/src" APPEND PROPERTY COMPILE_OPTIONS
            $<$<CXX_COMPILER_ID:MSVC>:/EHsc>
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-fexceptions>)
    endforeach()
    # GNS installs an export even when embedded as a source-only private
    # dependency. Its export must not claim our non-installed protobuf target;
    # the in-tree link still receives protobuf through BUILD_INTERFACE.
    get_target_property(_horo_gns_interface GameNetworkingSockets_s INTERFACE_LINK_LIBRARIES)
    list(REMOVE_ITEM _horo_gns_interface protobuf::libprotobuf)
    list(APPEND _horo_gns_interface "$<BUILD_INTERFACE:protobuf::libprotobuf>")
    set_property(TARGET GameNetworkingSockets_s PROPERTY INTERFACE_LINK_LIBRARIES "${_horo_gns_interface}")
    unset(_horo_gns_interface)
endif()

if(HORO_BUILD_PHYSICS_NATIVE)
    include(HoroPhysicsDependency)
    horo_add_canonical_physics_dependency()
endif()

if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    include(HoroNavigationDependency)
    horo_add_navigation_runtime_dependency()
endif()

if(HORO_BUILD_XR_OPENXR)
    include(HoroOpenXRDependency)
    horo_add_openxr_headers_dependency()
endif()

# Editor extension icons are decoded on activation, never by the render backend.
# This reviewed source revision vendors PlutoVG 1.3.1 in the same pinned tree.
set(HORO_LUNASVG_REVISION "83c58df8103dc7dca423dfd824992af94d49bed6") # v3.5.0
set(LUNASVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(PLUTOVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LUNASVG_DISABLE_LOAD_SYSTEM_FONTS ON CACHE BOOL "" FORCE)
set(PLUTOVG_DISABLE_FONT_FACE_CACHE_LOAD ON CACHE BOOL "" FORCE)
set(USE_SYSTEM_PLUTOVG OFF CACHE BOOL "" FORCE)
FetchContent_Declare(horo_lunasvg
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/horo_lunasvg-build"
    GIT_REPOSITORY https://github.com/sammycage/lunasvg.git
    GIT_TAG "${HORO_LUNASVG_REVISION}"
    GIT_SHALLOW FALSE)
FetchContent_MakeAvailable(horo_lunasvg)
file(READ "${horo_lunasvg_SOURCE_DIR}/LICENSE" horo_lunasvg_notice)
string(REPLACE "\r\n" "\n" horo_lunasvg_notice "${horo_lunasvg_notice}")
string(SHA256 horo_lunasvg_notice_digest "${horo_lunasvg_notice}")
if(NOT horo_lunasvg_notice_digest STREQUAL "e008ab9f8b36ec517cc47be20e776e68d69f5ba75f8f774d506ae4696d0e50c4")
    message(FATAL_ERROR "Pinned LunaSVG notice differs from the reviewed MIT notice")
endif()
install(FILES "${horo_lunasvg_SOURCE_DIR}/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/horo-engine/licenses" RENAME "LunaSVG.txt")
install(FILES "${PROJECT_SOURCE_DIR}/docs/licenses/LunaSVG-third-party-notices.txt"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/horo-engine/licenses")

include("${CMAKE_CURRENT_LIST_DIR}/HoroRendererCoreDependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroJsonDependency.cmake")
horo_populate_json()

set(HORO_UFBX_REVISION "83bc7cf44f76bc8622de63b809a42b5d557cd733")
FetchContent_Declare(
    ufbx
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/ufbx-build"
    GIT_REPOSITORY https://github.com/ufbx/ufbx.git
    GIT_TAG "${HORO_UFBX_REVISION}"
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(ufbx)

set(HORO_MINIAUDIO_REVISION "9634bedb5b5a2ca38c1ee7108a9358a4e233f14d")
FetchContent_Declare(
    miniaudio
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/miniaudio-build"
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG "${HORO_MINIAUDIO_REVISION}"
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR .horo-header-only
)
FetchContent_MakeAvailable(miniaudio)

add_library(HoroThirdPartyMiniaudio INTERFACE)
add_library(HoroThirdParty::Miniaudio ALIAS HoroThirdPartyMiniaudio)
target_include_directories(HoroThirdPartyMiniaudio INTERFACE "${miniaudio_SOURCE_DIR}" "${miniaudio_SOURCE_DIR}/extras")

set(HORO_LIBEBUR128_REVISION "67b33abe1558160ed76ada1322329b0e9e058b02")
FetchContent_Declare(
    libebur128
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/libebur128-build"
    GIT_REPOSITORY https://github.com/jiixyj/libebur128.git
    GIT_TAG "${HORO_LIBEBUR128_REVISION}"
    GIT_SHALLOW FALSE
    SOURCE_SUBDIR .horo-source-only
)
FetchContent_MakeAvailable(libebur128)
file(READ "${libebur128_SOURCE_DIR}/COPYING" horo_ebur128_license_text)
string(REPLACE "\r\n" "\n" horo_ebur128_license_text "${horo_ebur128_license_text}")
string(SHA256 horo_ebur128_license_digest "${horo_ebur128_license_text}")
if(NOT horo_ebur128_license_digest STREQUAL "d6b4754bb67bdd08b97d5d11b2d7434997a371585a78fe77007149df3af8d09c")
    message(FATAL_ERROR "Pinned libebur128 license differs from the reviewed MIT notice")
endif()
install(FILES "${libebur128_SOURCE_DIR}/COPYING"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/horo-engine/licenses"
        RENAME "libebur128.txt" COMPONENT Audio)

add_library(HoroThirdPartyEbur128 STATIC "${libebur128_SOURCE_DIR}/ebur128/ebur128.c")
add_library(HoroThirdParty::Ebur128 ALIAS HoroThirdPartyEbur128)
target_compile_features(HoroThirdPartyEbur128 PRIVATE c_std_99)
target_include_directories(HoroThirdPartyEbur128 PUBLIC "${libebur128_SOURCE_DIR}/ebur128")
target_include_directories(HoroThirdPartyEbur128 PRIVATE "${libebur128_SOURCE_DIR}/ebur128/queue")
if(MSVC)
    target_compile_definitions(HoroThirdPartyEbur128 PRIVATE _USE_MATH_DEFINES)
else()
    target_link_libraries(HoroThirdPartyEbur128 PUBLIC m)
endif()

set(HORO_LUA_VERSION "5.4.8")
FetchContent_Declare(
    lua
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/lua-build"
    URL "https://www.lua.org/ftp/lua-${HORO_LUA_VERSION}.tar.gz"
    URL_HASH "SHA256=4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(lua)

add_library(HoroThirdPartyLua STATIC
    ${lua_SOURCE_DIR}/src/lapi.c
    ${lua_SOURCE_DIR}/src/lauxlib.c
    ${lua_SOURCE_DIR}/src/lbaselib.c
    ${lua_SOURCE_DIR}/src/lcode.c
    ${lua_SOURCE_DIR}/src/lcorolib.c
    ${lua_SOURCE_DIR}/src/lctype.c
    ${lua_SOURCE_DIR}/src/ldblib.c
    ${lua_SOURCE_DIR}/src/ldebug.c
    ${lua_SOURCE_DIR}/src/ldo.c
    ${lua_SOURCE_DIR}/src/ldump.c
    ${lua_SOURCE_DIR}/src/lfunc.c
    ${lua_SOURCE_DIR}/src/lgc.c
    ${lua_SOURCE_DIR}/src/linit.c
    ${lua_SOURCE_DIR}/src/liolib.c
    ${lua_SOURCE_DIR}/src/llex.c
    ${lua_SOURCE_DIR}/src/lmathlib.c
    ${lua_SOURCE_DIR}/src/lmem.c
    ${lua_SOURCE_DIR}/src/loadlib.c
    ${lua_SOURCE_DIR}/src/lobject.c
    ${lua_SOURCE_DIR}/src/lopcodes.c
    ${lua_SOURCE_DIR}/src/loslib.c
    ${lua_SOURCE_DIR}/src/lparser.c
    ${lua_SOURCE_DIR}/src/lstate.c
    ${lua_SOURCE_DIR}/src/lstring.c
    ${lua_SOURCE_DIR}/src/lstrlib.c
    ${lua_SOURCE_DIR}/src/ltable.c
    ${lua_SOURCE_DIR}/src/ltablib.c
    ${lua_SOURCE_DIR}/src/ltm.c
    ${lua_SOURCE_DIR}/src/lundump.c
    ${lua_SOURCE_DIR}/src/lutf8lib.c
    ${lua_SOURCE_DIR}/src/lvm.c
    ${lua_SOURCE_DIR}/src/lzio.c
)
add_library(HoroThirdParty::Lua ALIAS HoroThirdPartyLua)
set_target_properties(HoroThirdPartyLua PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(HoroThirdPartyLua PUBLIC ${lua_SOURCE_DIR}/src)
if(APPLE)
    target_compile_definitions(HoroThirdPartyLua PRIVATE LUA_USE_MACOSX)
elseif(UNIX)
    target_compile_definitions(HoroThirdPartyLua PRIVATE LUA_USE_LINUX)
    target_link_libraries(HoroThirdPartyLua PRIVATE dl m)
elseif(WIN32)
    target_compile_definitions(HoroThirdPartyLua PRIVATE LUA_USE_WINDOWS)
endif()

set(_HORO_BUILD_TESTING "${BUILD_TESTING}")
include(HoroMinizDependency)
horo_add_miniz_dependency()

include(HoroUtf8procDependency)

# Runtime UI shaping uses HarfBuzz as a private, backend-neutral shaping strategy.
# Keep the dependency self-contained and deterministic: platform shapers, font
# discovery, and HarfBuzz types never cross the Horo public header boundary.
include(HoroHarfBuzzDependency)
horo_add_harfbuzz_dependency()

include(HoroUnicodeDependency)
horo_add_unicode_dependency()

# The extension marketplace is part of every editor distribution. Build its
# HTTPS stack from pinned sources so users do not need a separately installed
# libcurl SDK. Prefer the native Windows trust store through Schannel; use the
# portable Mbed TLS backend on other targets. The security module also uses the
# pinned crypto target on every platform; this is independent of curl's TLS
# provider selection.
set(HORO_MBEDTLS_REVISION "5b64a9fdb979c8971561ec78221b528e3cc4e00a")
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    MbedTLS
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/mbedtls-build"
    GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git
    GIT_TAG "${HORO_MBEDTLS_REVISION}"
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(MbedTLS)

if(NOT WIN32)
    # curl discovers TLS providers through find_package(), while Mbed TLS is
    # already part of this build through FetchContent. Give curl's find module
    # the populated targets instead of requiring a second system SDK.
    set(MBEDTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
    set(MBEDTLS_LIBRARY "MbedTLS::mbedtls" CACHE STRING "" FORCE)
    set(MBEDX509_LIBRARY "MbedTLS::mbedx509" CACHE STRING "" FORCE)
    set(MBEDCRYPTO_LIBRARY "MbedTLS::mbedcrypto" CACHE STRING "" FORCE)
    # The pinned revision provides this API. Avoid curl's isolated
    # try_compile() losing visibility of the parent FetchContent targets.
    set(HAVE_MBEDTLS_DES_CRYPT_ECB ON CACHE BOOL "" FORCE)
    set(CURL_USE_CMAKECONFIG OFF CACHE BOOL "" FORCE)
endif()

set(HORO_CURL_REVISION "6e3f8dc1f173b47de9a68516ce4b95bf25598c2f")
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE STRING "" FORCE)
set(CURL_BROTLI OFF CACHE STRING "" FORCE)
set(CURL_ZSTD OFF CACHE STRING "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(HTTP_ONLY ON CACHE BOOL "" FORCE)
if(WIN32)
    set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
else()
    set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
endif()
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    CURL
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/curl-build"
    URL https://codeload.github.com/curl/curl/tar.gz/${HORO_CURL_REVISION}
    URL_HASH SHA256=1bbcbe03719ffd2293b8c71903ef977efcd1f7133255264e4c42171e50ccae68
)
FetchContent_MakeAvailable(CURL)
set(BUILD_TESTING "${_HORO_BUILD_TESTING}" CACHE BOOL "" FORCE)
unset(_HORO_BUILD_TESTING)

add_library(HoroThirdPartyUfbx STATIC
    ${ufbx_SOURCE_DIR}/ufbx.c
)
add_library(HoroThirdParty::Ufbx ALIAS HoroThirdPartyUfbx)
target_include_directories(HoroThirdPartyUfbx
    PUBLIC
        ${ufbx_SOURCE_DIR}
)

if(HORO_BUILD_EDITOR_GUI OR BUILD_TESTING)
    FetchContent_Declare(horo_sqlite
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/horo_sqlite-build"
        URL https://sqlite.org/2026/sqlite-amalgamation-3540100.zip
        URL_HASH SHA256=0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9
    )
    FetchContent_MakeAvailable(horo_sqlite)
    find_package(Threads REQUIRED)
    add_library(HoroThirdPartySQLite STATIC "${horo_sqlite_SOURCE_DIR}/sqlite3.c")
    add_library(HoroThirdParty::SQLite ALIAS HoroThirdPartySQLite)
    target_include_directories(HoroThirdPartySQLite SYSTEM INTERFACE "${horo_sqlite_SOURCE_DIR}")
    target_compile_definitions(HoroThirdPartySQLite PRIVATE SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0 SQLITE_TEMP_STORE=3)
    target_link_libraries(HoroThirdPartySQLite PRIVATE Threads::Threads)
endif()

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

if(HORO_BUILD_RENDER_OPENGL)
    find_package(OpenGL REQUIRED)
    add_library(HoroThirdPartyGlad STATIC
        ${CMAKE_CURRENT_LIST_DIR}/../vendor/glad/src/gl.c
    )
    add_library(HoroThirdParty::Glad ALIAS HoroThirdPartyGlad)
    target_include_directories(HoroThirdPartyGlad
        PUBLIC
            ${CMAKE_CURRENT_LIST_DIR}/../vendor/glad/include
    )
endif()

if(HORO_BUILD_RENDER_VULKAN OR HORO_BUILD_RENDER_VULKAN_ANDROID OR (BUILD_TESTING AND HORO_BUILD_XR_OPENXR))
    # Canonical OpenXR test dispatch also needs the official Vulkan extension
    # declarations when its renderer is disabled. This SDK-only dependency does
    # not enable renderer targets or runtime loading outside the host loader lease.
    horo_populate_renderer_vulkan_headers()
endif()


if(HORO_BUILD_EDITOR_GUI OR HORO_BUILD_AUDIO_SDL3 OR HORO_BUILD_INPUT_SDL3 OR
   (BUILD_TESTING AND HORO_ENABLE_GPU_SMOKE_TESTS AND HORO_BUILD_RENDER_OPENGL))
    set(HORO_SDL3_REVISION
        "f87239e71e42da91ca317a12eefb82cfbf3393eb"
    )
    # Archive builds have no Git metadata; retain an exact source revision.
    set(SDL_REVISION "SDL-${HORO_SDL3_REVISION}" CACHE STRING "Pinned SDL revision" FORCE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
        SDL3
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/sdl3-build"
        URL https://codeload.github.com/libsdl-org/SDL/tar.gz/${HORO_SDL3_REVISION}
        URL_HASH SHA256=363ab3eb2225d700bf0b67bc16349f9949125c747ac50da3ba805c2d3a61b2a0
    )
    FetchContent_MakeAvailable(SDL3)

    if(TARGET SDL3::SDL3-static)
        set(HORO_SDL3_TARGET SDL3::SDL3-static)
    elseif(TARGET SDL3::SDL3)
        set(HORO_SDL3_TARGET SDL3::SDL3)
    elseif(TARGET SDL3-static)
        set(HORO_SDL3_TARGET SDL3-static)
    elseif(TARGET SDL3)
        set(HORO_SDL3_TARGET SDL3)
    else()
        message(FATAL_ERROR "SDL3 dependency did not provide a usable CMake target")
    endif()
endif()

if(HORO_BUILD_EDITOR_GUI)
    set(HORO_IMGUI_REVISION
        "993fa347495860ed44b83574254ef2a317d0c14f"
    )

    FetchContent_Declare(
        imgui
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/imgui-build"
        URL https://codeload.github.com/ocornut/imgui/tar.gz/${HORO_IMGUI_REVISION}
        URL_HASH SHA256=a543367a7b45959d7ea21eeac808e26d3b2264ebc6d59b5046135791e97f4ca9
    )
    FetchContent_MakeAvailable(imgui)
    include(${CMAKE_CURRENT_LIST_DIR}/SourceEditorWidgetDependency.cmake)

    if(HORO_ENABLE_IMGUI_UI_TESTS)
        set(HORO_IMGUI_TEST_ENGINE_REVISION
            "4018a79b61da483544ccbfbc2f6e8e85a35c2cbc"
        )
        FetchContent_Declare(
            imgui_test_engine
            BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/imgui_test_engine-build"
            GIT_REPOSITORY https://github.com/ocornut/imgui_test_engine.git
            GIT_TAG "${HORO_IMGUI_TEST_ENGINE_REVISION}"
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(imgui_test_engine)
    endif()

    add_library(HoroThirdPartyImGui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    )

    if(HORO_ENABLE_IMGUI_UI_TESTS)
        target_sources(HoroThirdPartyImGui PRIVATE
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_capture_tool.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_context.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_coroutine.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_engine.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_exporters.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_perftool.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_ui.cpp
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_utils.cpp
        )
        target_include_directories(HoroThirdPartyImGui PRIVATE
            ${imgui_test_engine_SOURCE_DIR}
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine
        )
    endif()
    add_library(HoroThirdParty::ImGui ALIAS HoroThirdPartyImGui)
    include(${CMAKE_CURRENT_LIST_DIR}/DecisionNodeEditorDependency.cmake)

    target_compile_features(HoroThirdPartyImGui PUBLIC cxx_std_20)
    # Committed IME input must retain Unicode scalars above U+FFFF in every ImGui consumer.
    target_compile_definitions(HoroThirdPartyImGui PUBLIC IMGUI_USE_WCHAR32)
    target_include_directories(HoroThirdPartyImGui
        PUBLIC
            ${imgui_SOURCE_DIR}
    )
    target_compile_definitions(HoroThirdPartyImGui
        PUBLIC
            GL_SILENCE_DEPRECATION
    )
    if(HORO_ENABLE_IMGUI_UI_TESTS)
        target_compile_definitions(HoroThirdPartyImGui
            PUBLIC
                IMGUI_ENABLE_TEST_ENGINE
                IMGUI_TEST_ENGINE_ENABLE_COROUTINE_STDTHREAD_IMPL=1
                IMGUI_TEST_ENGINE_ENABLE_STD_FUNCTION=1
        )
    endif()
    # SDL is the interactive host's platform adapter. Core widget consumers
    # and the headless test engine do not own a native window or input backend.
    add_library(HoroThirdPartyImGuiSdl3 STATIC
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    )
    add_library(HoroThirdParty::ImGuiSdl3 ALIAS HoroThirdPartyImGuiSdl3)
    target_include_directories(HoroThirdPartyImGuiSdl3 PUBLIC ${imgui_SOURCE_DIR}/backends)
    target_link_libraries(HoroThirdPartyImGuiSdl3 PUBLIC HoroThirdPartyImGui ${HORO_SDL3_TARGET})

    if(HORO_BUILD_RENDER_OPENGL)
        add_library(HoroThirdPartyImGuiOpenGL STATIC
            ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        )
        add_library(HoroThirdParty::ImGuiOpenGL ALIAS HoroThirdPartyImGuiOpenGL)
        target_compile_features(HoroThirdPartyImGuiOpenGL PUBLIC cxx_std_20)
        target_include_directories(HoroThirdPartyImGuiOpenGL PUBLIC
            ${imgui_SOURCE_DIR}
            ${imgui_SOURCE_DIR}/backends
        )
        target_compile_definitions(HoroThirdPartyImGuiOpenGL PUBLIC GL_SILENCE_DEPRECATION)
        target_link_libraries(HoroThirdPartyImGuiOpenGL PUBLIC HoroThirdPartyImGui OpenGL::GL)
    endif()

    # The native encoder borrows Horo's command buffer and exact retired frame slot.
    # Transform a pinned copy in BUILD; never patch FetchContent's shared source.
    if(HORO_BUILD_RENDER_VULKAN AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        set(_horo_imgui_vulkan_slots
            "${CMAKE_CURRENT_BINARY_DIR}/generated/imgui-vulkan/imgui_impl_vulkan_horo.cpp")
        add_custom_command(
            OUTPUT "${_horo_imgui_vulkan_slots}"
            COMMAND "${Python3_EXECUTABLE}"
                "${PROJECT_SOURCE_DIR}/scripts/project.py" imgui-vulkan-slots
                --source "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
                --output "${_horo_imgui_vulkan_slots}"
            DEPENDS
                "${PROJECT_SOURCE_DIR}/scripts/project.py"
                "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp"
            COMMENT "Prepare pinned ImGui Vulkan encoder for canonical Horo slots"
            VERBATIM
        )
        add_library(HoroThirdPartyImGuiVulkan STATIC "${_horo_imgui_vulkan_slots}")
        add_library(HoroThirdParty::ImGuiVulkan ALIAS HoroThirdPartyImGuiVulkan)
        target_compile_features(HoroThirdPartyImGuiVulkan PUBLIC cxx_std_20)
        target_include_directories(HoroThirdPartyImGuiVulkan PUBLIC ${imgui_SOURCE_DIR}/backends)
        target_compile_definitions(HoroThirdPartyImGuiVulkan PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
        target_link_libraries(HoroThirdPartyImGuiVulkan PUBLIC HoroThirdPartyImGui Vulkan::Headers)
    endif()

    if(HORO_BUILD_RENDER_METAL)
        add_library(HoroThirdPartyImGuiMetal STATIC
            ${imgui_SOURCE_DIR}/backends/imgui_impl_metal.mm
        )
        add_library(HoroThirdParty::ImGuiMetal ALIAS HoroThirdPartyImGuiMetal)
        target_compile_features(HoroThirdPartyImGuiMetal PUBLIC cxx_std_20)
        target_compile_options(HoroThirdPartyImGuiMetal PRIVATE -fobjc-arc)
        target_include_directories(HoroThirdPartyImGuiMetal PUBLIC
            ${imgui_SOURCE_DIR}
            ${imgui_SOURCE_DIR}/backends
        )
        target_link_libraries(HoroThirdPartyImGuiMetal PUBLIC
            HoroThirdPartyImGui
            "-framework Metal"
            "-framework QuartzCore"
        )
    endif()
endif()
