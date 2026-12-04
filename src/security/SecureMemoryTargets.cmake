add_library(HoroSecureMemory STATIC security/SecureMemory.cpp)
add_library(HoroEngine::SecureMemory ALIAS HoroSecureMemory)
target_compile_features(HoroSecureMemory PUBLIC cxx_std_20)
target_link_libraries(HoroSecureMemory PUBLIC HoroEngine::FoundationCore)
