#pragma once

/** @file HeadlessAiTestSupport.h
 * @brief Bounded setup for fixed-tick AI product scenarios.
 */
#include "HeadlessSceneLoadBoundary.h"
#include "Horo/Network/NetworkModeComposition.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>

namespace Horo::Application::AiTestSupport {
    /**
     * @brief Gives an unoptimized native world time to load before testing simulation ticks.
     * @param cancellation Original cancellation source for all worlds in this scenario.
     * @return One absolute deadline shared by the entire startup, including replay preparation.
     */
    [[nodiscard]] inline Internal::HeadlessSceneLoadBoundary SceneLoad(CancellationToken cancellation = {}) {
        constexpr auto timeout = std::chrono::seconds{60};
        static_assert(Internal::IsHeadlessSceneLoadTimeoutValid(timeout));
        return {cancellation, std::chrono::steady_clock::now() + timeout};
    }

    /**
     * @brief Attaches the actual load failure to the next assertion.
     * @param scene Headless Scene whose AI admission is under test.
     * @return The original preparation result, including expected refusals.
     */
    [[nodiscard]] inline Result<void> PrepareScene(Network::INetworkModeService &scene) {
        auto prepared = scene.Prepare();
        if (prepared.HasError())
            UNSCOPED_INFO(prepared.ErrorValue().code.Value() << ": " << prepared.ErrorValue().message);
        return prepared;
    }
}  // namespace Horo::Application::AiTestSupport
