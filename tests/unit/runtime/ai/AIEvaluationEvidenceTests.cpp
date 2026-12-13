#include "Horo/AI/AIEvaluationEvidence.h"

#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace Horo::AI {
    namespace {
        using namespace std::chrono_literals;
        constexpr auto Started = std::chrono::steady_clock::time_point{1s};

        Sha256Digest Digest(std::byte seed) {
            return ComputeSha256(std::span{&seed, 1});
        }

        AiEvaluationGrant Grant() {
            return {Digest(std::byte{1}),
                    {1, Digest(std::byte{2}), Digest(std::byte{3}), Digest(std::byte{4}), Digest(std::byte{5})},
                    Started,
                    Started + 30s,
                    true};
        }

        void RecordScenarios(AiEvaluationCapture &capture, const AiEvaluationGrant &grant) {
            REQUIRE(capture.Record(grant, Started, AiEvaluationScenario::Failure, {3, 3}).HasValue());
            REQUIRE(capture.Record(grant, Started, AiEvaluationScenario::Bias, {10, 9}).HasValue());
            REQUIRE(capture.Record(grant, Started, AiEvaluationScenario::Replay, {2, 2}).HasValue());
            REQUIRE(capture.Record(grant, Started, AiEvaluationScenario::Offline, {1, 1}).HasValue());
        }
    }  // namespace

    TEST_CASE("AI qualification evidence needs opt-in and exact provenance", "[ai][evaluation]") {
        CHECK(AiEvaluationCapture::Begin(std::nullopt, Started).HasError());
        auto grant = Grant();
        CHECK(AiEvaluationCapture::Begin(grant, Started - 1s).HasError());
        CHECK(AiEvaluationCapture::Begin(grant, grant.expiresAt).HasError());
        grant.provenance.model = Sha256Digest{};
        CHECK(AiEvaluationCapture::Begin(grant, Started).HasError());
        grant.provenance.model.reset();
        CHECK(AiEvaluationCapture::Begin(grant, Started).HasValue());
    }

    TEST_CASE("AI qualification export carries only completed aggregate scenarios and exact run provenance", "[ai][evaluation]") {
        const auto grant = Grant();
        auto started = AiEvaluationCapture::Begin(grant, Started);
        REQUIRE(started.HasValue());
        auto capture = std::move(started).Value();
        CHECK(capture.Export(grant, Started).HasError());
        CHECK(capture.Record(grant, Started, AiEvaluationScenario::Count, {1, 1}).HasError());
        CHECK(capture.Record(grant, Started, AiEvaluationScenario::Bias, {0, 0}).HasError());
        CHECK(capture.Record(grant, Started, AiEvaluationScenario::Bias, {1, 2}).HasError());
        RecordScenarios(capture, grant);
        CHECK(capture.Record(grant, Started, AiEvaluationScenario::Bias, {10, 10}).HasError());
        const auto report = capture.Export(grant, Started + 1s);
        REQUIRE(report.HasValue());
        CHECK(report.Value().version == AiEvaluationReport::CurrentVersion);
        CHECK(report.Value().run == grant.run);
        CHECK(report.Value().provenance == grant.provenance);
        CHECK(report.Value().expiresAt == grant.expiresAt);
        const auto &bias = report.Value().metrics[static_cast<std::size_t>(AiEvaluationScenario::Bias)];
        CHECK(bias.trials == 10);
        CHECK(bias.passed == 9);
    }

    TEST_CASE("AI qualification recording ends on authority withdrawal, expiry, or clock rollback", "[ai][evaluation]") {
        const auto grant = Grant();
        auto started = AiEvaluationCapture::Begin(grant, Started);
        REQUIRE(started.HasValue());
        auto capture = std::move(started).Value();
        RecordScenarios(capture, grant);
        SECTION("owner withdraws consent") {
            CHECK(capture.Export(std::nullopt, Started).HasError());
        }
        SECTION("workload replaces the admitted version") {
            auto replacement = grant;
            replacement.provenance.workload = Digest(std::byte{9});
            CHECK(capture.Export(replacement, Started).HasError());
        }
        SECTION("retention interval ends") {
            CHECK(capture.Export(grant, grant.expiresAt).HasError());
        }
        SECTION("clock regresses") {
            REQUIRE(capture.Export(grant, Started + 1s).HasValue());
            CHECK(capture.Export(grant, Started).HasError());
        }
        SECTION("owner clears retained metrics") {
            capture.Clear();
        }
        CHECK(capture.Export(grant, Started + 2s).HasError());
    }

    TEST_CASE("AI qualification capture cannot be copied or exported without export consent", "[ai][evaluation]") {
        auto grant = Grant();
        grant.allowExport = false;
        auto started = AiEvaluationCapture::Begin(grant, Started);
        REQUIRE(started.HasValue());
        auto capture = std::move(started).Value();
        AiEvaluationCapture moved{std::move(capture)};
        CHECK(capture.Record(grant, Started, AiEvaluationScenario::Bias, {1, 1}).HasError());
        RecordScenarios(moved, grant);
        CHECK(moved.Export(grant, Started).HasError());
    }
}  // namespace Horo::AI
