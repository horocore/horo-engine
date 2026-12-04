add_library(HoroEditorPrefabReviewContractsInternal INTERFACE)
target_link_libraries(HoroEditorPrefabReviewContractsInternal INTERFACE HoroEngine::Foundation)

set(_horo_prefab_review_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/pfr")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/PrefabApplyRecoveryState.h"
    "${_horo_prefab_review_headers}/editor/screens/workspace/prefab/PrefabApplyRecoveryState.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/PrefabReviewState.h"
    "${_horo_prefab_review_headers}/editor/screens/workspace/prefab/PrefabReviewState.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../../../modals/prefab_review/PrefabReviewModals.h"
    "${_horo_prefab_review_headers}/editor/modals/prefab_review/PrefabReviewModals.h")
target_include_directories(HoroEditorPrefabReviewContractsInternal INTERFACE "${_horo_prefab_review_headers}")
