#include "AudioMiddlewareBanks.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio::Internal {
    namespace {
        using Status = MiddlewareBankStatus;
        using Event = MiddlewareEventStatus;
        using Role = MiddlewareBankRole;
        using Phase = AudioMiddlewareVoicePhase;
        const auto Owner = AudioRuntimeId::Create(83).Value();
        const AudioSceneContextHandle Scene{Owner, 1, 2};
        const AudioDeviceEpoch Epoch{{Owner, 1, 1}, 3, 5};
        const auto Language = MiddlewareLanguageId::Create(18).Value();
        const auto Cue = StableEventId::Create(9).Value();
        const auto Bus = AudioBusId::Create(8).Value();
        const MiddlewareBankProfile Profile{AudioContributionId::Create(3).Value(), 2, 4, 6, 8, 10, 12};

        /** @brief Stable package asset with a distinct byte marker. */
        MiddlewareBankId Bank(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return MiddlewareBankId::Create(Assets::AssetId::FromBytes(bytes)).Value();
        }

        /** @brief Deliberately reverse package dependency order and provider receipt order. */
        struct Package final {
            std::array<MiddlewareBankId, 1> init{Bank(1)};
            std::array<MiddlewareBankId, 1> media{Bank(2)};
            std::array<CookedMiddlewareBank, 3> banks{{{{Bank(3), Role::Events, Language, Profile, 7, {3}, {11}, 128}, media},
                                                       {{Bank(2), Role::StreamedMedia, Language, Profile, 7, {2}, {11}, 64}, init},
                                                       {{Bank(1), Role::Initialization, {}, Profile, 7, {1}, {11}, 64}, {}}}};
            std::array<MiddlewareBankLease, 3> leases{};
            MiddlewareEventBinding event{Cue, 17, Bus, 2, 1, true};
            MiddlewareEventBank owner{Cue, Bank(3)};
            MiddlewareBankLoad load{{Scene, Epoch, 1, {&event, 1}, {}}, Language, 7, {11}, banks, {&owner, 1}, leases};

            explicit Package(const std::uint64_t generation) {
                load.registry.contentGeneration = generation;
                for (std::size_t i = 0; i < banks.size(); ++i)
                    leases[i] = {banks[banks.size() - i - 1].identity, generation, true, std::make_shared<int>(1)};
            }
        };

        struct Adapter final : MiddlewareBankAdapter {
            bool ready{true};
            mutable std::uint32_t readinessChecks{};
            bool quiet{true};
            std::uint32_t calls{};
            std::uint32_t token{};

            bool Ready(const MiddlewareBridgeConfig &) const noexcept override {
                ++readinessChecks;
                return ready;
            }

            bool Quiescent(const std::uint64_t generation) const noexcept override {
                return generation && quiet;
            }

            bool Submit(const MiddlewareDispatch &dispatch) noexcept override {
                ++calls;
                token = dispatch.eventToken;
                return true;
            }
        };

        /** @brief Real bridge reservation, retained bank lease and proxy generation with deterministic control cleanup. */
        struct Rig final {
            AudioMiddlewareVoiceBudget budget{{AudioMiddlewareModel::EventBridge, Owner, 2, 4, 3}};
            Adapter adapter;
            AudioMiddlewareBanks banks{budget, adapter, Profile, 512};
            AudioVoiceAdmissionRequest request{Owner, 4, AudioConcurrencyMode::Allow, {3, 10}, {}, {}, 3};
            AudioFrontendFrame frame{.scene = Scene,
                                     .epoch = Epoch,
                                     .contentGeneration = 1,
                                     .requestId = 1,
                                     .sampleFrame = 100,
                                     .instance = {Owner, 1, 1},
                                     .event = Cue,
                                     .proxy = {Owner, 1, 1},
                                     .priority = 30,
                                     .bus = Bus,
                                     .emitter = {{Scene, 1, 1}, {}},
                                     .listener = {{Scene, 2, 1}, {}}};

            ~Rig() {
                adapter.quiet = true;
                if (budget.Usage().active)
                    (void)banks.Observe({frame.instance, 99, Phase::Retired, frame.priority}, 500);
            }

            Event Post() {
                return banks.Submit(frame, 90, &request).status;
            }
        };

        TEST_CASE("No event posts before the entire package and the adapter are ready", "[audio][middleware][bank]") {
            Rig rig;
            Package p{1};
            CHECK(rig.Post() == Event::NotReady);
            auto stream = std::move(p.leases[1].resident);
            CHECK(rig.banks.Load(p.load) == Status::NotReady);
            p.leases[1].resident = std::shared_ptr<const void>{std::shared_ptr<const void>{}, &p};
            CHECK(rig.banks.Load(p.load) == Status::NotReady);
            p.leases[1].resident = std::move(stream);
            rig.adapter.ready = false;
            CHECK(rig.banks.Load(p.load) == Status::NotReady);
            CHECK(rig.Post() == Event::NotReady);
            CHECK(rig.budget.Usage().active == 0);
            CHECK(rig.adapter.calls == 0);
            rig.adapter.ready = true;
            REQUIRE(rig.banks.Load(p.load) == Status::Loaded);
            p.event.token = 100;
            CHECK(rig.banks.ResidentBytes() == 256);
            REQUIRE(rig.Post() == Event::Queued);
            CHECK(rig.adapter.token == 17);
            CHECK(rig.budget.Usage().reservedPhysical == 2);
        }

        TEST_CASE("Invalid event voice limits cannot activate or pin a bank generation", "[audio][middleware][bank]") {
            Rig rig;
            Package package{1};
            auto limits = rig.budget.Limits();
            SECTION("no instance slots") {
                limits.instances = 0;
            }
            SECTION("too many physical voices") {
                limits.physical = MaximumAudioVoiceSlots + 1;
            }
            SECTION("too many virtual voices") {
                limits.virtualVoices = MaximumAudioVoiceSlots + 1;
            }
            AudioMiddlewareVoiceBudget invalid{limits};
            AudioMiddlewareBanks rejected{invalid, rig.adapter, Profile, 512};
            CHECK(rejected.Load(package.load) == Status::InvalidRegistry);
            CHECK(rig.adapter.readinessChecks == 0);
            CHECK(rejected.ResidentBytes() == 0);
            for (const auto &lease : package.leases)
                CHECK(lease.resident.use_count() == 1);
            CHECK(rejected.Unload(1) == Status::Stale);

            // Limits are immutable. Retry the same package and adapter with a valid budget.
            REQUIRE(rig.banks.Load(package.load) == Status::Loaded);
            CHECK(rig.adapter.readinessChecks == 1);
            CHECK(rig.Post() == Event::Queued);
        }

        TEST_CASE("Bad content and registry candidates retain the prior generation and cannot replace its mapping",
                  "[audio][middleware][bank]") {
            Rig rig;
            Package first{1};
            Package replacement{2};
            replacement.event.token = 22;
            REQUIRE(rig.banks.Load(first.load) == Status::Loaded);
            auto expected = Status::Incompatible;
            SECTION("target adapter") {
                ++replacement.banks[1].identity.profile.adapterVersion;
            }
            SECTION("architecture") {
                ++replacement.banks[0].identity.profile.architecture;
            }
            SECTION("bank format") {
                ++replacement.banks[1].identity.profile.bankFormat;
            }
            SECTION("SDK") {
                ++replacement.banks[0].identity.profile.sdkVersion;
            }
            SECTION("project") {
                ++replacement.load.projectRevision;
            }
            SECTION("language") {
                replacement.load.language = MiddlewareLanguageId::Create(22).Value();
            }
            SECTION("localized init") {
                replacement.banks[2].identity.language = Language;
            }
            SECTION("manifest") {
                ++replacement.load.manifest[0];
            }
            SECTION("content") {
                ++replacement.leases[1].identity.content[0];
            }
            SECTION("unapproved") {
                replacement.leases[0].approved = false;
            }
            SECTION("stale lease") {
                --replacement.leases[2].contentGeneration;
            }
            SECTION("missing owner") {
                replacement.load.owners = {};
                expected = Status::InvalidRegistry;
            }
            SECTION("stream owns an event") {
                replacement.owner.bank = Bank(2);
                expected = Status::InvalidRegistry;
            }
            SECTION("invalid bridge token") {
                replacement.event.token = 0;
                expected = Status::InvalidRegistry;
            }
            SECTION("missing initialization dependency") {
                replacement.init[0] = Bank(10);
                expected = Status::MissingDependency;
            }
            SECTION("cycle") {
                replacement.init[0] = Bank(3);
                expected = Status::MissingDependency;
            }
            SECTION("duplicate dependency") {
                const std::array repeated{Bank(2), Bank(2)};
                replacement.banks[0].dependencies = repeated;
                CHECK(rig.banks.Load(replacement.load) == Status::MissingDependency);
                replacement.banks[0].dependencies = {};
                expected = Status::MissingDependency;
            }
            SECTION("resident overlap exceeds budget by one") {
                ++replacement.banks[0].identity.residentBytes;
                ++replacement.leases[2].identity.residentBytes;
                expected = Status::Capacity;
            }
            SECTION("oversized stream reservation") {
                replacement.banks[1].identity.residentBytes = std::numeric_limits<std::uint64_t>::max();
                replacement.leases[1].identity = replacement.banks[1].identity;
                expected = Status::Capacity;
            }
            SECTION("adapter preparation failed") {
                rig.adapter.ready = false;
                expected = Status::NotReady;
            }
            CHECK(rig.banks.Load(replacement.load) == expected);
            CHECK(rig.banks.ResidentBytes() == 256);
            CHECK(replacement.leases.front().resident.use_count() == 1);
            REQUIRE(rig.Post() == Event::Queued);
            CHECK(rig.adapter.token == 17);
        }

        TEST_CASE("Only a previously loaded generation can acknowledge bank retirement", "[audio][middleware][bank]") {
            Rig rig;
            CHECK(rig.banks.Unload(0) == Status::Stale);
            Package p{1};
            rig.adapter.ready = false;
            REQUIRE(rig.banks.Load(p.load) == Status::NotReady);
            CHECK(rig.banks.Unload(0) == Status::Stale);
            CHECK(rig.banks.Unload(1) == Status::Stale);
            rig.adapter.ready = true;
            REQUIRE(rig.banks.Load(p.load) == Status::Loaded);
            REQUIRE(rig.banks.Unload(1) == Status::Unloaded);
            CHECK(rig.banks.Unload(1) == Status::Unloaded);
        }

        TEST_CASE("Event bank disposal cannot recursively release its dependencies or a newly published generation",
                  "[audio][middleware][bank]") {
            Status nested{};
            bool pinnedDuringRelease{};
            MiddlewareEventOutcome duringRelease;
            std::weak_ptr<const void> media;
            std::uint64_t retiring = 1;
            Rig rig;
            {
                Package p{1};
                media = p.leases[1].resident;
                // Simulate a host release notification while the event bank still needs its streamed media.
                p.leases[2].resident = std::shared_ptr<const void>{new int(1), [&](const int *bank) {
                    nested = rig.banks.Unload(retiring);
                    duringRelease = rig.banks.Submit(rig.frame, 90, &rig.request);
                    pinnedDuringRelease = !media.expired();
                    delete bank;
                }};
                REQUIRE(rig.banks.Load(p.load) == Status::Loaded);
            }
            SECTION("explicit retirement") {
                REQUIRE(rig.banks.Unload(1) == Status::Unloaded);
                CHECK(rig.banks.Unload(1) == Status::Unloaded);
            }
            SECTION("replacement cleanup") {
                Package next{2};
                retiring = 2;
                REQUIRE(rig.banks.Load(next.load) == Status::Loaded);
                CHECK(rig.banks.ResidentBytes() == 256);
                rig.frame.contentGeneration = 2;
                CHECK(rig.Post() == Event::Queued);
            }
            CHECK(nested == Status::Busy);
            CHECK(duringRelease.status == Event::Busy);
            CHECK(duringRelease.requestId == rig.frame.requestId);
            CHECK(pinnedDuringRelease);
            CHECK(media.expired());
        }

        TEST_CASE("Closing admission keeps banks pinned across stops, tails and external readers", "[audio][middleware][bank]") {
            Rig rig;
            Package replacement{2};
            std::weak_ptr<const void> media;
            {
                Package p{1};
                media = p.leases[1].resident;
                REQUIRE(rig.banks.Load(p.load) == Status::Loaded);
            }
            CHECK_FALSE(media.expired());
            REQUIRE(rig.Post() == Event::Queued);
            REQUIRE(rig.banks.Load(replacement.load) == Status::Busy);
            CHECK(rig.banks.Unload(2) == Status::Stale);
            CHECK(rig.banks.Unload(1) == Status::Busy);
            CHECK(rig.Post() == Event::NotReady);
            auto stop = rig.frame;
            ++stop.requestId;
            stop.operation = AudioFrontendOperation::UpdateSpatial;
            CHECK(rig.banks.Submit(stop, 90).status == Event::NotReady);
            stop.operation = AudioFrontendOperation::Stop;
            REQUIRE(rig.banks.Submit(stop, 90).status == Event::Queued);
            CHECK(rig.banks.Observe({stop.instance, 2, Phase::Tail, stop.priority, 1}, 110).status == Event::Tail);
            REQUIRE(rig.banks.Unload(1) == Status::Busy);
            rig.adapter.quiet = false;
            REQUIRE(rig.banks.Observe({stop.instance, 3, Phase::Retired, stop.priority}, 120).status == Event::Stopped);
            CHECK(rig.banks.Unload(1) == Status::Busy);
            CHECK_FALSE(media.expired());
            rig.adapter.quiet = true;
            REQUIRE(rig.banks.Unload(1) == Status::Unloaded);
            CHECK(media.expired());
            CHECK(rig.banks.ResidentBytes() == 0);
            CHECK(rig.banks.Unload(1) == Status::Unloaded);
            CHECK(rig.Post() == Event::NotReady);
            CHECK(rig.banks.Load(replacement.load) == Status::Loaded);
        }

        TEST_CASE("Atomic bank replacement fits the exact overlap and rejects old frames", "[audio][middleware][bank]") {
            Rig rig;
            Package first{1}, next{2};
            next.event.token = 99;
            REQUIRE(rig.banks.Load(first.load) == Status::Loaded);
            rig.adapter.quiet = false;
            CHECK(rig.banks.Load(next.load) == Status::Busy);
            rig.adapter.quiet = true;
            REQUIRE(rig.banks.Load(next.load) == Status::Loaded);
            CHECK(first.leases[0].resident.use_count() == 1);
            CHECK(next.leases[0].resident.use_count() == 2);
            CHECK(rig.banks.Load(first.load) == Status::Stale);
            CHECK(rig.banks.Unload(1) == Status::Stale);
            CHECK(rig.Post() == Event::Stale);
            rig.frame.contentGeneration = 2;
            CHECK(rig.Post() == Event::Queued);
            CHECK(rig.adapter.token == 99);
        }

        TEST_CASE("An idle device change cannot alter the event mapping under an existing bank lease", "[audio][middleware][bank]") {
            Rig rig;
            Package p{1};
            REQUIRE(rig.banks.Load(p.load) == Status::Loaded);
            ++p.load.registry.epoch.callbackEpoch;
            ++p.event.token;
            CHECK(rig.banks.Rebind(p.load.registry) == Status::InvalidRegistry);
            --p.event.token;
            REQUIRE(rig.banks.Rebind(p.load.registry) == Status::Loaded);
            CHECK(rig.banks.ResidentBytes() == 256);
            CHECK(rig.Post() == Event::Stale);
            rig.frame.epoch = p.load.registry.epoch;
            CHECK(rig.Post() == Event::Queued);
            CHECK(rig.adapter.token == 17);
        }
    }  // namespace
}  // namespace Horo::Audio::Internal
