add_library(HoroEditorBlackboardUsageReviewInternal STATIC
    "${CMAKE_CURRENT_LIST_DIR}/BlackboardUsageReviewSession.cpp")
target_compile_features(HoroEditorBlackboardUsageReviewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorBlackboardUsageReviewInternal PUBLIC HoroEditorBlackboardSnapshotTypes HoroEngine::Foundation)

set(_horo_blackboard_review_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/blackboard-usage-review")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/BlackboardUsageReviewSession.h"
    "${_horo_blackboard_review_headers}/editor/screens/workspace/ai/blackboard/BlackboardUsageReviewSession.h")
target_include_directories(HoroEditorBlackboardUsageReviewInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_blackboard_review_headers}>")
