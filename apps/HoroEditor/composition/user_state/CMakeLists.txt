add_library(HoroEditorUserStateMigrationInternal STATIC EXCLUDE_FROM_ALL EditorUserStateMigration.cpp)
target_compile_features(HoroEditorUserStateMigrationInternal PUBLIC cxx_std_20)

set(user_state_headers "${CMAKE_CURRENT_BINARY_DIR}/include")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/EditorUserStateMigration.h"
    "${user_state_headers}/EditorUserStateMigration.h")
target_include_directories(HoroEditorUserStateMigrationInternal PUBLIC "$<BUILD_INTERFACE:${user_state_headers}>")
target_link_libraries(HoroEditorUserStateMigrationInternal
    PUBLIC HoroEngine::UserStateMigration
    PRIVATE nlohmann_json::nlohmann_json)
