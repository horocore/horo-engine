#include "AudioMiddlewareContribution.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <memory>

namespace Horo::Audio::Internal {
    namespace {
        using Status = MiddlewareContributionStatus;
        using Role = MiddlewareBankRole;
        const MiddlewareBankProfile Target{AudioContributionId::Create(3).Value(), 2, 4, 6, 8, 10, 12};
        const auto Locale = MiddlewareLanguageId::Create(18).Value();
        const auto Music = StableEventId::Create(9).Value();
        const auto Rain = StableEventId::Create(10).Value();
        const auto Bus = AudioBusId::Create(8).Value();
        const auto Parameter = StableParameterId::Create(4).Value();

        /** @brief Stable test identity encoded in the low byte. */
        Assets::AssetId Artifact(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Assets::AssetId::FromBytes(bytes);
        }

        /** @brief Exact bank identity within the fixture package. */
        MiddlewareBankId BankId(const std::uint8_t marker) {
            return MiddlewareBankId::Create(Artifact(marker)).Value();
        }

        /** @brief A cook-only package without device, scene, generation or active adapter lease. */
        struct Cook final {
            std::array<MiddlewareLibrary, 2> binaries{{{Artifact(9), 2, 8, 10, {9}}, {Artifact(8), 5, 8, 10, {8}}}};
            std::array<MiddlewareBankId, 1> root{BankId(1)};
            std::array<MiddlewareBankId, 2> dependencies{BankId(2), BankId(1)};
            std::array<CookedMiddlewareBank, 3> banks{{{{BankId(1), Role::Initialization, {}, Target, 7, {1}, {11}, 64}, {}},
                                                       {{BankId(2), Role::StreamedMedia, Locale, Target, 7, {2}, {11}, 64}, root},
                                                       {{BankId(3), Role::Events, Locale, Target, 7, {3}, {11}, 128}, dependencies}}};
            std::array<MiddlewareEventBinding, 2> events{{{Music, 17, Bus, 2, 1, true}, {Rain, 18, Bus, 2, 1, true}}};
            std::array<MiddlewareEventBank, 2> owners{{{Music, BankId(3)}, {Rain, BankId(3)}}};
            std::array<MiddlewareParameterBinding, 2> parameters{{{Music, Parameter, 42, -0.0F, 1.0F}, {Rain, Parameter, 43, false, true}}};
            MiddlewareContribution source{1001,
                                          22,
                                          AudioMiddlewareModel::EventBridge,
                                          Target,
                                          17,
                                          5,
                                          1,
                                          Artifact(9),
                                          Artifact(8),
                                          {23, 30, {40}, {41}, {42}},
                                          binaries,
                                          {{{}, {}, 0, events, parameters}, Locale, 7, {11}, banks, owners, {}}};

            /** @brief Produce one owned record before changing or releasing its source. */
            MiddlewareContributionManifest Build() const {
                MiddlewareContributionManifest manifest;
                REQUIRE(BuildMiddlewareContribution(source, manifest) == Status::Ready);
                return manifest;
            }
        };

        TEST_CASE("Distribution needs explicit rights for the exact middleware contribution", "[audio][middleware][distribution]") {
            Cook cook;
            const auto locked = cook.Build();
            MiddlewareDistributionProfile profile{locked.fingerprint, MiddlewareRedistribution::Allowed, {}};
            REQUIRE(CheckMiddlewareDistribution(locked, cook.source, profile, {}).Ready());
            SECTION("local runtime compatibility grants no redistribution rights") {
                for (const auto rights : {MiddlewareRedistribution::Unknown, MiddlewareRedistribution::Prohibited}) {
                    profile.rights = rights;
                    const auto report = CheckMiddlewareDistribution(locked, cook.source, profile, {});
                    CHECK(report.contribution == Status::Ready);
                    CHECK(report.rights == rights);
                    CHECK_FALSE(report.Ready());
                }
            }
            SECTION("another target cannot lend its rights") {
                ++profile.contribution.bytes.front();
                const auto report = CheckMiddlewareDistribution(locked, cook.source, profile, {});
                CHECK(report.rights == MiddlewareRedistribution::Unknown);
                CHECK(report.notices == MiddlewareNoticeStatus::WrongProfile);
                CHECK_FALSE(report.Ready());
            }
            SECTION("a missing runtime binary still blocks distribution") {
                cook.source.libraries = cook.source.libraries.first(1);
                const auto report = CheckMiddlewareDistribution(locked, cook.source, profile, {});
                CHECK(report.contribution == Status::InvalidLibraries);
                CHECK_FALSE(report.Ready());
            }
        }

        TEST_CASE("Distribution reports every missing or changed notice in stable order", "[audio][middleware][distribution]") {
            Cook cook;
            const auto locked = cook.Build();
            const std::array<MiddlewareNotice, 3> required{{{Artifact(3), {3}}, {Artifact(1), {1}}, {Artifact(2), {2}}}};
            MiddlewareDistributionProfile profile{locked.fingerprint, MiddlewareRedistribution::Allowed, required};
            auto supplied = required;
            std::ranges::reverse(supplied);
            REQUIRE(CheckMiddlewareDistribution(locked, cook.source, profile, supplied).Ready());
            profile.rights = MiddlewareRedistribution::Unknown;
            ++supplied[0].content.front();
            const auto report = CheckMiddlewareDistribution(locked, cook.source, profile, std::span{supplied}.first(1));
            CHECK_FALSE(report.Ready());
            CHECK(report.rights == MiddlewareRedistribution::Unknown);
            CHECK(report.notices == MiddlewareNoticeStatus::Incomplete);
            CHECK(report.missing == std::vector{Artifact(1), Artifact(3)});
            CHECK(report.changed == std::vector{Artifact(2)});
            profile.rights = MiddlewareRedistribution::Allowed;
            CHECK_FALSE(CheckMiddlewareDistribution(locked, cook.source, profile, supplied).Ready());
        }

        TEST_CASE("Distribution rejects ambiguous or incomplete notice identities", "[audio][middleware][distribution]") {
            Cook cook;
            const auto locked = cook.Build();
            std::array<MiddlewareNotice, 2> supplied{{{Artifact(1), {1}}, {Artifact(2), {2}}}};
            MiddlewareDistributionProfile profile{locked.fingerprint, MiddlewareRedistribution::Allowed, {}};
            SECTION("duplicate notices are ambiguous") {
                supplied[1] = supplied[0];
            }
            SECTION("absent expected content cannot match") {
                supplied[1].content = {};
                profile.required = supplied;
            }
            SECTION("inventory is bounded") {
                std::array<MiddlewareNotice, MaximumMiddlewareNotices + 1> inventory{};
                std::uint8_t marker = 0;
                for (auto &notice : inventory)
                    notice = {Artifact(++marker), {1}};
                const auto full = std::span{inventory}.first(MaximumMiddlewareNotices);
                profile.required = full;
                CHECK(CheckMiddlewareDistribution(locked, cook.source, profile, full).Ready());
                CHECK(CheckMiddlewareDistribution(locked, cook.source, profile, inventory).notices ==
                      MiddlewareNoticeStatus::InvalidInventory);
                return;
            }
            CHECK(CheckMiddlewareDistribution(locked, cook.source, profile, supplied).notices == MiddlewareNoticeStatus::InvalidInventory);
        }

        TEST_CASE("Middleware cook reproduces a pinned contribution across all discovery order changes",
                  "[audio][middleware][contribution]") {
            Cook cook;
            const auto first = cook.Build();
            CHECK(first.bytes.size() == 779);
            CHECK(FormatSha256(first.fingerprint) == "sha256:635e98f428e49aef68cb574ed872e4881839392d0e2cbe055c051bdc06c98cd5");
            std::ranges::reverse(cook.binaries);
            std::ranges::reverse(cook.dependencies);
            std::ranges::reverse(cook.banks);
            std::ranges::reverse(cook.events);
            std::ranges::reverse(cook.owners);
            cook.parameters.front().minimum = 0.0F;
            std::ranges::reverse(cook.parameters);
            CHECK(cook.Build() == first);
            CHECK(cook.binaries.front().id == Artifact(8));
            CHECK(cook.events.front().event == Rain);
            CHECK(cook.banks.front().identity.id == BankId(3));
        }

        TEST_CASE("Middleware discovery locks every effective recipe, binary and binding field", "[audio][middleware][contribution]") {
            Cook cook;
            const auto locked = cook.Build();
            SECTION("package version") {
                ++cook.source.packageVersion;
            }
            SECTION("ABI") {
                ++cook.source.adapterAbi;
            }
            SECTION("tool revision") {
                ++cook.source.cook.version;
            }
            SECTION("tool executable") {
                ++cook.source.cook.executable[31];
            }
            SECTION("source") {
                ++cook.source.cook.projectInputs[0];
            }
            SECTION("invocation") {
                ++cook.source.cook.settings[0];
            }
            SECTION("runtime") {
                ++cook.source.runtimeVersion;
                ++cook.binaries[1].version;
            }
            SECTION("native artifact") {
                ++cook.binaries[0].content[0];
            }
            SECTION("bank payload") {
                ++cook.banks[1].identity.content[0];
            }
            SECTION("SDK target") {
                ++cook.source.profile.sdkVersion;
                for (auto &bank : cook.banks)
                    ++bank.identity.profile.sdkVersion;
            }
            SECTION("event budget") {
                ++cook.events[0].physical;
            }
            SECTION("parameter domain") {
                cook.parameters[0].maximum = 0.75F;
            }
            SECTION("edge") {
                cook.banks[2].dependencies = cook.root;
            }
            SECTION("model") {
                cook.source.model = AudioMiddlewareModel::BackendReplacement;
            }
            CHECK(cook.Build().fingerprint != locked.fingerprint);
            CHECK(CheckMiddlewareContribution(locked, cook.source) == Status::Incompatible);
        }

        TEST_CASE("Incomplete middleware inputs cannot overwrite a previously compiled contribution", "[audio][middleware][contribution]") {
            Cook cook;
            const auto locked = cook.Build();
            auto output = locked;
            auto expected = Status::InvalidLibraries;
            SECTION("unversioned tool") {
                cook.source.cook.version = 0;
                expected = Status::InvalidProvenance;
            }
            SECTION("missing settings") {
                cook.source.cook.settings = {};
                expected = Status::InvalidProvenance;
            }
            SECTION("missing runtime") {
                cook.source.libraries = std::span{cook.binaries}.first(1);
            }
            SECTION("duplicate adapter") {
                cook.binaries[1] = cook.binaries[0];
            }
            SECTION("wrong platform") {
                ++cook.binaries[1].platform;
            }
            SECTION("wrong architecture") {
                ++cook.binaries[1].architecture;
            }
            SECTION("runtime version") {
                ++cook.source.runtimeVersion;
            }
            SECTION("bank format") {
                ++cook.banks[1].identity.profile.bankFormat;
                expected = Status::InvalidCatalog;
            }
            SECTION("cycle") {
                cook.root[0] = BankId(3);
                expected = Status::InvalidCatalog;
            }
            SECTION("duplicate event token") {
                cook.events[1].token = cook.events[0].token;
                expected = Status::InvalidCatalog;
            }
            SECTION("malformed parameter") {
                cook.parameters[0].maximum = false;
                expected = Status::InvalidCatalog;
            }
            CHECK(BuildMiddlewareContribution(cook.source, output) == expected);
            CHECK(output == locked);
        }

        /** @brief Count adapter calls to distinguish inert package inspection from runtime activation. */
        struct Adapter final : MiddlewareBankAdapter {
            mutable unsigned checks{};

            bool Ready(const MiddlewareBridgeConfig &) const noexcept override {
                ++checks;
                return true;
            }

            bool Quiescent(std::uint64_t) const noexcept override {
                return true;
            }

            bool Submit(const MiddlewareDispatch &) noexcept override {
                return false;
            }
        };

        TEST_CASE("Runtime checks the package lock before touching the adapter or publishing bank leases",
                  "[audio][middleware][contribution]") {
            Cook cook;
            const auto locked = cook.Build();
            const auto runtime = AudioRuntimeId::Create(99).Value();
            AudioMiddlewareVoiceBudget budget{{AudioMiddlewareModel::EventBridge, runtime, 2, 4, 2}};
            Adapter adapter;
            AudioMiddlewareBanks target{budget, adapter, Target, 512};
            auto &registry = cook.source.content.registry;
            registry.scene = {runtime, 1, 2};
            registry.epoch = {{runtime, 1, 1}, 3, 5};
            registry.contentGeneration = 3;
            CHECK(LoadMiddlewareContribution(target, locked, cook.source) == MiddlewareBankStatus::NotReady);
            std::array<MiddlewareBankLease, 3> leases{};
            for (std::size_t i = 0; i < leases.size(); ++i)
                leases[i] = {cook.banks[i].identity, registry.contentGeneration, true, std::make_shared<int>(1)};
            cook.source.content.leases = leases;
            REQUIRE(CheckMiddlewareContribution(locked, cook.source) == Status::Ready);
            REQUIRE(LoadMiddlewareContribution(target, locked, cook.source) == MiddlewareBankStatus::Loaded);
            CHECK(adapter.checks == 1);
            const std::weak_ptr<const void> active = leases.front().resident;
            ++registry.contentGeneration;
            for (auto &lease : leases) {
                ++lease.contentGeneration;
                lease.resident = std::make_shared<int>(2);
            }
            auto damaged = locked;
            ++damaged.bytes[4];
            CHECK(LoadMiddlewareContribution(target, damaged, cook.source) == MiddlewareBankStatus::Incompatible);
            auto wrongFingerprint = locked;
            ++wrongFingerprint.fingerprint.bytes[0];
            CHECK(CheckMiddlewareContribution(wrongFingerprint, cook.source) == Status::Incompatible);
            CHECK(LoadMiddlewareContribution(target, wrongFingerprint, cook.source) == MiddlewareBankStatus::Incompatible);
            cook.source.model = AudioMiddlewareModel::BackendReplacement;
            const auto replacement = cook.Build();
            REQUIRE(CheckMiddlewareContribution(replacement, cook.source) == Status::Ready);
            CHECK(LoadMiddlewareContribution(target, replacement, cook.source) == MiddlewareBankStatus::Incompatible);
            cook.source.model = AudioMiddlewareModel::EventBridge;
            ++cook.source.cook.version;
            CHECK(LoadMiddlewareContribution(target, locked, cook.source) == MiddlewareBankStatus::Incompatible);
            CHECK(adapter.checks == 1);
            CHECK(target.ResidentBytes() == 256);
            CHECK_FALSE(active.expired());
            CHECK(target.Unload(3) == MiddlewareBankStatus::Unloaded);
            CHECK(active.expired());
        }
    }  // namespace
}  // namespace Horo::Audio::Internal
