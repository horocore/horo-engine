include_guard(GLOBAL)
include(FetchContent)

# FetchContent can put source checkouts, patch steps and population stamps in
# the same directory for several build trees. Hold one lock through generation,
# including nested dependency configuration and the source-verification steps.
function(horo_lock_fetchcontent_cache)
    if(FETCHCONTENT_BASE_DIR STREQUAL "")
        message(FATAL_ERROR "FETCHCONTENT_BASE_DIR must name a dependency cache directory")
    endif()
    get_filename_component(cache "${FETCHCONTENT_BASE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
    file(MAKE_DIRECTORY "${cache}")
    file(REAL_PATH "${cache}" cache)
    file(LOCK "${cache}/.horo-configure.lock" GUARD PROCESS)
    set(FETCHCONTENT_BASE_DIR "${cache}" PARENT_SCOPE)
endfunction()
