#include "Horo/Network/DeterministicTransport.h"
#include "Horo/Network/InterestPolicy.h"
#include "Horo/Network/ReplicationDormancy.h"
#include "Horo/Network/SpatialInterest.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <ctime>
#include <iostream>
#include <optional>
#include <vector>

namespace Horo::Network {
    namespace {
        constexpr std::size_t Peers = 16;
        constexpr std::size_t Lane = 256;
        constexpr std::size_t Objects = Peers * Lane;
        constexpr std::size_t Ticks = 128;
        constexpr std::size_t Capacity = 48;
        constexpr std::uint32_t MaxVisits = 256;
        constexpr std::uint32_t Hertz = 20;
        constexpr std::uint64_t Bytes = 96;
        constexpr ReplicationAllowance Allowance{8, 8 * Bytes, 8, 8};
        constexpr std::int64_t Origin = 4'000'000'000'000'000;

        template <typename T> T Checked(Result<T> result) {
            if (result.HasError())
                FAIL(result.ErrorValue().code.Value());
            return std::move(result).Value();
        }

        /** @brief Pin a validated project policy, with one second of initial burst credit. */
        NetworkProjectSettings Settings(const std::uint32_t packetsPerTick) {
            auto input = Checked(DefaultNetworkProjectSettings(Checked(NetworkProjectSettingsId::Create(1160))));
            auto &profile = input.profile;
            profile.maxActiveConnections = {Peers};
            profile.maxNetworkObjects = {Objects};
            profile.maxCandidatesPerConnectionPerTick = {Capacity};
            profile.maxRelevantObjectsPerConnection = {Capacity};
            profile.networkTickRate = {Hertz};
            profile.maxMessagesPerConnectionPerTick = {Allowance.messages};
            profile.maxSerializedFieldsPerConnectionPerTick = {Allowance.fields};
            profile.maxGlobalSchedulingWorkPerTick = {Peers * Allowance.workMicros};
            profile.targetBytesPerConnection = {Hertz * Bytes * packetsPerTick};
            profile.burstBytesPerConnection = {profile.targetBytesPerConnection.value};
            profile.maxEligibleStarvationTicks = {32};
            profile.enterDwellTicks = profile.exitDwellTicks = {1};
            return Checked(NetworkProjectSettings::Create(input));
        }

        /** @brief Two rows per peer, on opposite sides of the world. Lanes never overlap. */
        Math::WorldCoordinate64 Position(const std::size_t peer, const bool east, const std::int64_t offset) {
            const auto start = (east ? Origin : -Origin) + static_cast<std::int64_t>(peer) * 200'000;
            return Math::WorldCoordinate64::FromMillimeters(start + offset, 0, 0);
        }

        NetworkObjectId Object(const InterestQuery &cut, const std::size_t index) {
            return Checked(NetworkObjectId::Create(cut.authority, index + 1, 1));
        }

        SpatialInterestIndex BuildWorld(const InterestQuery &cut, std::span<SpatialInterestPoint> points) {
            for (std::size_t i = 0; i < points.size(); ++i) {
                const auto offset = static_cast<std::int64_t>(i % (Lane / 2)) * 1'000;
                points[i] = {Object(cut, i), Position(i / Lane, i % Lane >= Lane / 2, offset)};
            }
            return Checked(SpatialInterestIndex::Build({cut.session, cut.authority, cut.generation, cut.tick}, {Objects}, points));
        }

        DeterministicTransport Transport(const std::size_t peer, const ConnectionHandle link) {
            auto transport = Checked(DeterministicTransport::Create(
                {.mode = DeterministicTransportMode::Simulated,
                 .maximumScheduledDeliveries = Allowance.messages,
                 .maximumPayloadBytes = Bytes,
                 .maximumChannels = 1,
                 .budgetCapacity = {1, Allowance.messages, Allowance.bytes},
                 .budgetPolicy = {.revision = 1,
                                  .maximumActiveConnections = 1,
                                  .maximumQueuedMessages = Allowance.messages,
                                  .maximumQueuedBytes = Allowance.bytes,
                                  .maximumQueuedMessagesPerConnection = Allowance.messages,
                                  .maximumQueuedBytesPerConnection = Allowance.bytes,
                                  .maximumMessagesPerTick = Allowance.messages,
                                  .maximumBytesPerTick = Allowance.bytes,
                                  .maximumMessagesPerConnectionPerTick = Allowance.messages,
                                  .maximumBytesPerConnectionPerTick = Allowance.bytes,
                                  .saturationGraceTicks = 2},
                 .scenario =
                     {.revision = 1, .seed = 1160 + peer, .latencyTicks = 1, .lossPerTenThousand = 200, .maximumFragmentBytes = Bytes}}));
            if (transport.Open(link).HasError())
                FAIL("Scale link failed to open");
            return transport;
        }

        /** @brief Integer evidence is replayable independently of measured CPU cost. */
        struct Sample final {
            std::uint64_t visits{};
            std::uint64_t resident{};
            std::uint64_t dormant{};
            std::uint64_t entries{};
            std::uint64_t exits{};
            std::uint64_t wakes{};
            std::uint64_t deferred{};
            std::uint64_t bytes{};
            std::uint64_t losses{};
            std::uint64_t oldest{};
            std::uint64_t fairnessPpm{};
            bool operator==(const Sample &) const = default;
        };

        struct Scratch final {
            std::array<NetworkObjectId, Capacity> visible{};
            std::array<InterestPolicyFact, Capacity> facts{};
            std::array<ReplicationRoleBinding, Capacity> roles{};
            std::array<InterestRoute, Capacity> routes{};
            std::array<ReplicationActivity, Capacity> activity{};
            std::array<ReplicationCandidate, Capacity> candidates{};
            std::array<ReplicationDecision, Capacity> decisions{};
        };

        struct Peer final {
            std::size_t index;
            InterestQuery cut;
            ReplicationScheduler scheduler;
            ConnectionHandle link{Checked(ConnectionHandle::Create(0, 1))};
            DeterministicTransport transport;
            std::array<NetworkObjectId, Capacity> previous{};
            std::size_t members{};
            std::array<std::optional<ReplicationDormancy>, Lane> ledgers{};
            std::size_t inFlight{};

            Peer(const std::size_t id, const InterestQuery first, const NetworkProjectSettings &settings)
                : index(id), cut(first), scheduler(Checked(ReplicationScheduler::Create(settings, first, Allowance))),
                  transport(Transport(id, link)) {}

            /** @brief Move by half a metre per tick and teleport between the two rows at tick 65. */
            InterestPolicyResult Collect(const SpatialInterestIndex &world, const NetworkProjectSettings &settings, Scratch &work,
                                         Sample &sample) {
                auto prior = cut;
                --prior.tick;
                const auto offset = 40'000 + static_cast<std::int64_t>((cut.tick - 1) % (Ticks / 2)) * 500;
                const auto viewer = Position(index, cut.tick > Ticks / 2, offset);
                const auto projection = Checked(
                    SpatialInterest::Create(world, cut.recipient, viewer, {12'000, 13'000}, {prior, std::span(previous).first(members)}));
                InterestProviders providers;
                if (providers.Register(1, cut, projection) != InterestStatus::Complete)
                    FAIL("Spatial registration failed");
                const auto spatial = providers.Query(cut, {MaxVisits}, {Capacity}, work.visible);
                if (spatial.status != InterestStatus::Complete || spatial.objects.size() + 2 > Capacity)
                    FAIL("Spatial cut exceeded the workload envelope");
                sample.visits += spatial.costs.front().visits;
                members = spatial.objects.size();
                std::ranges::copy(spatial.objects, previous.begin());
                return Filter(spatial, settings, work);
            }

            /** @brief Merge two off-screen subscriptions with spatial candidates in stable slot order. */
            InterestPolicyResult Filter(const InterestResult &spatial, const NetworkProjectSettings &settings, Scratch &work) const {
                const auto revision = Checked(ReplicationRoleRevision::Create(1));
                const auto schema = Checked(ReplicationSchemaId::Create(1));
                const auto count = members + 2;
                for (std::size_t i = 0; i < count; ++i) {
                    const auto object = i < 2 ? Object(cut, index * Lane + i) : work.visible[i - 2];
                    if ((object.Slot() - 1) / Lane != index)
                        FAIL("Spatial query crossed a disjoint lane");
                    work.facts[i] = {object, revision, InterestAccess::Eligible, {i == 1 ? 1u : 0u}};
                    work.roles[i] = {revision, cut.session, object, schema, {1, 0}, ReplicationExecutionRole::AuthorityServer, {}, {}};
                }
                work.roles[0].autonomousOwner = cut.recipient;
                const ReplicationGroupMask subscriptions{((cut.tick - 1) / 16) % 2};
                const InterestPolicySnapshot policy{cut, subscriptions, std::span(work.facts).first(count)};
                return ApplyInterestPolicy(cut, spatial, policy, std::span(work.roles).first(count), settings, work.routes);
            }

            /** @brief Observe dirtiness every tick, including sleeping objects, and retain deferred eligibility. */
            std::size_t Prepare(const InterestPolicyResult &selection, const NetworkProjectSettings &settings, Scratch &work,
                                Sample &sample) {
                if (selection.status != InterestStatus::Complete)
                    FAIL("Policy rejected a complete spatial cut");
                std::array<bool, Lane> present{};
                std::size_t count{};
                for (const auto &route : selection.routes) {
                    const auto object = route.authority.object;
                    const auto slot = (object.Slot() - 1) % Lane;
                    present[slot] = true;
                    auto &ledger = ledgers[slot];
                    if (!ledger)
                        ledger.emplace(Checked(ReplicationDormancy::Create(settings, cut, object, {{1}, {3}, {5}})));
                    const auto revision = slot % 4 == 0 ? 1 + (cut.tick - 1) / 16 : cut.tick;
                    const auto proximity = slot % 2 == 0 ? ReplicationProximity::Near : ReplicationProximity::Distant;
                    const ReplicationActivity activity{route.authority, 1, revision, proximity};
                    const auto state = Checked(ledger->Evaluate(cut, activity));
                    ++sample.resident;
                    sample.entries += state.wake == ReplicationWake::Entry;
                    sample.wakes += state.wake == ReplicationWake::Changed;
                    sample.dormant += state.frequency == ReplicationFrequency::Dormant;
                    if (!state.eligibleSince)
                        continue;
                    work.activity[count] = activity;
                    const auto traffic = state.required ? ReplicationTraffic::Spawn : ReplicationTraffic::State;
                    work.candidates[count++] = {object, traffic, *state.eligibleSince, 1, 1, Bytes, 1, 1};
                    sample.oldest = std::max(sample.oldest, cut.tick - *state.eligibleSince);
                }
                for (std::size_t i = 0; i < Lane; ++i) {
                    if (!present[i] && ledgers[i]) {
                        ledgers[i]->Shutdown();
                        ledgers[i].reset();
                        ++sample.exits;
                    }
                }
                return count;
            }

            void Drain(const std::uint64_t tick) {
                std::array<DeterministicTransportEvent, Allowance.messages> events{};
                const auto received = Checked(transport.Advance(tick, events));
                if (received != inFlight)
                    FAIL("Transport did not drain all scheduled copies at one tick");
                for (const auto &event : std::span(events).first(received))
                    if (event.kind != DeterministicTransportEventKind::Packet || event.connection != link || event.payload.size() != Bytes)
                        FAIL("Unexpected event, occurrence or payload length");
                inFlight = 0;
            }

            /** @brief Model exact queue handoff, retrying a simulated loss from retained eligibility. */
            std::uint64_t Dispatch(const std::size_t count, Scratch &work, Sample &sample) {
                const auto result = Checked(scheduler.Schedule(cut, std::span(work.candidates).first(count), work.decisions));
                if (result.selected + result.deferred != count || result.selected > Allowance.messages || result.bytes > Allowance.bytes ||
                    result.fields > Allowance.fields || result.workMicros > Allowance.workMicros ||
                    result.bytes != result.selected * Bytes || result.missedDeadlines)
                    FAIL("Per-peer budget, record accounting or eligible service bound violated");
                sample.deferred += result.deferred;
                sample.bytes += result.bytes;
                const std::array<std::byte, Bytes> payload{};
                for (const auto &decision : std::span(work.decisions).first(count)) {
                    if (decision.status != ReplicationSelection::Selected)
                        continue;
                    if (decision.sourceIndex >= count || decision.object != work.candidates[decision.sourceIndex].object)
                        FAIL("Unbound scheduler decision");
                    const auto sent = Checked(transport.Send(link, ChannelId{}, TransportTrafficClass::Reliable, 0, payload));
                    if (sent.outcome == DeterministicSendOutcome::SimulatedLoss) {
                        ++sample.losses;
                        continue;
                    }
                    auto &ledger = ledgers[(decision.object.Slot() - 1) % Lane];
                    if (!ledger || sent.outcome != DeterministicSendOutcome::Scheduled ||
                        ledger->CommitSent(cut, work.activity[decision.sourceIndex], decision).HasError())
                        FAIL("Selected record lost its queue handoff");
                    ++inFlight;
                }
                return inFlight;
            }
        };

        struct Run final {
            std::array<Sample, Ticks> samples{};
            std::array<std::uint64_t, Ticks> cpuMicros{};
        };

        Run Exercise(const NetworkProjectSettings &settings, const bool reverse) {
            Run run;
            InterestQuery cut{Checked(NetworkSessionGeneration::Create(1)), Checked(ReplicationAuthorityEpoch::Create(1)), {}, 1, 1};
            std::vector<SpatialInterestPoint> points(Objects);
            std::vector<Peer> peers;
            peers.reserve(Peers);
            for (std::size_t id = 0; id < Peers; ++id) {
                cut.recipient = Checked(NetworkPeerId::Create(id + 1));
                peers.emplace_back(id, cut, settings);
            }
            Scratch work;
            for (std::size_t i = 0; i < Ticks; ++i) {
                const auto start = std::clock();
                cut.tick = i + 1;
                const auto world = BuildWorld(cut, points);
                auto &sample = run.samples[i];
                std::uint64_t total{}, squares{};
                for (std::size_t p = 0; p < Peers; ++p) {
                    auto &peer = peers[reverse ? Peers - p - 1 : p];
                    peer.cut.tick = cut.tick;
                    peer.Drain(cut.tick);
                    const auto selection = peer.Collect(world, settings, work, sample);
                    const auto count = peer.Prepare(selection, settings, work, sample);
                    const auto accepted = peer.Dispatch(count, work, sample);
                    total += accepted;
                    squares += accepted * accepted;
                }
                sample.fairnessPpm = squares == 0 ? 0 : 1'000'000 * total * total / (Peers * squares);
                const auto stop = std::clock();
                if (start != static_cast<std::clock_t>(-1) && stop != static_cast<std::clock_t>(-1) && stop >= start)
                    run.cpuMicros[i] = static_cast<std::uint64_t>(stop - start) * 1'000'000 / CLOCKS_PER_SEC;
            }
            for (auto &peer : peers) {
                peer.Drain(Ticks + 1);
                auto replaced = peer.cut;
                ++replaced.generation;
                ++replaced.tick;
                REQUIRE(peer.scheduler.Schedule(replaced, {}, {}).HasError());
                REQUIRE(Checked(peer.transport.Close(peer.link)) == 0);
                std::array<DeterministicTransportEvent, 1> terminal{};
                REQUIRE(Checked(peer.transport.Advance(Ticks + 2, terminal)) == 1);
                REQUIRE(terminal.front().kind == DeterministicTransportEventKind::Disconnected);
                REQUIRE(terminal.front().connection == peer.link);
                REQUIRE(peer.transport.Shutdown() == 0);
            }
            return run;
        }

        /** @brief Nearest-rank percentiles across whole-world ticks. Timings are evidence only. */
        void Report(const char *label, std::array<std::uint64_t, Ticks> values) {
            std::ranges::sort(values);
            std::cout << ' ' << label << '=';
            for (const auto percentile : {50u, 95u, 99u})
                std::cout << values[(percentile * Ticks + 99) / 100 - 1] << (percentile == 99 ? "" : "/");
        }

        template <typename Projection> void Report(const Run &run, const char *label, Projection project) {
            std::array<std::uint64_t, Ticks> values{};
            std::ranges::transform(run.samples, values.begin(), project);
            Report(label, values);
        }
    }  // namespace

    TEST_CASE("Replication scale preserves peer budgets across movement, sleep, losses and teleport", "[network][qualification][scale]") {
        for (const auto rate : {8u, 2u}) {
            CAPTURE(rate);
            const auto settings = Settings(rate);
            const auto run = Exercise(settings, false);
            const auto replay = Exercise(settings, true);
            REQUIRE(run.samples == replay.samples);
            CHECK(run.samples[0].resident == 26 * Peers);
            CHECK(run.samples[1].exits == 0);
            CHECK(run.samples[2].entries == Peers);
            CHECK(run.samples[3].exits == Peers);
            CHECK(run.samples[Ticks / 2].exits >= Peers * 24);
            CHECK(run.samples[Ticks / 2].entries >= Peers * 24);
            CHECK(std::ranges::any_of(run.samples, &Sample::dormant));
            CHECK(std::ranges::any_of(run.samples, &Sample::wakes));
            CHECK(std::ranges::any_of(run.samples, &Sample::deferred));
            CHECK(std::ranges::any_of(run.samples, &Sample::losses));
            std::uint64_t bytes{}, losses{};
            for (const auto &sample : run.samples) {
                bytes += sample.bytes;
                losses += sample.losses;
                REQUIRE(sample.visits <= Peers * MaxVisits);
                REQUIRE(sample.resident <= Peers * Capacity);
                REQUIRE(sample.fairnessPpm >= 800'000);
            }
            const auto limit = Peers * (settings.Profile().burstBytesPerConnection.value + (Ticks - 1) * rate * Bytes);
            REQUIRE(bytes == std::min(limit, Peers * Ticks * Allowance.bytes));
            std::cout << "NET-006.9 packets_per_tick=" << rate << " peers=" << Peers << " objects=" << Objects << " ticks=" << Ticks
                      << " fixture_bytes=" << Peers * sizeof(Peer) + Objects * sizeof(SpatialInterestPoint) + sizeof(Scratch)
                      << " total_bytes=" << bytes << " total_lost=" << losses
                      << " min_jain_ppm=" << std::ranges::min(run.samples, {}, &Sample::fairnessPpm).fairnessPpm
                      << " max_age=" << std::ranges::max(run.samples, {}, &Sample::oldest).oldest << " p50/p95/p99";
            Report("cpu_us", run.cpuMicros);
            Report(run, "active_ledger_bytes", [](const Sample &sample) {
                return sample.resident * sizeof(ReplicationDormancy);
            });
            Report(run, "visits", &Sample::visits);
            Report(run, "scheduled_bytes", &Sample::bytes);
            Report(run, "simulated_losses", &Sample::losses);
            Report(run, "oldest_ticks", &Sample::oldest);
            Report(run, "jain_ppm", &Sample::fairnessPpm);
            Report(run, "deferred", &Sample::deferred);
            std::cout << '\n';
        }
    }
}  // namespace Horo::Network
