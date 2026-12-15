#include "AllocationProbe.h"
#include "Horo/Audio/AudioAcousticPaths.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using enum AudioAcousticStatus;
        constexpr float NotFinite = std::numeric_limits<float>::quiet_NaN();
        constexpr AudioAcousticPath Front{0.0F, {1.0F, 0.75F, 0.25F}, {0, 0, -1}};
        constexpr AudioAcousticPath Left{MaximumAudioAcousticPathDelaySeconds, {0.5F, 0.25F, 0.0F}, {-1, 0, 0}};

        struct PathFixture final {
            AudioRuntimeId owner = AudioRuntimeId::Create(29).Value();
            AudioAcousticQueryLedger ledger{owner};
            AudioAcousticProviderCapabilities provider{1, AudioAcousticProviderId::Create(8).Value(), 9, {true}, 2, 2, 6};
            AudioAcousticCandidate candidate{{{owner, 1, 1}, {owner, 2, 1}, {}, {}, AudioAcousticFeature::Occlusion, 1, 4}};
            AudioAcousticPathUpdate update{1, 10, candidate.input.listener, {}, {}, {}, {&candidate, 1}};
            AudioAcousticPathReport report;

            PathFixture() {
                REQUIRE(ledger.ConfigureProvider(provider) == Ok);
                REQUIRE(ledger.BindSource(candidate.input.source) == Ok);
            }

            AudioAcousticPathResult Issue() {
                REQUIRE(AdvanceAudioAcousticPaths(ledger, update, report) == Ok);
                REQUIRE(report.control.queries[0].status == Ok);
                const auto &query = report.control.queries[0].query;
                return {{query.id, query.provider, query.providerGeneration, query.input.source, query.input.listener,
                         AudioAcousticFeature::Occlusion, AudioAcousticResultState::Value, 0.625F},
                        AudioAcousticPathState::Ready,
                        {{Front, Left}, 2}};
            }

            void Tick(std::span<const AudioAcousticPathResult> results = {}) {
                update.results = results;
                candidate.input.controlUpdate = ++update.controlUpdate;
                update.elapsedMilliseconds += 10;
                const auto before = Tests::AllocationProbe::Count();
                const auto status = AdvanceAudioAcousticPaths(ledger, update, report);
                CHECK(Tests::AllocationProbe::Count() == before);
                REQUIRE(status == Ok);
            }
        };
    }  // namespace

    TEST_CASE("Acoustic paths validate the complete active prefix and hard bounds", "[audio][acoustic][paths]") {
        AudioAcousticPathSet paths;
        CHECK_FALSE(ValidateAudioAcousticPathSet(paths));
        paths.paths.fill(Left);
        paths.count = MaximumAudioAcousticPaths;
        REQUIRE(ValidateAudioAcousticPathSet(paths));
        auto &last = paths.paths.back();
        SECTION("Count") {
            ++paths.count;
        }
        SECTION("Negative delay") {
            last.delaySeconds = -0.01F;
        }
        SECTION("Excessive delay") {
            last.delaySeconds += 0.01F;
        }
        SECTION("Nonfinite delay") {
            last.delaySeconds = NotFinite;
        }
        SECTION("Negative gain") {
            last.gains[0] = -0.01F;
        }
        SECTION("Nonfinite gain") {
            last.gains[1] = NotFinite;
        }
        SECTION("Amplification") {
            last.gains[2] = 1.01F;
        }
        SECTION("Nonfinite direction") {
            last.direction.y = std::numeric_limits<float>::infinity();
        }
        SECTION("Zero direction") {
            last.direction = {};
        }
        SECTION("Unnormalized direction") {
            last.direction.z = -1;
        }
        CHECK_FALSE(ValidateAudioAcousticPathSet(paths));
    }

    TEST_CASE("Direction tolerance keeps valid paths on both sides of unit length", "[audio][acoustic][paths]") {
        PathFixture f;
        auto response = f.Issue();
        auto &direction = response.arrivals.paths[1].direction;
        SECTION("Just inside the upper bound") {
            direction = {1.0F, 0.009999F, 0.0F};
        }
        SECTION("Just inside the lower bound") {
            direction = {0.6F, 0.7999375F, 0.0F};
        }
        f.Tick({&response, 1});
        REQUIRE(f.report.control.results[0].status == Ok);
        REQUIRE(f.report.results[0].status == Ok);
        CHECK(f.report.results[0].arrivals.count == 2);
        CHECK(f.report.results[0].arrivals.paths[1].direction == direction);
    }

    TEST_CASE("Paths share the AUD-006 cadence, smoothing and value deadline", "[audio][acoustic][paths]") {
        PathFixture f;
        const auto response = f.Issue();
        f.update.budget.minimumUpdateInterval = 3;
        f.Tick({&response, 1});
        REQUIRE(f.report.control.results[0].status == Ok);
        CHECK(f.report.control.results[0].applied.smoothingUpdates == 4);
        CHECK(f.report.control.queries[0].status == TooFrequent);
        const auto &outcome = f.report.results[0];
        REQUIRE(outcome.status == Ok);
        REQUIRE(outcome.arrivals.count == 2);
        CHECK(outcome.arrivals.paths[1].delaySeconds == Left.delaySeconds);
        CHECK(outcome.arrivals.paths[1].direction == Left.direction);
        CHECK(outcome.arrivals.paths[0].gains == Front.gains);
        f.Tick();
        CHECK(f.report.control.queries[0].status == TooFrequent);
        REQUIRE(f.report.control.fallbackCount == 1);
        CHECK(f.report.control.fallbacks[0].reason == ValueExpired);
        CHECK(f.report.results[0].arrivals.count == 0);
        f.Tick();
        CHECK(f.report.control.queries[0].status == Ok);
    }

    TEST_CASE("Optional path failure retains the accepted direct occlusion without partial arrivals", "[audio][acoustic][paths]") {
        PathFixture f;
        auto response = f.Issue();
        auto expected = InvalidResult;
        SECTION("No path provider") {
            response.state = AudioAcousticPathState::Unavailable;
            response.arrivals = {};
            expected = ProviderUnavailable;
        }
        SECTION("Solver failure") {
            response.state = AudioAcousticPathState::Failed;
            response.arrivals = {};
            expected = ProviderFailed;
        }
        SECTION("Contradictory status") {
            response.state = AudioAcousticPathState::Unavailable;
        }
        SECTION("Unknown status") {
            response.state = static_cast<AudioAcousticPathState>(99);
        }
        SECTION("Invalid second arrival") {
            response.arrivals.paths[1].gains[2] = NotFinite;
        }
        SECTION("Direction just outside the upper bound") {
            response.arrivals.paths[1].direction = {1.0F, 0.010001F, 0.0F};
        }
        SECTION("Direction just outside the lower bound") {
            response.arrivals.paths[1].direction = {0.6F, 0.7999374F, 0.0F};
        }
        SECTION("Disabled") {
            f.update.quality.maximumPaths = 0;
            expected = BudgetExceeded;
        }
        SECTION("Path count") {
            f.update.quality.maximumPaths = 1;
            expected = BudgetExceeded;
        }
        SECTION("Delay storage") {
            f.update.quality.maximumDelaySeconds = 1.5F;
            expected = BudgetExceeded;
        }
        f.Tick({&response, 1});
        REQUIRE(f.report.control.results[0].status == Ok);
        CHECK(f.report.control.results[0].applied.value == 0.625F);
        CHECK(f.report.results[0].status == expected);
        CHECK(f.report.results[0].arrivals.count == 0);
    }

    TEST_CASE("Rejected scalar identities never release path data", "[audio][acoustic][paths]") {
        PathFixture f;
        auto response = f.Issue();
        auto expected = InvalidResult;
        SECTION("Provider superseded") {
            ++f.provider.generation;
            REQUIRE(f.ledger.ConfigureProvider(f.provider) == Ok);
            expected = ProviderStale;
        }
        SECTION("Retired source") {
            REQUIRE(f.ledger.RetireSource(f.candidate.input.source) == Ok);
            expected = SourceStale;
        }
        SECTION("Skipped deadline") {
            ++f.update.controlUpdate;
            expected = QueryStale;
        }
        SECTION("Changed listener") {
            ++response.occlusion.listener.generation;
        }
        SECTION("Invalid basic occlusion") {
            response.occlusion.value = NotFinite;
        }
        SECTION("Cancelled") {
            response.occlusion.state = AudioAcousticResultState::Cancelled;
            response.occlusion.value = 0;
            expected = Cancelled;
        }
        SECTION("Duplicate") {
            f.Tick({&response, 1});
            REQUIRE(f.report.results[0].status == Ok);
            expected = QueryStale;
        }
        f.Tick({&response, 1});
        CHECK(f.report.control.results[0].status == expected);
        CHECK(f.report.results[0].status == expected);
        CHECK(f.report.results[0].arrivals.count == 0);
    }

    TEST_CASE("Mixed path outcomes follow result order across a simultaneous source batch", "[audio][acoustic][paths]") {
        PathFixture f;
        std::array candidates{f.candidate, f.candidate};
        candidates[1].input.source.slot = 2;
        REQUIRE(f.ledger.BindSource(candidates[1].input.source) == Ok);
        f.update.candidates = candidates;
        auto first = f.Issue();
        REQUIRE(f.report.control.queries[1].status == Ok);
        auto second = first;
        const auto &query = f.report.control.queries[1].query;
        second.occlusion.query = query.id;
        second.occlusion.source = query.input.source;
        second.occlusion.value = 0.125F;
        second.state = AudioAcousticPathState::Unavailable;
        second.arrivals = {};
        const std::array responses{second, first};
        f.update.candidates = {};
        f.Tick(responses);
        REQUIRE(f.report.control.results[0].status == Ok);
        CHECK(f.report.control.results[0].applied.source.slot == 2);
        CHECK(f.report.control.results[0].applied.value == 0.125F);
        CHECK(f.report.results[0].status == ProviderUnavailable);
        CHECK(f.report.results[0].arrivals.count == 0);
        REQUIRE(f.report.control.results[1].status == Ok);
        CHECK(f.report.control.results[1].applied.source.slot == 1);
        CHECK(f.report.results[1].status == Ok);
        CHECK(f.report.results[1].arrivals.count == 2);
    }

    TEST_CASE("Invalid path batch preserves the existing report and pending query", "[audio][acoustic][paths]") {
        PathFixture f;
        auto response = f.Issue();
        auto bad = f.update;
        bad.candidates = {};
        bad.controlUpdate = 2;
        auto expected = InvalidCapabilities;
        std::array<AudioAcousticPathResult, MaximumAudioAcousticSources + 1> oversized{};
        SECTION("Too many results") {
            bad.results = oversized;
            expected = InvalidQuery;
        }
        SECTION("Excessive path limit") {
            ++bad.quality.maximumPaths;
        }
        SECTION("Invalid delay limit") {
            bad.quality.maximumDelaySeconds = NotFinite;
        }
        SECTION("Wrong feature") {
            oversized[0].occlusion.feature = AudioAcousticFeature::EnvironmentSend;
            bad.results = {oversized.data(), 1};
            expected = InvalidResult;
        }
        REQUIRE(AdvanceAudioAcousticPaths(f.ledger, bad, f.report) == expected);
        CHECK(f.report.control.activeQueries == 1);
        response.arrivals.paths[2].delaySeconds = NotFinite;
        f.Tick({&response, 1});
        REQUIRE(f.report.results[0].status == Ok);
        CHECK(f.report.results[0].arrivals.paths[2].delaySeconds == 0);
    }
}  // namespace Horo::Audio
