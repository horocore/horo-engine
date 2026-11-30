#include "Horo/Platform/ExternalProcess.h"
#include "MixerAllocationFailureOutcome.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <string>
#include <string_view>

namespace {
    using namespace Horo;
    using Horo::Tests::MixerFixture::AllocationFailureOutcome;

    /** @brief Exercise every prefix without allowing checked-STL termination to strand the test process. */
    void CheckAllocationFailurePrefixes(const char *mode) {
        NativeExternalProcessRunner runner;
        std::size_t caught{};
        std::size_t proxyTerminations{};
        constexpr std::size_t maximumPrefixes = 1024;
        for (std::size_t prefix = 0; prefix < maximumPrefixes; ++prefix) {
            std::string diagnostic;
            ExternalProcessRequest request;
            request.executable = HORO_MIXER_ALLOCATION_WORKER;
            request.arguments = {mode, std::to_string(prefix)};
            request.timeout = std::chrono::seconds{5};
            request.gracefulTermination = std::chrono::milliseconds{0};
            request.maximumOutputBytes = 16U * 1024U;
            request.onOutput = [&](ProcessOutputLine line) {
                diagnostic += line.text + '\n';
            };
            const auto child = runner.Run(request, {});
            INFO("mode: " << mode << ", prefix: " << prefix << ", child output: " << diagnostic);
            REQUIRE(child.HasValue());
            REQUIRE(child.Value().reason == ProcessTerminationReason::Exited);
            INFO("worker exit code: " << child.Value().exitCode);
            const auto outcome = static_cast<AllocationFailureOutcome>(child.Value().exitCode);
            if (outcome == AllocationFailureOutcome::Complete) {
                REQUIRE(caught > 0);
                if (std::string_view{mode} != "runtime")
                    REQUIRE(caught > 10);
                std::printf("%s: %zu caught allocation failures, %zu proven MSVC proxy terminations, complete at prefix %zu\n", mode,
                            caught, proxyTerminations, prefix);
                return;
            }
            REQUIRE((outcome == AllocationFailureOutcome::Caught || outcome == AllocationFailureOutcome::MsvcDebugProxyTerminated));
            if (outcome == AllocationFailureOutcome::Caught) {
                ++caught;
            } else {
#if !defined(_MSC_VER) || _ITERATOR_DEBUG_LEVEL == 0
                FAIL("Checked-STL termination is only expected in MSVC iterator-debug builds");
#endif
                if (proxyTerminations == 0)
                    std::fputs(diagnostic.c_str(), stdout);
                ++proxyTerminations;
            }
        }
        FAIL("Mixer preparation did not succeed after every bounded allocation prefix");
    }
}  // namespace

TEST_CASE("Mixer preparation allocation failures never publish partially constructed plans", "[audio][mixer]") {
    SECTION("Complete topology and aligned storage") {
        CheckAllocationFailurePrefixes("compiler");
    }
    SECTION("Owned DSP descriptors nodes parameters and scratch") {
        CheckAllocationFailurePrefixes("inserts");
    }
}

TEST_CASE("Mixer runtime preparation rolls back allocation failures", "[audio][mixer]") {
    CheckAllocationFailurePrefixes("runtime");
}
