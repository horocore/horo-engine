include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroDeclaredLinkGraph.cmake")

# This is a product boundary, independent of CMAKE_BUILD_TYPE. Release-mode tests may
# deliberately link the harness; neither shipping host may acquire its implementation.
function(horo_verify_network_chaos_boundary host)
    if(NOT TARGET "${host}")
        return()
    endif()
    horo_collect_declared_link_graph(linked_targets linked_items "${host}")
    foreach(target IN LISTS linked_targets)
        if(target MATCHES "(NetworkTransportNull|NetworkChaosHarness|NetworkPreviewControlInternal)")
            message(FATAL_ERROR "Network chaos product boundary: ${host} reaches test-only ${target}; use PRODUCTION_GNS or DISABLED for shipping hosts")
        endif()
    endforeach()
endfunction()

# Run on the actual configured source graph, before tests are added. Absent target
# owners cannot publish headers or participate in an installed target export.
function(horo_verify_network_chaos_release_inventory)
    if(BUILD_TESTING)
        return()
    endif()
    foreach(injection IN ITEMS HoroNetworkPreviewControlInternal HoroNetworkTransportNull HoroEngine::NetworkTransportNull
            HoroNetworkChaosHarness HoroEngine::NetworkChaosHarness)
        if(TARGET "${injection}")
            message(FATAL_ERROR "Non-testing network inventory contains ${injection}; fault injection must be built only with BUILD_TESTING")
        endif()
    endforeach()
    get_property(boundaries GLOBAL PROPERTY HORO_HEADER_BOUNDARY_TARGETS)
    foreach(boundary IN LISTS boundaries)
        get_target_property(headers "${boundary}" HORO_PUBLIC_HEADERS)
        if(headers MATCHES "Horo/Network/(DeterministicTransport|NetworkChaosScenario)\\.h")
            message(FATAL_ERROR "Non-testing network header surface publishes fault injection from ${boundary}")
        endif()
    endforeach()
endfunction()
