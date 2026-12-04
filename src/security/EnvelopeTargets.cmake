include_guard(GLOBAL)

# Data-only detached envelope ownership; importing it never links verification or crypto providers.
add_library(HoroSecurityEnvelope INTERFACE)
add_library(HoroEngine::SecurityEnvelope ALIAS HoroSecurityEnvelope)
target_compile_features(HoroSecurityEnvelope INTERFACE cxx_std_20)
target_link_libraries(HoroSecurityEnvelope INTERFACE HoroEngine::Foundation)
