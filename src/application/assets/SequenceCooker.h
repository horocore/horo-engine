#pragma once

/** @file SequenceCooker.h @brief Project cook contribution for authored cinematic sequences. */

#include "Horo/Assets/AssetCookInputCapture.h"
#include "Horo/Assets/CookCatalog.h"

namespace Horo::Application::PrefabCookDetail {
    /** @brief Validates the pinned sequence graphs before admitting any cached or new project artifacts. */
    [[nodiscard]] Result<Assets::CookerContribution> MakeSequenceCooker(const Assets::AssetCookInputSnapshot &inputs,
                                                                        const AssetCookTargetId &target,
                                                                        const CancellationToken &cancellation);
}  // namespace Horo::Application::PrefabCookDetail
