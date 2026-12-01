add_library(HoroGameplayIdentityValidationInternal INTERFACE)
set(_horo_gameplay_identity_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/gameplay-identity")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/gameplay/api/detail/GameplayIdentityValidation.h"
    "${_horo_gameplay_identity_headers}/GameplayIdentityValidation.h")
target_include_directories(HoroGameplayIdentityValidationInternal INTERFACE "${_horo_gameplay_identity_headers}")

add_library(HoroGameplayTypeIdentity STATIC gameplay/api/GameplayTypeIdentity.cpp)
add_library(HoroEngine::GameplayTypeIdentity ALIAS HoroGameplayTypeIdentity)
set_target_properties(HoroGameplayTypeIdentity PROPERTIES EXPORT_NAME GameplayTypeIdentity POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroGameplayTypeIdentity PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayTypeIdentity PUBLIC HoroEngine::FoundationCore)
target_include_directories(HoroGameplayTypeIdentity PRIVATE
    "$<TARGET_PROPERTY:HoroGameplayIdentityValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>")
horo_verify_isolated_links(HoroGameplayTypeIdentity HoroFoundationCore)

add_library(HoroGameplayAuthoringModel STATIC
        gameplay/api/BehaviorTypes.cpp
        gameplay/api/GameAsset.cpp
        gameplay/api/GameAssetTypeRegistry.cpp
        gameplay/api/GameAssetValidation.cpp
        gameplay/api/GameAssetValidation.h
        gameplay/api/Component.cpp
        gameplay/api/ComponentRegistry.cpp
        gameplay/api/ComponentValidation.h
        gameplay/api/ComponentValidation.cpp
        gameplay/api/GameplayComponentErrors.cpp
        gameplay/api/GameplayErrors.cpp
        gameplay/api/GameplayPhysicsErrors.cpp
        gameplay/api/GameplayCharacterErrors.cpp
)
add_library(HoroEngine::GameplayAuthoringModel ALIAS HoroGameplayAuthoringModel)
set_target_properties(HoroGameplayAuthoringModel PROPERTIES EXPORT_NAME GameplayAuthoringModel POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroGameplayAuthoringModel PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayAuthoringModel PUBLIC HoroEngine::Foundation HoroEngine::GameplayTypeIdentity)
target_include_directories(HoroGameplayAuthoringModel PRIVATE
    "$<TARGET_PROPERTY:HoroGameplayIdentityValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>")
