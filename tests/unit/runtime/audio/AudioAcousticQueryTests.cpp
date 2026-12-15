#include "AllocationProbe.h"
#include "Horo/Audio/AudioAcousticQuery.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <utility>

namespace Horo::Audio {
    namespace {
        template <typename Id> Id StableId(const std::uint64_t value) {
            auto created = Id::Create(value);
            REQUIRE(created.HasValue());
            return std::move(created).Value();
        }

        AudioAcousticProviderCapabilities Capabilities(const std::uint64_t provider = 1, const std::uint64_t generation = 1) {
            AudioAcousticProviderCapabilities capabilities;
            capabilities.provider = StableId<AudioAcousticProviderId>(provider);
            capabilities.generation = generation;
            capabilities.features[static_cast<std::size_t>(AudioAcousticFeature::Occlusion)] = true;
            capabilities.maximumOutstandingQueries = 2;
            capabilities.minimumUpdateInterval = 3;
            capabilities.maximumSmoothingUpdates = 8;
            return capabilities;
        }

        AudioAcousticQueryInput Input(const AudioRuntimeId owner, const std::uint32_t slot = 1, const std::uint32_t generation = 1,
                                      const std::uint64_t update = 1) {
            return {.source = {owner, slot, generation},
                    .listener = {owner, 1, 1},
                    .sourcePosition = {1.0F, 2.0F, 3.0F},
                    .listenerPosition = {4.0F, 5.0F, 6.0F},
                    .feature = AudioAcousticFeature::Occlusion,
                    .controlUpdate = update,
                    .smoothingUpdates = 4};
        }

        AudioAcousticResult ValueResult(const AudioAcousticQuery &query, const float value = 0.5F) {
            return {.query = query.id,
                    .provider = query.provider,
                    .providerGeneration = query.providerGeneration,
                    .source = query.input.source,
                    .listener = query.input.listener,
                    .feature = query.input.feature,
                    .state = AudioAcousticResultState::Value,
                    .value = value};
        }

        TEST_CASE("Acoustic provider declarations reject invalid versions identities and bounds", "[audio][acoustic]") {
            auto capabilities = Capabilities();
            REQUIRE(ValidateAudioAcousticProviderCapabilities(capabilities));
            AudioAcousticQueryLedger ledger(StableId<AudioRuntimeId>(7));
            REQUIRE(ledger.ConfigureProvider(capabilities) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.ConfigureProvider(capabilities) == AudioAcousticStatus::Ok);
            capabilities.maximumOutstandingQueries = MaximumAudioAcousticSources + 1;
            REQUIRE_FALSE(ValidateAudioAcousticProviderCapabilities(capabilities));
            REQUIRE(ledger.ConfigureProvider(capabilities) == AudioAcousticStatus::InvalidCapabilities);
            capabilities = Capabilities();
            capabilities.contractVersion = 2;
            REQUIRE_FALSE(ValidateAudioAcousticProviderCapabilities(capabilities));
            capabilities = Capabilities();
            capabilities.features.fill(false);
            REQUIRE_FALSE(ValidateAudioAcousticProviderCapabilities(capabilities));
            capabilities = Capabilities();
            capabilities.generation = 0;
            REQUIRE_FALSE(ValidateAudioAcousticProviderCapabilities(capabilities));
            capabilities = Capabilities();
            capabilities.minimumUpdateInterval = 0;
            REQUIRE_FALSE(ValidateAudioAcousticProviderCapabilities(capabilities));
            capabilities = Capabilities();
            capabilities.maximumSmoothingUpdates = MaximumAudioAcousticSmoothingUpdates + 1;
            REQUIRE_FALSE(ValidateAudioAcousticProviderCapabilities(capabilities));
        }

        TEST_CASE("Acoustic queries preserve frequency smoothing and typed terminal failures", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(7);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            auto input = Input(owner);
            REQUIRE(ledger.BindSource(input.source) == AudioAcousticStatus::Ok);
            const auto first = ledger.BeginQuery(input);
            REQUIRE(first.status == AudioAcousticStatus::Ok);
            REQUIRE(first.query.id.IsValid());
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::QueryPending);
            const auto accepted = ledger.AcceptResult(ValueResult(first.query, 0.25F));
            REQUIRE(accepted.status == AudioAcousticStatus::Ok);
            REQUIRE(accepted.applied.source == input.source);
            REQUIRE(accepted.applied.value == 0.25F);
            REQUIRE(accepted.applied.smoothingUpdates == 4);
            REQUIRE(ledger.AcceptResult(ValueResult(first.query)).status == AudioAcousticStatus::QueryStale);
            input.controlUpdate = 3;
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::TooFrequent);
            input.controlUpdate = 4;
            const auto second = ledger.BeginQuery(input);
            REQUIRE(second.status == AudioAcousticStatus::Ok);
            REQUIRE(second.query.id.sequence > first.query.id.sequence);
            auto unavailable = ValueResult(second.query);
            unavailable.state = AudioAcousticResultState::Unavailable;
            unavailable.value = 0.0F;
            REQUIRE(ledger.AcceptResult(unavailable).status == AudioAcousticStatus::ProviderUnavailable);
            input.controlUpdate = 7;
            const auto third = ledger.BeginQuery(input);
            REQUIRE(third.status == AudioAcousticStatus::Ok);
            auto cancelled = ValueResult(third.query);
            cancelled.state = AudioAcousticResultState::Cancelled;
            cancelled.value = 0.0F;
            REQUIRE(ledger.AcceptResult(cancelled).status == AudioAcousticStatus::Cancelled);
            input.controlUpdate = 10;
            const auto fourth = ledger.BeginQuery(input);
            REQUIRE(fourth.status == AudioAcousticStatus::Ok);
            auto timedOut = ValueResult(fourth.query);
            timedOut.state = AudioAcousticResultState::TimedOut;
            timedOut.value = 0.0F;
            REQUIRE(ledger.AcceptResult(timedOut).status == AudioAcousticStatus::TimedOut);
        }

        TEST_CASE("Reused acoustic source slots reject old generations and late results", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(9);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            const auto oldInput = Input(owner);
            REQUIRE(ledger.BindSource(oldInput.source) == AudioAcousticStatus::Ok);
            const auto oldQuery = ledger.BeginQuery(oldInput);
            REQUIRE(oldQuery.status == AudioAcousticStatus::Ok);
            REQUIRE(ledger.RetireSource(oldInput.source) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.BindSource(oldInput.source) == AudioAcousticStatus::SourceStale);
            const auto newInput = Input(owner, 1, 2);
            REQUIRE(ledger.BindSource(newInput.source) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.AcceptResult(ValueResult(oldQuery.query)).status == AudioAcousticStatus::SourceStale);
            REQUIRE(ledger.BeginQuery(oldInput).status == AudioAcousticStatus::SourceStale);
            const auto newQuery = ledger.BeginQuery(newInput);
            REQUIRE(newQuery.status == AudioAcousticStatus::Ok);
            REQUIRE(ledger.AcceptResult(ValueResult(newQuery.query)).status == AudioAcousticStatus::Ok);
            REQUIRE(ledger.BindSource(oldInput.source) == AudioAcousticStatus::SourceStale);
            REQUIRE(ledger.RetireSource(oldInput.source) == AudioAcousticStatus::SourceStale);
        }

        TEST_CASE("Provider replacement invalidates pending acoustic results without source resurrection", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(10);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            auto input = Input(owner);
            REQUIRE(ledger.BindSource(input.source) == AudioAcousticStatus::Ok);
            const auto oldQuery = ledger.BeginQuery(input);
            REQUIRE(oldQuery.status == AudioAcousticStatus::Ok);
            auto changedSameGeneration = Capabilities();
            changedSameGeneration.minimumUpdateInterval = 4;
            REQUIRE(ledger.ConfigureProvider(changedSameGeneration) == AudioAcousticStatus::ProviderStale);
            REQUIRE(ledger.ConfigureProvider(Capabilities(1, 2)) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.AcceptResult(ValueResult(oldQuery.query)).status == AudioAcousticStatus::ProviderStale);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::ProviderStale);
            input.controlUpdate = 4;
            const auto current = ledger.BeginQuery(input);
            REQUIRE(current.status == AudioAcousticStatus::Ok);
            REQUIRE(current.query.providerGeneration == 2);
            REQUIRE(ledger.AcceptResult(ValueResult(current.query)).status == AudioAcousticStatus::Ok);
        }

        TEST_CASE("Acoustic source generation advance invalidates a pending result without explicit retirement", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(15);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            const auto prior = Input(owner);
            REQUIRE(ledger.BindSource(prior.source) == AudioAcousticStatus::Ok);
            const auto query = ledger.BeginQuery(prior);
            REQUIRE(query.status == AudioAcousticStatus::Ok);
            const auto replacement = Input(owner, 1, 2);
            REQUIRE(ledger.BindSource(replacement.source) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.AcceptResult(ValueResult(query.query)).status == AudioAcousticStatus::SourceStale);
            REQUIRE(ledger.BeginQuery(replacement).status == AudioAcousticStatus::Ok);
        }

        TEST_CASE("Malformed acoustic results never consume the valid pending query", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(11);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            const auto input = Input(owner);
            REQUIRE(ledger.BindSource(input.source) == AudioAcousticStatus::Ok);
            const auto query = ledger.BeginQuery(input);
            REQUIRE(query.status == AudioAcousticStatus::Ok);
            auto bad = ValueResult(query.query);
            bad.value = std::numeric_limits<float>::quiet_NaN();
            REQUIRE(ledger.AcceptResult(bad).status == AudioAcousticStatus::InvalidResult);
            bad = ValueResult(query.query);
            bad.listener.generation = 2;
            REQUIRE(ledger.AcceptResult(bad).status == AudioAcousticStatus::InvalidResult);
            bad = ValueResult(query.query);
            bad.feature = static_cast<AudioAcousticFeature>(255);
            REQUIRE(ledger.AcceptResult(bad).status == AudioAcousticStatus::InvalidResult);
            bad = ValueResult(query.query);
            bad.value = 1.5F;
            REQUIRE(ledger.AcceptResult(bad).status == AudioAcousticStatus::InvalidResult);
            bad = ValueResult(query.query);
            bad.query.sequence += 1;
            REQUIRE(ledger.AcceptResult(bad).status == AudioAcousticStatus::QueryStale);
            REQUIRE(ledger.AcceptResult(ValueResult(query.query)).status == AudioAcousticStatus::Ok);
        }

        TEST_CASE("Acoustic query admission enforces identities features and fixed outstanding capacity", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(12);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.BeginQuery(Input(owner)).status == AudioAcousticStatus::ProviderUnavailable);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            auto input = Input(owner);
            REQUIRE(ledger.BindSource(input.source) == AudioAcousticStatus::Ok);
            input.feature = AudioAcousticFeature::EnvironmentSend;
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::Unsupported);
            input.feature = AudioAcousticFeature::Occlusion;
            input.listener.owner = StableId<AudioRuntimeId>(13);
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::InvalidQuery);
            input.listener.owner = owner;
            input.sourcePosition.x = std::numeric_limits<float>::infinity();
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::InvalidQuery);
            input.sourcePosition.x = 1.0F;
            input.smoothingUpdates = 9;
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::InvalidQuery);
            input.smoothingUpdates = 4;
            REQUIRE(ledger.BeginQuery(input).status == AudioAcousticStatus::Ok);
            const auto second = Input(owner, 2);
            REQUIRE(ledger.BindSource(second.source) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.BeginQuery(second).status == AudioAcousticStatus::Ok);
            const auto third = Input(owner, 3);
            REQUIRE(ledger.BindSource(third.source) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.BeginQuery(third).status == AudioAcousticStatus::CapacityExceeded);
            REQUIRE(ledger.RetireSource(input.source) == AudioAcousticStatus::Ok);
            REQUIRE(ledger.BeginQuery(third).status == AudioAcousticStatus::Ok);
            REQUIRE(ledger.BindSource(Input(owner, MaximumAudioAcousticSources + 1).source) == AudioAcousticStatus::InvalidSource);
        }

        TEST_CASE("Acoustic ledger preparation never executes a provider callback", "[audio][acoustic]") {
            const AudioRuntimeId owner = StableId<AudioRuntimeId>(14);
            AudioAcousticQueryLedger ledger(owner);
            REQUIRE(ledger.ConfigureProvider(Capabilities()) == AudioAcousticStatus::Ok);
            const auto input = Input(owner);
            REQUIRE(ledger.BindSource(input.source) == AudioAcousticStatus::Ok);
            unsigned providerCalls = 0;
            const auto provider = [&providerCalls](const AudioAcousticQuery &query) {
                ++providerCalls;
                return ValueResult(query);
            };
            const auto prepared = ledger.BeginQuery(input);
            REQUIRE(prepared.status == AudioAcousticStatus::Ok);
            REQUIRE(providerCalls == 0);
            const auto result = provider(prepared.query);  // Host-side stand-in for a non-RT provider dispatch.
            REQUIRE(providerCalls == 1);
            REQUIRE(ledger.AcceptResult(result).status == AudioAcousticStatus::Ok);
        }

        struct BudgetFixture final {
            AudioRuntimeId owner{StableId<AudioRuntimeId>(16)};
            AudioAcousticQueryLedger ledger{owner};
            std::array<AudioAcousticCandidate, 3> candidates{{{Input(owner, 1)}, {Input(owner, 2)}, {Input(owner, 3)}}};
            AudioAcousticReport report;
            AudioAcousticUpdate update{.controlUpdate = 1,
                                       .elapsedMilliseconds = 10,
                                       .listener = candidates[0].input.listener,
                                       .budget = {.maximumQueriesPerUpdate = 1, .maximumValueAgeUpdates = 4, .fallbackSmoothingUpdates = 3},
                                       .results = {},
                                       .candidates = candidates};

            BudgetFixture() {
                auto provider = Capabilities();
                provider.minimumUpdateInterval = 1;
                provider.features.fill(true);
                REQUIRE(ledger.ConfigureProvider(provider) == AudioAcousticStatus::Ok);
                for (const auto &candidate : candidates)
                    REQUIRE(ledger.BindSource(candidate.input.source) == AudioAcousticStatus::Ok);
            }

            void Tick(const std::span<const AudioAcousticResult> results = {}) {
                update.results = results;
                for (auto &candidate : candidates)
                    candidate.input.controlUpdate = update.controlUpdate;
                const auto before = Tests::AllocationProbe::Count();
                const auto status = ledger.Advance(update, report);
                const auto after = Tests::AllocationProbe::Count();
                REQUIRE(status == AudioAcousticStatus::Ok);
                REQUIRE(after == before);
                ++update.controlUpdate;
                update.elapsedMilliseconds += 10;
            }
        };

        TEST_CASE("Acoustic overload follows priority, oldest issuance and stable slot order", "[audio][acoustic][budget]") {
            using enum AudioAcousticStatus;
            BudgetFixture f;
            f.candidates[2].priority = 200;
            f.Tick();
            REQUIRE(f.report.queries[2].status == Ok);
            REQUIRE(f.report.queries[2].query.id.sequence == 1);
            REQUIRE(f.report.queries[0].status == BudgetExceeded);
            REQUIRE(f.report.queries[1].status == BudgetExceeded);
            REQUIRE(f.report.activeQueries == 1);
            REQUIRE(f.report.budgetDrops == 2);
            const auto response = ValueResult(f.report.queries[2].query);
            f.candidates[2].priority = 128;
            std::ranges::reverse(f.candidates);
            f.Tick({&response, 1});
            REQUIRE(f.report.queries[2].query.input.source.slot == 1);
            REQUIRE(f.report.queries[2].query.id.sequence == 2);
            REQUIRE(f.report.oldestValueAgeMilliseconds == 10);
            f.Tick();
            REQUIRE(f.report.queries[1].query.input.source.slot == 2);
            REQUIRE(f.report.timedOutCount == 1);
            REQUIRE(f.report.timedOut[0].sequence == 2);
            REQUIRE(f.report.deadlineAgeMilliseconds == 10);
            REQUIRE(f.report.deadlineMisses == 1);
            REQUIRE(f.report.fallbackCount == 0);
            f.update.budget.maximumQueriesPerUpdate = 3;
            f.update.budget.minimumUpdateInterval = 2;
            f.Tick();
            REQUIRE(f.report.queries[1].status == TooFrequent);
            REQUIRE(f.report.activeQueries == 2);
            f.update.budget.minimumUpdateInterval = 1;
            f.Tick();
            REQUIRE(f.report.queries[0].status == CapacityExceeded);
            REQUIRE(f.report.activeQueries == 2);
            REQUIRE(f.report.budgetDrops == 1);
        }

        TEST_CASE("A missed acoustic deadline retires the query and ramps only its feature to neutral", "[audio][acoustic][budget]") {
            using enum AudioAcousticStatus;
            BudgetFixture f;
            f.update.candidates = std::span(f.candidates).first(1);
            f.Tick();
            auto result = ValueResult(f.report.queries[0].query, 0.8F);
            f.Tick({&result, 1});
            REQUIRE(f.report.results[0].status == Ok);
            REQUIRE(f.report.results[0].applied.value == 0.8F);
            result = ValueResult(f.report.queries[0].query);
            f.update.budget.maximumQueriesPerUpdate = 0;
            SECTION("All responses missing") {
                f.Tick();
            }
            SECTION("Provider explicitly timed out") {
                result.state = AudioAcousticResultState::TimedOut;
                result.value = 0;
                f.Tick({&result, 1});
                REQUIRE(f.report.results[0].status == TimedOut);
            }
            SECTION("Control skipped a frame") {
                ++f.update.controlUpdate;
                f.Tick({&result, 1});
                REQUIRE(f.report.results[0].status == QueryStale);
            }
            REQUIRE(f.report.activeQueries == 0);
            REQUIRE(f.report.deadlineMisses == 1);
            REQUIRE(f.report.timedOutCount == 1);
            REQUIRE(f.report.timedOut[0] == result.query);
            REQUIRE(f.report.fallbackCount == 1);
            const auto &ramp = f.report.fallbacks[0];
            REQUIRE(ramp.reason == TimedOut);
            REQUIRE(ramp.target.source == result.source);
            REQUIRE(ramp.target.listener == result.listener);
            REQUIRE(ramp.target.feature == result.feature);
            REQUIRE(ramp.target.smoothingUpdates == 3);
            REQUIRE(ramp.target.value == 0.0F);
            REQUIRE(ramp.ageMilliseconds == 20);
            f.Tick({&result, 1});
            REQUIRE(f.report.results[0].status == QueryStale);
            REQUIRE(f.report.fallbackCount == 0);
            REQUIRE(f.report.deadlineMisses == 1);
        }

        TEST_CASE("Age-driven acoustic fallback survives budget starvation without cross-feature contamination",
                  "[audio][acoustic][budget]") {
            using enum AudioAcousticStatus;
            BudgetFixture f;
            f.update.candidates = std::span(f.candidates).first(1);
            f.update.budget.maximumValueAgeUpdates = 2;
            f.Tick();
            auto result = ValueResult(f.report.queries[0].query);
            f.candidates[0].input.feature = AudioAcousticFeature::EnvironmentSend;
            f.Tick({&result, 1});
            result = ValueResult(f.report.queries[0].query);
            f.update.budget.maximumQueriesPerUpdate = 0;
            f.Tick({&result, 1});
            REQUIRE(f.report.fallbackCount == 0);
            REQUIRE(f.report.oldestValueAgeMilliseconds == 20);
            f.update.elapsedMilliseconds = 65;
            f.Tick();
            REQUIRE(f.report.fallbackCount == 1);
            REQUIRE(f.report.fallbacks[0].target.feature == AudioAcousticFeature::Occlusion);
            REQUIRE(f.report.fallbacks[0].reason == ValueExpired);
            REQUIRE(f.report.fallbacks[0].ageMilliseconds == 55);
            f.Tick();
            REQUIRE(f.report.fallbackCount == 1);
            REQUIRE(f.report.fallbacks[0].target.feature == AudioAcousticFeature::EnvironmentSend);
            REQUIRE(f.report.fallbacks[0].ageMilliseconds == 55);
            REQUIRE(f.report.deadlineMisses == 0);
        }

        TEST_CASE("Acoustic budget invalidations isolate stale listeners, sources, cancellations and providers",
                  "[audio][acoustic][budget]") {
            using enum AudioAcousticStatus;
            BudgetFixture f;
            f.update.candidates = std::span(f.candidates).first(1);
            f.Tick();
            auto result = ValueResult(f.report.queries[0].query);
            f.Tick({&result, 1});
            result = ValueResult(f.report.queries[0].query);
            SECTION("Replacement provider") {
                REQUIRE(f.ledger.ConfigureProvider(Capabilities(1, 2)) == Ok);
                f.Tick({&result, 1});
                REQUIRE(f.report.results[0].status == ProviderStale);
                REQUIRE(f.report.fallbackCount == 1);
                REQUIRE(f.report.fallbacks[0].reason == ProviderStale);
            }
            SECTION("Replacement listener") {
                ++f.update.listener.generation;
                f.candidates[0].input.listener = f.update.listener;
                f.Tick({&result, 1});
                REQUIRE(f.report.results[0].status == QueryStale);
                REQUIRE(f.report.fallbackCount == 0);
            }
            SECTION("Source slot reuse") {
                REQUIRE(f.ledger.RetireSource(result.source) == Ok);
                ++f.candidates[0].input.source.generation;
                REQUIRE(f.ledger.BindSource(f.candidates[0].input.source) == Ok);
                f.Tick({&result, 1});
                REQUIRE(f.report.results[0].status == SourceStale);
                REQUIRE(f.report.fallbackCount == 0);
            }
            SECTION("Cancellation") {
                result.state = AudioAcousticResultState::Cancelled;
                result.value = 0;
                f.Tick({&result, 1});
                REQUIRE(f.report.results[0].status == Cancelled);
                REQUIRE(f.report.activeQueries == 1);
            }
            REQUIRE(f.report.deadlineMisses == 0);
        }

        TEST_CASE("Invalid acoustic batches preserve prior work and scalar calls cannot evade budget limits", "[audio][acoustic][budget]") {
            using enum AudioAcousticStatus;
            BudgetFixture f;
            f.Tick();
            const auto response = ValueResult(f.report.queries[0].query);
            REQUIRE(f.ledger.BeginQuery(f.candidates[1].input).status == ModeMismatch);
            REQUIRE(f.ledger.AcceptResult(response).status == ModeMismatch);
            for (auto &candidate : f.candidates)
                candidate.input.controlUpdate = f.update.controlUpdate;
            auto duplicate = f.candidates;
            duplicate[1] = duplicate[0];
            f.update.candidates = duplicate;
            REQUIRE(f.ledger.Advance(f.update, f.report) == InvalidQuery);
            f.update.candidates = f.candidates;
            f.update.elapsedMilliseconds = 9;
            REQUIRE(f.ledger.Advance(f.update, f.report) == InvalidQuery);
            f.update.elapsedMilliseconds = 20;
            f.update.budget.minimumUpdateInterval = 0;
            REQUIRE(f.ledger.Advance(f.update, f.report) == InvalidCapabilities);
            REQUIRE(f.report.queries[0].query.id == response.query);
            f.update.budget.minimumUpdateInterval = 1;
            f.Tick({&response, 1});
            REQUIRE(f.report.results[0].status == Ok);
            REQUIRE(f.report.deadlineMisses == 0);
        }

        TEST_CASE("An entire acoustic profile expires every feature safely at the control clock boundary", "[audio][acoustic][budget]") {
            using enum AudioAcousticStatus;
            const auto owner = StableId<AudioRuntimeId>(18);
            AudioAcousticQueryLedger ledger(owner);
            auto provider = Capabilities();
            provider.minimumUpdateInterval = 1;
            provider.maximumOutstandingQueries = MaximumAudioAcousticSources;
            provider.features.fill(true);
            REQUIRE(ledger.ConfigureProvider(provider) == Ok);
            std::array<AudioAcousticCandidate, MaximumAudioAcousticSources> candidates{};
            std::array<AudioAcousticResult, MaximumAudioAcousticSources> results{};
            for (std::uint32_t i = 0; i < candidates.size(); ++i) {
                candidates[i].input = Input(owner, i + 1);
                REQUIRE(ledger.BindSource(candidates[i].input.source) == Ok);
            }
            AudioAcousticReport report;
            AudioAcousticUpdate update{.controlUpdate = 1,
                                       .elapsedMilliseconds = 1,
                                       .listener = candidates[0].input.listener,
                                       .budget = {.maximumValueAgeUpdates = 8},
                                       .results = {},
                                       .candidates = candidates};
            for (const auto feature :
                 {AudioAcousticFeature::Occlusion, AudioAcousticFeature::Obstruction, AudioAcousticFeature::EnvironmentSend}) {
                for (auto &candidate : candidates) {
                    candidate.input.controlUpdate = update.controlUpdate;
                    candidate.input.feature = feature;
                }
                REQUIRE(ledger.Advance(update, report) == Ok);
                REQUIRE(report.activeQueries == candidates.size());
                for (std::size_t i = 0; i < results.size(); ++i)
                    results[i] = ValueResult(report.queries[i].query);
                update.results = results;
                ++update.controlUpdate;
                ++update.elapsedMilliseconds;
            }
            update.candidates = {};
            REQUIRE(ledger.Advance(update, report) == Ok);
            REQUIRE(report.fallbackCount == 0);
            update.results = {};
            update.controlUpdate = update.elapsedMilliseconds = std::numeric_limits<std::uint64_t>::max();
            REQUIRE(ledger.Advance(update, report) == Ok);
            REQUIRE(report.fallbackCount == report.fallbacks.size());
            REQUIRE(report.oldestValueAgeMilliseconds == update.elapsedMilliseconds - 1);
            REQUIRE(report.deadlineMisses == 0);
            REQUIRE(ledger.Advance(update, report) == InvalidQuery);
        }
    }  // namespace
}  // namespace Horo::Audio
