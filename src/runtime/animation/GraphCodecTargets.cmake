add_library(HoroAnimationGraphSourceCodec STATIC
        ${CMAKE_CURRENT_LIST_DIR}/source/AnimationGraphSourceRead.cpp
        ${CMAKE_CURRENT_LIST_DIR}/source/AnimationGraphSourceWrite.cpp)
add_library(HoroEngine::AnimationGraphSourceCodec ALIAS HoroAnimationGraphSourceCodec)
target_compile_features(HoroAnimationGraphSourceCodec PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationGraphSourceCodec PUBLIC HoroEngine::AnimationApi PRIVATE nlohmann_json::nlohmann_json)
