#include "Horo/Gameplay/GameplayBuildFingerprint.h"

namespace Horo::Gameplay {
    /** @copydoc CurrentGameplayBuildFingerprint */
    std::string_view CurrentGameplayBuildFingerprint() noexcept {
        return HORO_GAMEPLAY_SDK_FINGERPRINT;
    }
}  // namespace Horo::Gameplay
