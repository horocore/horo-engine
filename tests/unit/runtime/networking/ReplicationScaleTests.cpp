#include "Horo/Network/DeterministicTransport.h"
#include "Horo/Network/InterestPolicy.h"
#include "Horo/Network/ReplicationDormancy.h"
#include "Horo/Network/ReplicationWorldBudget.h"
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
        constexpr std::uint32_t LatencyTicks = 1;
        constexpr std::uint32_t LossPerTenThousand = 200;
        constexpr std::uint64_t Bytes = 96;
        constexpr ReplicationAllowance Allowance{8, 8 * Bytes, 8, 8};
        constexpr std::uint64_t FullWork = Peers * Allowance.workMicros;
        constexpr std::uint64_t ContendedWork = Peers * 4 + 3;
        constexpr std::int64_t Origin = 4'000'000'000'000'000;

        template <typename T> T Checked(Result<T> result) {
            if (result.HasError())
                FAIL(result.ErrorValue().code.Value());
            return std::move(result).Value();
        }

        struct Workload {
            std::uint32_t packetsPerTick;
            std::uint64_t worldWork;
            bool overlap{};
        };

        /** @brief Pin a validated project policy, with one second of initial burst credit. */
        NetworkProjectSettings Settings(const Workload workload) {
            auto input = Checked(DefaultNetworkProjectSettings(Checked(NetworkProjectSettingsId::Create(1160))));
            auto &profile = input.profile;
            profile.maxActiveConnections = {Peers};
            profile.maxNetworkObjects = {Objects};
            profile.maxCandidatesPerConnectionPerTick = {Capacity};
            profile.maxRelevantObjectsPerConnection = {Capacity};
            profile.networkTickRate = {Hertz};
            profile.maxMessagesPerConnectionPerTick = {Allowance.messages};
            profile.maxSerializedFieldsPerConnectionPerTick = {Allowance.fields};
            profile.maxGlobalInterestWorkPerTick = {Peers * MaxVisits};
            profile.maxGlobalCaptureWorkPerTick = {Peers * Capacity};
            profile.maxCapturedObjectsPerTick = {Peers * Capacity};
            profile.maxGlobalSchedulingWorkPerTick = {workload.worldWork};
            profile.targetBytesPerConnection = {Hertz * Bytes * workload.packetsPerTick};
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
            auto transport =
                Checked(DeterministicTransport::Create({.mode = DeterministicTransportMode::Simulated,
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
                                                        .scenario = {.revision = 1,
                                                                     .seed = 1160 + peer,
                                                                     .latencyTicks = LatencyTicks,
                                                                     .lossPerTenThousand = LossPerTenThousand,
                                                                     .maximumFragmentBytes = Bytes}}));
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
            std::uint64_t schedulingMicros{};
            std::array<std::array<std::uint16_t, Allowance.messages>, Peers> selectedSlots{};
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
                                         Sample &sample, const bool overlap) {
                auto prior = cut;
                --prior.tick;
                const auto offset = 40'000 + static_cast<std::int64_t>((cut.tick - 1) % (Ticks / 2)) * 500;
                const auto stagger = overlap ? static_cast<std::int64_t>(index % 4) * 1'000 : 0;
                const auto viewer = Position(overlap ? 0 : index, cut.tick > Ticks / 2, offset + stagger);
                const auto projection = Checked(
                    SpatialInterest::Create(world, cut.recipient, viewer, {12'000, 13'000}, {prior, std::span(previous).first(members)}));
                InterestProviders providers;
                if (providers.Register(1, cut, projection) != InterestStatus::Complete)
                    FAIL("Spatial registration failed");
                const auto spatial = providers.Query(cut, {MaxVisits}, {Capacity}, work.visible);
                if (spatial.status != InterestStatus::Complete)
                    FAIL("Spatial cut exceeded the workload envelope");
                sample.visits += spatial.costs.front().visits;
                members = spatial.objects.size();
                std::ranges::copy(spatial.objects, previous.begin());
                return Filter(spatial, settings, work, overlap);
            }

            /** @brief Overlapping views receive the same complete owner roster and group before spatial candidates. */
            InterestPolicyResult Filter(const InterestResult &spatial, const NetworkProjectSettings &settings, Scratch &work,
                                        bool overlap) const {
                const auto revision = Checked(ReplicationRoleRevision::Create(1));
                const auto schema = Checked(ReplicationSchemaId::Create(1));
                const auto lane = overlap ? 0 : index;
                const auto owners = overlap ? Peers : 1;
                const auto count = members + owners + 1;
                if (count > Capacity)
                    FAIL("Owner and group subscriptions exceeded policy storage");
                for (std::size_t i = 0; i < count; ++i) {
                    const auto object = i <= owners ? Object(cut, lane * Lane + i) : work.visible[i - owners - 1];
                    if ((object.Slot() - 1) / Lane != lane)
                        FAIL("Spatial query crossed the expected lane");
                    work.facts[i] = {object, revision, InterestAccess::Eligible, {i == owners ? 1u : 0u}};
                    work.roles[i] = {revision, cut.session, object, schema, {1, 0}, ReplicationExecutionRole::AuthorityServer, {}, {}};
                    if (i < owners)
                        work.roles[i].autonomousOwner = overlap ? Checked(NetworkPeerId::Create(i + 1)) : cut.recipient;
                }
                const ReplicationGroupMask subscriptions{((cut.tick - 1) / 16) % 2};
                const InterestPolicySnapshot policy{cut, subscriptions, std::span(work.facts).first(count)};
                const auto result = ApplyInterestPolicy(cut, spatial, policy, std::span(work.roles).first(count), settings, work.routes);
                if (result.routes.size() != members + 1 + subscriptions.bits || result.routes.front().reason != InterestReason::Owner ||
                    result.routes.front().authority.autonomousOwner != cut.recipient)
                    FAIL("Recipient did not retain its own off-screen object and exact subscriptions");
                return result;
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
            std::uint64_t Dispatch(const std::size_t count, Scratch &work, Sample &sample, const ReplicationWorkShare *share) {
                const auto records = std::span(work.candidates).first(count);
                const auto result = Checked(share ? scheduler.ScheduleReserved(cut, *share, records, work.decisions)
                                                  : scheduler.Schedule(cut, records, work.decisions));
                if (share && (count < Allowance.messages || result.workMicros != share->Limits().schedulingMicros))
                    FAIL("Contended peers must fully exercise the reserved scheduling share");
                if (result.selected + result.deferred != count || result.selected > Allowance.messages || result.bytes > Allowance.bytes ||
                    result.fields > Allowance.fields || result.workMicros > Allowance.workMicros ||
                    result.bytes != result.selected * Bytes || result.missedDeadlines)
                    FAIL("Per-peer budget, record accounting or eligible service bound violated");
                sample.schedulingMicros += result.workMicros;
                sample.deferred += result.deferred;
                sample.bytes += result.bytes;
                const std::array<std::byte, Bytes> payload{};
                std::size_t offered{};
                for (const auto &decision : std::span(work.decisions).first(count)) {
                    if (decision.status != ReplicationSelection::Selected)
                        continue;
                    if (decision.sourceIndex >= count || decision.object != work.candidates[decision.sourceIndex].object)
                        FAIL("Unbound scheduler decision");
                    if (offered >= result.selected)
                        FAIL("More selected records than ledger charges");
                    sample.selectedSlots[index][offered++] = static_cast<std::uint16_t>(decision.object.Slot());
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
                if (offered != result.selected || offered != result.workMicros)
                    FAIL("Selected records do not match one-microsecond scheduling charges");
                return inFlight;
            }
        };

        /** @brief Reserve worst-case interest and capture before gathering. Only scheduling is oversubscribed. */
        struct Cohort final {
            ReplicationWorldBudget budget;
            std::array<ReplicationPeerDemand, Peers> demands{};
            std::array<ReplicationWorkShare, Peers> shares{};

            Cohort(const NetworkProjectSettings &settings, const InterestQuery &cut)
                : budget(Checked(ReplicationWorldBudget::Create(settings, cut.session, cut.authority, cut.generation, Peers))) {}

            void Reserve(std::span<const Peer> peers, bool reverse) {
                for (std::size_t p = 0; p < Peers; ++p) {
                    const auto &peer = peers[reverse ? Peers - p - 1 : p];
                    demands[p] = {peer.cut, {MaxVisits, MaxVisits}, {Capacity, Capacity}, {Allowance.workMicros, 1}, {Capacity, Capacity}};
                }
                const auto reserved = Checked(budget.Reserve(demands, shares));
                if (reserved != ReplicationWorkLimits{Peers * MaxVisits, Peers * Capacity, ContendedWork, Peers * Capacity})
                    FAIL("World reservations diverged from committed limits");
                for (std::size_t p = 0; p < Peers; ++p) {
                    const auto limits = shares[p].Limits();
                    if (shares[p].Cut() != peers[p].cut || limits.interestMicros != MaxVisits || limits.captureMicros != Capacity ||
                        limits.capturedObjects != Capacity || limits.schedulingMicros < 4 || limits.schedulingMicros > 5)
                        FAIL("Invalid recipient reservation before movement and capture");
                }
            }
        };

        struct Run final {
            std::array<Sample, Ticks> samples{};
            std::array<std::uint64_t, Ticks> cpuMicros{};
            std::size_t clockSamples{};
        };

        Run Exercise(const NetworkProjectSettings &settings, const bool reverse, const bool overlap) {
            Run run;
            InterestQuery cut{Checked(NetworkSessionGeneration::Create(1)), Checked(ReplicationAuthorityEpoch::Create(1)), {}, 1, 1};
            std::vector<SpatialInterestPoint> points(Objects);
            std::vector<Peer> peers;
            peers.reserve(Peers);
            for (std::size_t id = 0; id < Peers; ++id) {
                cut.recipient = Checked(NetworkPeerId::Create(id + 1));
                peers.emplace_back(id, cut, settings);
            }
            std::optional<Cohort> cohort;
            if (settings.Profile().maxGlobalSchedulingWorkPerTick.value == ContendedWork)
                cohort.emplace(settings, cut);
            Scratch work;
            for (std::size_t i = 0; i < Ticks; ++i) {
                const auto start = std::clock();
                cut.tick = i + 1;
                for (auto &peer : peers)
                    peer.cut.tick = cut.tick;
                if (cohort)
                    cohort->Reserve(peers, reverse);
                const auto world = BuildWorld(cut, points);
                auto &sample = run.samples[i];
                std::uint64_t total{}, squares{};
                for (std::size_t p = 0; p < Peers; ++p) {
                    auto &peer = peers[reverse ? Peers - p - 1 : p];
                    peer.Drain(cut.tick);
                    const auto selection = peer.Collect(world, settings, work, sample, overlap);
                    const auto count = peer.Prepare(selection, settings, work, sample);
                    const auto accepted = peer.Dispatch(count, work, sample, cohort ? &cohort->shares[peer.index] : nullptr);
                    total += accepted;
                    squares += accepted * accepted;
                }
                sample.fairnessPpm = squares == 0 ? 0 : 1'000'000 * total * total / (Peers * squares);
                const auto stop = std::clock();
                if (start != static_cast<std::clock_t>(-1) && stop != static_cast<std::clock_t>(-1) && stop >= start) {
                    ++run.clockSamples;
                    run.cpuMicros[i] = static_cast<std::uint64_t>(stop - start) * 1'000'000 / CLOCKS_PER_SEC;
                }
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

        /** @brief Every peer must receive exactly three extra messages in each full rotation before loss. */
        void CheckRotation(const Run &run) {
            static_assert(Ticks % Peers == 0);
            for (std::size_t start = 0; start < Ticks; start += Peers) {
                std::array<std::size_t, Peers> scheduled{};
                for (const auto &sample : std::span(run.samples).subspan(start, Peers)) {
                    REQUIRE(sample.schedulingMicros == ContendedWork);
                    for (std::size_t p = 0; p < Peers; ++p)
                        scheduled[p] += static_cast<std::size_t>(std::ranges::count_if(sample.selectedSlots[p], [](auto id) {
                            return id != 0;
                        }));
                }
                for (auto messages : scheduled)
                    CHECK(messages == ContendedWork);
            }
        }

        /** @brief Count spatial selections beyond the first recipient for each shared object before loss. */
        std::uint64_t SharedSelections(const Sample &sample) {
            std::array<std::size_t, Lane> lastPeer{};
            std::uint64_t repeated{};
            for (std::size_t p = 0; p < Peers; ++p) {
                for (const auto slot : sample.selectedSlots[p]) {
                    if (!slot)
                        continue;
                    if (slot > Lane || (slot <= Peers && slot != p + 1))
                        FAIL("Overlapping viewers selected a foreign lane or private owner");
                    if (lastPeer[slot - 1] == p + 1)
                        FAIL("One recipient scheduled the same object twice");
                    if (slot > Peers + 1 && lastPeer[slot - 1])
                        ++repeated;
                    lastPeer[slot - 1] = p + 1;
                }
            }
            return repeated;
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
        for (const auto workload :
             {Workload{8, FullWork}, Workload{2, FullWork}, Workload{8, ContendedWork}, Workload{8, ContendedWork, true}}) {
            const auto rate = workload.packetsPerTick;
            CAPTURE(rate, workload.worldWork, workload.overlap);
            const auto settings = Settings(workload);
            const auto run = Exercise(settings, false, workload.overlap);
            const auto replay = Exercise(settings, true, workload.overlap);
            REQUIRE(run.samples == replay.samples);
            if (workload.worldWork == ContendedWork)
                CheckRotation(run);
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
                if (workload.overlap) {
                    const auto shared = SharedSelections(sample);
                    REQUIRE(shared > 0);
                }
                bytes += sample.bytes;
                losses += sample.losses;
                REQUIRE(sample.schedulingMicros <= workload.worldWork);
                REQUIRE(sample.visits <= Peers * MaxVisits);
                REQUIRE(sample.resident <= Peers * Capacity);
                REQUIRE(sample.fairnessPpm >= 800'000);
            }
            const auto limit = Peers * (settings.Profile().burstBytesPerConnection.value + (Ticks - 1) * rate * Bytes);
            REQUIRE(bytes == std::min(limit, workload.worldWork * Ticks * Bytes));
            std::cout << "NET-006.9 packets_per_tick=" << rate << " world_work=" << workload.worldWork << " peers=" << Peers
                      << " overlap=" << workload.overlap << " objects=" << Objects << " ticks=" << Ticks << " tick_hz=" << Hertz
                      << " latency_ticks=" << LatencyTicks << " loss_per_10000=" << LossPerTenThousand
                      << " clock_samples=" << run.clockSamples
                      << " fixture_bytes=" << Peers * sizeof(Peer) + Objects * sizeof(SpatialInterestPoint) + sizeof(Scratch)
                      << " cohort_bytes=" << sizeof(Cohort) << " total_bytes=" << bytes << " total_lost=" << losses
                      << " min_jain_ppm=" << std::ranges::min(run.samples, {}, &Sample::fairnessPpm).fairnessPpm
                      << " max_age=" << std::ranges::max(run.samples, {}, &Sample::oldest).oldest << " p50/p95/p99";
            Report("cpu_us", run.cpuMicros);
            Report(run, "active_ledger_bytes", [](const Sample &sample) {
                return sample.resident * sizeof(ReplicationDormancy);
            });
            Report(run, "visits", &Sample::visits);
            Report(run, "scheduling_us", &Sample::schedulingMicros);
            Report(run, "scheduled_bytes", &Sample::bytes);
            Report(run, "simulated_losses", &Sample::losses);
            Report(run, "oldest_ticks", &Sample::oldest);
            Report(run, "jain_ppm", &Sample::fairnessPpm);
            Report(run, "deferred", &Sample::deferred);
            if (workload.overlap)
                Report(run, "shared_spatial_selections", SharedSelections);
            std::cout << '\n';
        }
    }
}  // namespace Horo::Network
