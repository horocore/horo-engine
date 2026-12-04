include("${CMAKE_CURRENT_LIST_DIR}/EnvelopeTargets.cmake")

add_library(HoroAgentPolicy STATIC security/AgentPolicy.cpp)
add_library(HoroEngine::AgentPolicy ALIAS HoroAgentPolicy)
target_compile_features(HoroAgentPolicy PUBLIC cxx_std_20)
target_link_libraries(HoroAgentPolicy PUBLIC HoroEngine::Foundation)

add_library(HoroSecurityCore STATIC
        security/SecurityErrors.cpp
        security/CredentialStore.cpp
        security/ArtifactSignature.cpp
)
add_library(HoroEngine::SecurityCore ALIAS HoroSecurityCore)
target_compile_features(HoroSecurityCore PUBLIC cxx_std_20)
target_link_libraries(HoroSecurityCore
        PUBLIC HoroEngine::Foundation HoroEngine::SecurityEnvelope HoroEngine::SecureMemory HoroEngine::AgentPolicy)
