#include "Horo/Application/NetworkTransportPackage.h"
#include "Horo/Network/NetworkErrors.h"
#include "NetworkSchemaTestSupport.h"
#include "PackageLifecycleTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace Horo::Application {
    namespace {
        using namespace Network;
        using namespace Packages;
        using Network::TestSupport::RequireError;
        namespace Support = Packages::Tests::Support;

        struct Calls final {
            unsigned created{};
            unsigned cancelled{};
            unsigned shutdown{};
            unsigned destroyed{};
            bool outOfOrder{};
        };

        class Instance final : public ITransportBackendInstance {
        public:
            explicit Instance(Calls &calls) : calls_(calls) {
                ++calls_.created;
            }

            ~Instance() override {
                ++calls_.destroyed;
                calls_.outOfOrder |= calls_.shutdown != calls_.destroyed;
            }

            void RequestCancellation() noexcept override {
                ++calls_.cancelled;
                calls_.outOfOrder |= calls_.cancelled != calls_.created;
            }

            void Shutdown() noexcept override {
                ++calls_.shutdown;
                calls_.outOfOrder |= calls_.shutdown != calls_.cancelled;
            }

        private:
            Calls &calls_;
        };

        /** @brief Use real archive, install, trust and grant owners. The artifact stays inert throughout the test. */
        struct Package final {
            Calls calls;
            Network::TestSupport::Manifest::Fixture target;
            std::function<void()> duringFactory;
            std::shared_ptr<NetworkTransportPackageHost> host;
            std::shared_ptr<PackageModuleRetirementQueue> retirements{std::make_shared<PackageModuleRetirementQueue>(2)};
            Support::Fixture base;
            std::string entry{"module" + std::filesystem::path{HORO_PACKAGE_EMPTY_FIXTURE}.extension().string()};
            nlohmann::json descriptor = Support::NativeDescriptor("com.example.transaction", entry, true);
            EnabledPackageModule request{base.enabled.front().package, base.enabled.front().descriptor, "com.example.transaction.native",
                                         Extensions::ExtensionModuleRole::BackendCapability};

            Package() {
                base.service.reset();
                descriptor["modules"][0]["requiredCapabilities"] = {"network.transport"};
                descriptor["contributions"].push_back(
                    {{"type", "network.transport"}, {"id", "example.transport"}, {"module", request.module}});
                base.trust.capabilities = {{"network.transport"}};
            }

            void Install(const std::function<void(NetworkTransportPackageBinding &)> &adjust = {}) {
                auto graph = Support::Graph(HORO_PACKAGE_EMPTY_FIXTURE, true, true, request.package.Value(), descriptor);
                graph->platform = {"linux", "x64", "horo-sdk-2"};
                const auto &lock = graph->packages.front().lock;
                auto factory = [this] {
                    auto instance = std::make_unique<Instance>(calls);
                    if (auto callback = std::exchange(duringFactory, {}))
                        callback();
                    return Result<TransportBackendInstance>::Success(std::move(instance));
                };
                NetworkTransportPackageBinding
                    binding{{lock.package, lock.version},
                            lock.artifactDigest,
                            request.descriptor,
                            Support::Parse<PackagePath>("extensions/native/" + entry),
                            request.module,
                            lock.version,
                            graph->platform,
                            target.product.platform,
                            target.product.supportedRoles,
                            target.product.protocol,
                            target.selection.provider,
                            {{"example.transport"}, true, true, target.product.providers[0].capabilities, std::move(factory)}};
                if (adjust)
                    adjust(binding);
                host = std::make_shared<NetworkTransportPackageHost>(std::move(binding));
                PackageLifecycleConfiguration configuration{.temporaryRoot = std::filesystem::canonical(base.temporary.Path()),
                                                            .artifactGate = Horo::Tests::CreateAcceptingArtifactGate()};
                configuration.capabilities = {"network.transport"};
                configuration.moduleHosts = {host};
                configuration.moduleRetirements = retirements;
                auto service = PackageLifecycleService::Create(base.install, base.trust, std::move(configuration));
                REQUIRE(service.HasValue());
                base.service = std::move(service).Value();
                base.Install(std::move(graph));
            }

            Result<void> Enable(PackageActivationBoundary boundary = PackageActivationBoundary::Startup) {
                return base.service->ActivateModules(std::array{request}, boundary, base.cancellation.Token());
            }

            void Withdraw() {
                REQUIRE(base.service->ActivateModules({}, PackageActivationBoundary::Quiescent, base.cancellation.Token()).HasValue());
                base.service->FinalizeRetirements();
                REQUIRE(retirements->Pending() == 0);
            }

            Result<void> Start() const {
                return host->Start(target.project, target.product, target.inventory, target.requirements, target.selection);
            }

            void RequireUnavailable() const {
                CHECK_FALSE(host->Status().installed);
                CHECK_FALSE(host->Status().active);
                RequireError(host->Facts(), NetworkErrors::TransportBackendUnavailable);
                RequireError(Start(), NetworkErrors::TransportBackendUnavailable);
            }

            void RequireReleased() const {
                CHECK(calls.created == 1);
                CHECK(calls.cancelled == 1);
                CHECK(calls.shutdown == 1);
                CHECK(calls.destroyed == 1);
                CHECK_FALSE(calls.outOfOrder);
            }
        };

        TEST_CASE("An installed transport must be enabled and explicitly selected for its exact generation", "[network][packages]") {
            Package package;
            package.Install();
            package.RequireUnavailable();
            CHECK(package.base.trust.calls == 0);
            REQUIRE(package.Enable().HasValue());
            const auto snapshot = package.base.service->Active();
            REQUIRE(snapshot);
            REQUIRE(snapshot->activations.size() == 1);
            REQUIRE(snapshot->activations.front().IsUsable());
            REQUIRE(package.host->Status().installed);
            CHECK_FALSE(package.host->Status().selected);
            CHECK_FALSE(package.host->Status().active);
            const auto facts = package.host->Facts();
            REQUIRE(facts.HasValue());
            REQUIRE(facts.Value().providerCount == 1);
            CHECK(facts.Value().providers[0].id == package.target.selection.provider);
            CHECK(package.calls.created == 0);

            package.target.selection.expectedHostRevision = facts.Value().revision;
            REQUIRE(package.Start().HasValue());
            REQUIRE(package.Start().HasValue());
            CHECK(package.host->Status().selected);
            CHECK(package.host->Status().active);
            CHECK(package.calls.created == 1);
            package.Withdraw();
            CHECK_FALSE(snapshot->activations.front().IsUsable());
            package.RequireUnavailable();
            package.RequireReleased();

            REQUIRE(package.Enable(PackageActivationBoundary::Quiescent).HasValue());
            REQUIRE(package.host->Facts().Value().revision != facts.Value().revision);
            RequireError(package.Start(), NetworkErrors::TransportBackendUnavailable);
            CHECK_FALSE(package.host->Status().selected);
            package.Withdraw();
            package.RequireReleased();
        }

        TEST_CASE("Only the package owner lane can inspect or start a transport across removal", "[network][packages]") {
            Package package;
            package.Install();
            REQUIRE(package.Enable().HasValue());
            const auto &lock = package.base.service->Active()->install->Graph()->packages.front().lock;
            const std::array departing{LockedPackageReference{lock.package, lock.version}};
            package.target.selection.expectedHostRevision = package.host->Facts().Value().revision;

            const auto probe = [&] {
                const auto [facts, started, status] = std::async(std::launch::async, [&] {
                    return std::tuple{package.host->Facts(), package.Start(), package.host->Status()};
                }).get();
                CHECK_FALSE(status.installed);
                CHECK_FALSE(status.selected);
                CHECK_FALSE(status.active);
                RequireError(facts, PackageLifecycleErrors::InvalidLifecycle);
                RequireError(started, PackageLifecycleErrors::InvalidLifecycle);
            };
            probe();
            CHECK(package.calls.created == 0);
            CHECK_FALSE(package.host->Status().selected);
            REQUIRE(package.Start().HasValue());
            probe();
            CHECK(package.host->Status().active);
            REQUIRE(package.base.service->ReserveRemoval(departing).HasError());
            package.Withdraw();
            package.RequireReleased();
            const auto removal = package.base.service->ReserveRemoval(departing);
            REQUIRE(removal.HasValue());
            package.RequireUnavailable();
            probe();
            package.RequireReleased();
        }

        TEST_CASE("Provider trust and exact package binding precede transport registration", "[network][packages]") {
            Package package;
            std::function<void(NetworkTransportPackageBinding &)> adjust;
            SECTION("cancelled before authorization") {
                package.base.cancellation.RequestCancellation();
            }
            SECTION("denied") {
                package.base.trust.deny = true;
            }
            SECTION("stale trust") {
                package.base.trust.stale = true;
            }
            SECTION("capability not approved") {
                package.base.trust.capabilities.clear();
            }
            SECTION("legacy module without a transport grant") {
                package.descriptor["modules"][0].erase("requiredCapabilities");
            }
            SECTION("different contribution") {
                package.descriptor["contributions"][0]["id"] = "example.other";
            }
            SECTION("wrong extension point") {
                package.descriptor["contributions"][0]["type"] = "example.other";
            }
            SECTION("different verified archive") {
                adjust = [](auto &binding) {
                    binding.archive = Sha256Digest{{1}};
                };
            }
            SECTION("different package version") {
                adjust = [](auto &binding) {
                    binding.package.version = Support::Parse<PackageVersion>("2.0.0");
                };
            }
            SECTION("different module version") {
                adjust = [](auto &binding) {
                    binding.moduleVersion = Support::Parse<PackageVersion>("2.0.0");
                };
            }
            SECTION("different platform") {
                adjust = [](auto &binding) {
                    binding.platform.operatingSystem = "windows";
                };
            }
            SECTION("different architecture") {
                adjust = [](auto &binding) {
                    binding.platform.architecture = "arm64";
                };
            }
            SECTION("different artifact") {
                adjust = [](auto &binding) {
                    binding.artifact = Support::Parse<PackagePath>("extensions/native/other.so");
                };
            }
            package.Install(adjust);
            REQUIRE(package.Enable().HasError());
            package.RequireUnavailable();
            CHECK(package.calls.created == 0);
        }

        TEST_CASE("Transport selection cannot substitute another provider or ignore missing packaged capabilities", "[network][packages]") {
            Package package;
            package.Install();
            REQUIRE(package.Enable().HasValue());
            package.target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            SECTION("absent provider") {
                package.target.selection.provider = NetworkTransportProviderId::Create(8).Value();
                RequireError(package.Start(), NetworkErrors::TransportBackendUnavailable);
            }
            SECTION("packaged provider advertises different capabilities") {
                package.target.product.providers[0].capabilities.maximumChannels = 3;
                package.target.inventory.providers[0] = package.target.product.providers[0];
                RequireError(package.Start(), NetworkErrors::NetworkTargetManifestInvalid);
            }
            SECTION("missing inventory") {
                package.target.inventory.providerCount = 0;
                RequireError(package.Start(), NetworkErrors::NetworkTargetManifestInvalid);
            }
            CHECK_FALSE(package.host->Status().selected);
            CHECK(package.calls.created == 0);
        }

        TEST_CASE("An explicit platform restriction blocks the chosen package before selection", "[network][packages]") {
            Package package;
            CancellationSource permission;
            NetworkTransportPermission decision{NetworkTransportPermission::Allowed};
            unsigned checks{};
            bool missing{};
            SECTION("missing policy adapter") {
                missing = true;
            }
            SECTION("unsupported platform session") {
                decision = NetworkTransportPermission::Restricted;
            }
            SECTION("missing user credentials") {
                decision = NetworkTransportPermission::Unavailable;
            }
            SECTION("unknown SDK outcome") {
                decision = static_cast<NetworkTransportPermission>(255);
            }
            SECTION("prior revocation") {
                permission.RequestCancellation();
            }
            package.Install([&](auto &binding) {
                binding.platformPolicy.emplace();
                if (!missing)
                    binding.platformPolicy->authorize = [&](const NetworkTransportRequest &) {
                        ++checks;
                        return NetworkTransportPermit{decision, permission.Token()};
                    };
            });
            REQUIRE(package.Enable().HasValue());
            package.target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            if (decision == NetworkTransportPermission::Restricted)
                RequireError(package.Start(), NetworkErrors::TransportBackendUnsupported);
            else if (permission.Token().IsCancellationRequested())
                RequireError(package.Start(), NetworkErrors::TransportBackendCancelled);
            else
                RequireError(package.Start(), NetworkErrors::TransportBackendUnavailable);
            CHECK(checks == (missing ? 0u : 1u));
            CHECK_FALSE(package.host->Status().selected);
            CHECK(package.calls.created == 0);
            package.Withdraw();
        }

        TEST_CASE("Missing revocation evidence and platform failures cannot be cached as approval", "[network][packages]") {
            Package package;
            CancellationSource permission;
            bool fail{};
            unsigned checks{};
            SECTION("exception") {
                fail = true;
            }
            SECTION("empty approval lifetime") {
                fail = false;
            }
            package.Install([&](auto &binding) {
                binding.platformPolicy.emplace();
                binding.platformPolicy->authorize = [&](const NetworkTransportRequest &) {
                    if (++checks > 1)
                        return NetworkTransportPermit{NetworkTransportPermission::Allowed, permission.Token()};
                    if (fail)
                        throw std::runtime_error("private SDK detail");
                    return NetworkTransportPermit{NetworkTransportPermission::Allowed, {}};
                };
            });
            REQUIRE(package.Enable().HasValue());
            auto &revision = package.target.selection.expectedHostRevision;
            revision = package.host->Facts().Value().revision;
            RequireError(package.Start(), NetworkErrors::TransportBackendUnavailable);
            CHECK_FALSE(package.host->Status().selected);
            CHECK(package.calls.created == 0);
            REQUIRE(package.Start().HasValue());
            package.Withdraw();
            package.RequireReleased();
            REQUIRE(package.Enable(PackageActivationBoundary::Quiescent).HasValue());
            RequireError(package.Start(), NetworkErrors::TransportBackendUnavailable);
            CHECK(checks == 2);
            revision = package.host->Facts().Value().revision;
            REQUIRE(package.Start().HasValue());
            CHECK(checks == 3);
            package.Withdraw();
            CHECK(package.calls.shutdown == 2);
        }

        TEST_CASE("During platform authorization a retiring package cannot publish its transport", "[network][packages]") {
            Package package;
            CancellationSource permission;
            package.Install([&](auto &binding) {
                binding.platformPolicy.emplace();
                binding.platformPolicy->authorize = [&](const NetworkTransportRequest &) {
                    package.base.service->Shutdown();
                    return NetworkTransportPermit{NetworkTransportPermission::Allowed, permission.Token()};
                };
            });
            REQUIRE(package.Enable().HasValue());
            package.target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            RequireError(package.Start(), NetworkErrors::TransportBackendCancelled);
            CHECK(package.calls.created == 0);
            package.base.service->FinalizeRetirements();
            CHECK(package.retirements->Pending() == 0);
            package.RequireUnavailable();
        }

        TEST_CASE("A failed transport factory cannot retain an unused platform permit", "[network][packages]") {
            CancellationSource initial, replacement;
            unsigned checks{};
            bool revokeDuringFailure{};
            Package package;
            package.Install([&](auto &binding) {
                binding.platformPolicy.emplace();
                binding.platformPolicy->authorize = [&](const NetworkTransportRequest &) {
                    return NetworkTransportPermit{NetworkTransportPermission::Allowed,
                                                  ++checks == 1 ? initial.Token() : replacement.Token()};
                };
                binding.backend.factory = [&, factory = std::move(binding.backend.factory), fail = true]() mutable {
                    if (!std::exchange(fail, false))
                        return factory();
                    if (revokeDuringFailure)
                        initial.RequestCancellation();
                    return Result<TransportBackendInstance>::Failure(MakeError(NetworkErrors::TransportBackendFactoryFailed));
                };
            });
            REQUIRE(package.Enable().HasValue());
            package.target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            SECTION("revocation after failure allows fresh authorization on the inert registration") {
                RequireError(package.Start(), NetworkErrors::TransportBackendFactoryFailed);
                CHECK(package.calls.created == 0);
                initial.RequestCancellation();
                REQUIRE(package.Start().HasValue());
                CHECK(checks == 2);
                CHECK(package.host->Status().active);
                replacement.RequestCancellation();
                package.RequireUnavailable();
                package.Withdraw();
                package.RequireReleased();
            }
            SECTION("revocation during the failed factory still withdraws the registration") {
                revokeDuringFailure = true;
                RequireError(package.Start(), NetworkErrors::TransportBackendCancelled);
                package.RequireUnavailable();
                CHECK(checks == 1);
                CHECK(package.calls.created == 0);
                package.Withdraw();
            }
        }

        TEST_CASE("Platform approval is scoped to the assessed target and the live package generation", "[network][packages]") {
            Package package;
            CancellationSource permission;
            unsigned checks{};
            std::optional<NetworkTransportRequest> seen;
            bool recursiveConflict{};
            package.Install([&](auto &binding) {
                binding.platformPolicy.emplace();
                binding.platformPolicy->authorize = [&](const NetworkTransportRequest &request) {
                    seen = request;
                    if (++checks == 1) {
                        const auto nested = package.Start();
                        recursiveConflict =
                            nested.HasError() && nested.ErrorValue().code.Value() == NetworkErrors::TransportBackendConflict.code.Value();
                    }
                    return NetworkTransportPermit{NetworkTransportPermission::Allowed, permission.Token()};
                };
            });
            REQUIRE(package.Enable().HasValue());
            auto &target = package.target;
            target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            SECTION("invalid inventory never requests permission") {
                target.inventory.providerCount = 0;
                RequireError(package.Start(), NetworkErrors::NetworkTargetManifestInvalid);
                CHECK(checks == 0);
                CHECK(package.calls.created == 0);
                package.Withdraw();
                return;
            }
            SECTION("late revocation fences a returned backend") {
                package.duringFactory = [&] {
                    permission.RequestCancellation();
                };
                RequireError(package.Start(), NetworkErrors::TransportBackendCancelled);
            }
            SECTION("startup and repeat use one permit, then revoke") {
                REQUIRE(package.Start().HasValue());
                REQUIRE(package.Start().HasValue());
                REQUIRE(package.host->Status().active);
                permission.RequestCancellation();
                CHECK_FALSE(package.host->Status().active);
                CHECK(package.Start().HasError());
            }
            REQUIRE(seen);
            CHECK(recursiveConflict);
            CHECK(checks == 1);
            CHECK(seen->project == target.project.Fingerprint());
            CHECK(seen->build == target.product.build);
            CHECK(seen->productRevision == target.product.revision);
            CHECK(seen->hostRevision == target.selection.expectedHostRevision);
            CHECK(seen->provider == target.selection.provider);
            CHECK(seen->role == target.selection.role);
            CHECK(seen->protocol == target.selection.protocolVersion);
            CHECK_FALSE(package.host->Status().active);
            package.Withdraw();
            package.RequireReleased();
        }

        TEST_CASE("Changing a live provider role or build requires a new activation", "[network][packages]") {
            Package package;
            package.Install();
            REQUIRE(package.Enable().HasValue());
            auto &target = package.target;
            target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            REQUIRE(package.Start().HasValue());
            SECTION("same provider but different runtime role") {
                target.selection.role = NetworkProjectRole::DedicatedServer;
            }
            SECTION("independently valid new build") {
                target.selection.expectedBuild = target.product.build = target.inventory.build = NetworkProductBuildId::Create(201).Value();
            }
            RequireError(package.Start(), NetworkErrors::TransportBackendConflict);
            CHECK(package.host->Status().active);
            package.Withdraw();
            package.RequireReleased();
        }

        TEST_CASE("A factory cannot recursively start or publish after the package owner shuts down", "[network][packages]") {
            Package package;
            package.Install();
            REQUIRE(package.Enable().HasValue());
            package.target.selection.expectedHostRevision = package.host->Facts().Value().revision;
            bool recursiveConflict{};
            bool retainedUntilFactoryReturns{};
            package.duringFactory = [&] {
                const auto nested = package.Start();
                recursiveConflict =
                    nested.HasError() && nested.ErrorValue().code.Value() == NetworkErrors::TransportBackendConflict.code.Value();
                package.base.service->Shutdown();
                retainedUntilFactoryReturns = package.retirements->Pending() == 1 && !package.host->Status().installed;
            };
            REQUIRE(package.Start().HasError());
            CHECK(recursiveConflict);
            CHECK(retainedUntilFactoryReturns);
            package.base.service->Shutdown();
            package.base.service->FinalizeRetirements();
            CHECK(package.retirements->Pending() == 0);
            package.RequireUnavailable();
            package.RequireReleased();
        }
    }  // namespace
}  // namespace Horo::Application
