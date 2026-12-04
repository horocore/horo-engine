#include "Horo/Extensions/EditorSurfaceRegistry.h"

#include <type_traits>
#include <utility>

namespace {
    static_assert(static_cast<unsigned>(Horo::Extensions::EditorSurfaceProviderStatus::Active) == 0);
    static_assert(static_cast<unsigned>(Horo::Extensions::EditorSurfaceProviderStatus::Disabled) == 1);
    static_assert(static_cast<unsigned>(Horo::Extensions::EditorSurfaceProviderStatus::Missing) == 2);
    static_assert(std::is_same_v<decltype(std::declval<const Horo::Extensions::EditorSurfaceRegistry &>().RecoverySnapshot()),
                                 std::vector<Horo::Extensions::EditorSurfaceRecoverySnapshot>>);
}  // namespace
