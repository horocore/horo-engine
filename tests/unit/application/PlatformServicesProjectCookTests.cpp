#include "../../support/NativePublicationFiles.h"
#include "../../support/project/PlatformServicesMigrationFixture.h"
#include "Horo/Application/PlatformServicesProjectCook.h"
#include "Horo/Assets/AssetSourcePublication.h"

#include <functional>
#include <stdexcept>

namespace Horo::Tests::PlatformMigration {
    namespace {
        /** @brief Injects faults around real native staging and commit while retaining the native monotonic receipt. */
        class CookFiles final : public TestSupport::NativePublicationFiles {
        public:
            std::function<void()> staged;
            bool failPreparation{};
            bool failCleanup{};
            bool failCommit{};
            bool failAfterCommit{};
            bool throwAfterCommit{};
            std::uint32_t commits{};

            Result<void> RemoveDurable(const std::filesystem::path &path) override {
                return failCleanup ? Failure() : native.RemoveDurable(path);
            }

            Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                             std::filesystem::perms permissions) override {
                auto written = native.WritePrivateDurable(path, bytes, created, permissions);
                if (written.HasError())
                    return written;
                if (staged)
                    staged();
                if (failPreparation)
                    return Failure();
                return written;
            }

            Result<void> AtomicReplaceTracked(const std::filesystem::path &prepared, const std::filesystem::path &destination,
                                              AtomicFileReplacementReceipt &receipt) override {
                if (failCommit)
                    return Failure();
                auto replaced = native.AtomicReplaceTracked(prepared, destination, receipt);
                if (!receipt.WasCommitted())
                    return replaced;
                ++commits;
                if (throwAfterCommit)
                    throw std::runtime_error("injected after commit");
                if (failAfterCommit)
                    return Failure();
                return replaced;
            }

        private:
            static Result<void> Failure() {
                return Result<void>::Failure(MakeError(Assets::AssetSourceErrors::ReadFailed));
            }
        };

        /** @brief Captures the same bounded models that actual editor/CLI admission uses. */
        PlatformServicesProjectSourceSnapshot Source(Project &project) {
            auto source = CapturePlatformServicesProjectSources(project.root, InspectProjectCompatibility(project.root),
                                                                {.profile = PlatformServicesHostProfile::Cook});
            REQUIRE(source.HasValue());
            return std::move(source).Value();
        }

        /** @brief Reads the sole committed pair without consulting private staging. */
        Assets::AssetSourceCapture Output(Project &project) {
            auto current = Assets::CaptureAssetSource(project.root, project.root / PlatformServicesProjectCookPath,
                                                      PlatformProviderManifestCookGenerationMaximumBytes);
            REQUIRE(current.HasValue());
            return std::move(current).Value();
        }

        /** @brief Holds the genuine exact-output native writer lease for every attempted publication. */
        Result<PlatformServicesProjectCookPublication> Publish(Project &project, const PlatformServicesProjectSourceSnapshot &source,
                                                               CookFiles &files, const Assets::AssetSourceIdentity &expected,
                                                               CancellationToken cancellation = {},
                                                               std::function<Result<void>()> mappingFence = {},
                                                               const std::uint64_t mappingRevision = 0) {
            auto lockPath = Assets::AssetSourcePublicationLockPath(project.root, project.root / PlatformServicesProjectCookPath);
            REQUIRE(lockPath.HasValue());
            auto lease = files.TryAcquireExclusive(lockPath.Value(), "platform-cook-fault-regression");
            REQUIRE(lease.HasValue());
            return CookAndPublishPlatformServicesProject({.sources = source,
                                                          .mappingRevision = mappingRevision,
                                                          .validateMappingRevision = std::move(mappingFence)},
                                                         expected, lease.Value(), files, cancellation);
        }
    }  // namespace

    TEST_CASE("Policy publication returns a coherent next generation and retains uncertain committed output",
              "[platform-policy-publication]") {
        Project project;
        project.InitializeCurrent();
        CookFiles files;
        const auto source = Source(project);
        PlatformProjectConfigurationCandidate candidate{.projectId = std::string{source.Configuration().ProjectId()},
                                                        .profile = source.Configuration().Profile()};
        candidate.services[static_cast<std::size_t>(PlatformServiceKind::Cloud)] = PlatformServiceRequirement::Optional;
        const auto policy = BuildPlatformProjectConfiguration(candidate, {}, {});
        REQUIRE(policy.HasValue());
        SECTION("Durable") {}
        SECTION("Typed failure after native commit") {
            files.failAfterCommit = true;
        }
        SECTION("Exception after native commit") {
            files.throwAfterCommit = true;
        }
        const auto lockPath = Assets::AssetSourcePublicationLockPath(project.root, project.root / ".horo/project.json");
        REQUIRE(lockPath.HasValue());
        auto lease = files.TryAcquireExclusive(lockPath.Value(), "policy-publication-test");
        REQUIRE(lease.HasValue());
        const auto published = PublishPlatformServicesProjectPolicy(source, policy.Value(), lease.Value(), files, [] {
            return Result<void>::Success();
        });
        REQUIRE(published.HasValue());
        CHECK(files.commits == 1);
        REQUIRE(published.Value().sources);
        CHECK(published.Value().sources->Configuration().Fingerprint() == policy.Value().Fingerprint());
        CHECK(published.Value().sources->StableIds().Fingerprint() == source.StableIds().Fingerprint());
        CHECK(published.Value().sources->SourceFingerprint() != source.SourceFingerprint());
        REQUIRE(RevalidatePlatformServicesProjectSources(*published.Value().sources).HasValue());
        CHECK(RevalidatePlatformServicesProjectSources(source).HasError());
        const auto root = Assets::CaptureAssetSource(project.root, project.root / ".horo/project.json", 1024U * 1024U);
        REQUIRE(root.HasValue());
        CHECK(root.Value().identity == published.Value().sources->RootIdentity());
        CHECK(root.Value().identity == published.Value().publication.identity);
        CHECK(published.Value().publication.status == ((files.failAfterCommit || files.throwAfterCommit)
                                                           ? Assets::AssetSourcePublicationStatus::ReconciliationRequired
                                                           : Assets::AssetSourcePublicationStatus::Durable));
        CHECK(published.Value().publication.durabilityError.has_value() == (files.failAfterCommit || files.throwAfterCommit));
    }

    TEST_CASE("Policy publication fences all six sources after staging", "[platform-policy-publication]") {
        const std::array paths{std::string_view{".horo/project.json"},      PlatformServicesDocumentPaths::Ledger,
                               PlatformServicesDocumentPaths::Achievements, PlatformServicesDocumentPaths::Stats,
                               PlatformServicesDocumentPaths::Leaderboards, PlatformServicesDocumentPaths::Presence};
        for (const auto path : paths) {
            DYNAMIC_SECTION(path) {
                Project project;
                project.InitializeCurrent();
                CookFiles files;
                const auto source = Source(project);
                const auto original = project.Read(".horo/project.json");
                files.staged = [&] {
                    project.Write(path, project.Read(path) + " ");
                };
                const auto lockPath = Assets::AssetSourcePublicationLockPath(project.root, project.root / ".horo/project.json");
                REQUIRE(lockPath.HasValue());
                auto lease = files.TryAcquireExclusive(lockPath.Value(), "policy-source-fence-test");
                REQUIRE(lease.HasValue());
                const auto published = PublishPlatformServicesProjectPolicy(source, source.Configuration(), lease.Value(), files, [] {
                    return Result<void>::Success();
                });
                REQUIRE(published.HasError());
                CHECK(files.commits == 0);
                CHECK(project.Read(".horo/project.json") == (path == ".horo/project.json" ? original + " " : original));
            }
        }
    }

    TEST_CASE("Policy publication preserves the original root on revocation cancellation or preparation failure",
              "[platform-policy-publication]") {
        Project project;
        project.InitializeCurrent();
        CookFiles files;
        const auto source = Source(project);
        const auto original = project.Read(".horo/project.json");
        CancellationSource cancellation;
        bool active = true;
        SECTION("Revoked after staging") {
            files.staged = [&] {
                active = false;
            };
        }
        SECTION("Cancelled after staging") {
            files.staged = [&] {
                cancellation.RequestCancellation();
            };
        }
        SECTION("Preparation failure") {
            files.failPreparation = true;
        }
        SECTION("Native replacement failure") {
            files.failCommit = true;
        }
        const auto lockPath = Assets::AssetSourcePublicationLockPath(project.root, project.root / ".horo/project.json");
        REQUIRE(lockPath.HasValue());
        auto lease = files.TryAcquireExclusive(lockPath.Value(), "policy-failure-test");
        REQUIRE(lease.HasValue());
        const auto published = PublishPlatformServicesProjectPolicy(source, source.Configuration(), lease.Value(), files, [&] {
            return active ? Result<void>::Success() : Result<void>::Failure(MakeError(Assets::AssetSourceErrors::Authority));
        }, cancellation.Token());
        REQUIRE(published.HasError());
        CHECK(files.commits == 0);
        CHECK(project.Read(".horo/project.json") == original);
    }

    TEST_CASE("Cook rejects a hidden second document in the project root and every platform sidecar and retries from the prior pair",
              "[platform-cook-publication]") {
        const std::array<std::pair<std::string_view, const ErrorCodeDescriptor *>, 6> sources{{
            {".horo/project.json", &Assets::AssetSourceErrors::Authority},
            {PlatformServicesDocumentPaths::Ledger, &StableIdErrors::InvalidLedger},
            {PlatformServicesDocumentPaths::Achievements, &AchievementDefinitionErrors::InvalidDefinition},
            {PlatformServicesDocumentPaths::Stats, &PlatformDefinitionErrors::InvalidDefinition},
            {PlatformServicesDocumentPaths::Leaderboards, &PlatformDefinitionErrors::InvalidDefinition},
            {PlatformServicesDocumentPaths::Presence, &PlatformDefinitionErrors::InvalidDefinition},
        }};
        for (const auto &[path, expected] : sources) {
            DYNAMIC_SECTION(path) {
                Project project;
                project.InitializeCurrent();
                CookFiles files;
                const auto cook = [&](const Assets::AssetSourceIdentity &base) {
                    auto captured = CapturePlatformServicesProjectSources(project.root, InspectProjectCompatibility(project.root),
                                                                          {.profile = PlatformServicesHostProfile::Cook});
                    if (captured.HasError())
                        return Result<PlatformServicesProjectCookPublication>::Failure(std::move(captured).ErrorValue());
                    return Publish(project, captured.Value(), files, base);
                };
                const auto initial = cook({});
                REQUIRE(initial.HasValue());
                const auto previous = Output(project);
                const auto original = project.Read(path);
                project.Write(path, original + '\0' + R"({"schemaVersion":999})");
                const auto rejected = cook(previous.identity);
                CHECK(files.commits == 1);
                CHECK(Output(project).bytes == previous.bytes);
                REQUIRE(rejected.HasError());
                CHECK(rejected.ErrorValue().code.Value() == expected->code.Value());

                project.Write(path, original + " \n");
                const auto retry = cook(previous.identity);
                REQUIRE(retry.HasValue());
                CHECK(files.commits == 2);
                CHECK(retry.Value().generationFingerprint == initial.Value().generationFingerprint);
                CHECK(Output(project).bytes == previous.bytes);
            }
        }
    }

    TEST_CASE("Cook preserves its previous pair when any captured source changes after staging", "[platform-cook-publication]") {
        const std::array paths{std::string_view{".horo/project.json"},      PlatformServicesDocumentPaths::Ledger,
                               PlatformServicesDocumentPaths::Achievements, PlatformServicesDocumentPaths::Stats,
                               PlatformServicesDocumentPaths::Leaderboards, PlatformServicesDocumentPaths::Presence};
        for (const auto path : paths) {
            DYNAMIC_SECTION(path) {
                Project project;
                project.InitializeCurrent();
                CookFiles files;
                const auto source = Source(project);
                REQUIRE(Publish(project, source, files, {}).HasValue());
                const auto previous = Output(project);
                files.staged = [&] {
                    project.Write(path, project.Read(path) + " ");
                };
                REQUIRE(Publish(project, source, files, previous.identity).HasError());
                CHECK(Output(project).bytes == previous.bytes);
                CHECK(files.commits == 1);
            }
        }
    }

    TEST_CASE("Cook preserves the previous pair across preparation, stale source, cancellation and precommit failures",
              "[platform-cook-publication]") {
        Project project;
        project.InitializeCurrent();
        CookFiles files;
        const auto source = Source(project);
        REQUIRE(Publish(project, source, files, {}).HasValue());
        const auto previous = Output(project);
        CancellationSource cancellation;
        SECTION("Preparation failure after private creation") {
            files.failPreparation = true;
        }
        SECTION("Failed cleanup retains preparation evidence and the old committed pair") {
            files.failPreparation = true;
            files.failCleanup = true;
        }
        SECTION("Native replacement failure") {
            files.failCommit = true;
        }
        SECTION("Cancellation after staging") {
            files.staged = [&] {
                cancellation.RequestCancellation();
            };
        }
        const auto published = Publish(project, source, files, previous.identity, cancellation.Token());
        REQUIRE(published.HasError());
        CHECK(Output(project).bytes == previous.bytes);
        CHECK(files.commits == 1);
        CHECK(std::filesystem::exists(project.root / (std::string{PlatformServicesProjectCookPath} + ".source-publication.tmp")) ==
              files.failCleanup);
        if (files.failCleanup) {
            files.failPreparation = false;
            files.failCleanup = false;
            CHECK(Publish(project, source, files, previous.identity).HasError());
            CHECK(Output(project).bytes == previous.bytes);
        }
    }

    TEST_CASE("Cook refuses missing writer authority and non-cook host profiles before derived writes", "[platform-cook-publication]") {
        Project project;
        project.InitializeCurrent();
        CookFiles files;
        const auto source = Source(project);
        const ExclusiveFileLock absent;
        const auto denied = CookAndPublishPlatformServicesProject({.sources = source}, {}, absent, files);
        REQUIRE(denied.HasError());
        CHECK(denied.ErrorValue().code.Value() == Assets::AssetSourceErrors::Authority.code.Value());
        CHECK_FALSE(std::filesystem::exists(project.root / "build"));
        auto interactive = CapturePlatformServicesProjectSources(project.root, InspectProjectCompatibility(project.root), {});
        REQUIRE(interactive.HasValue());
        const auto wrongProfile = CookAndPublishPlatformServicesProject({.sources = interactive.Value()}, {}, absent, files);
        REQUIRE(wrongProfile.HasError());
        CHECK(wrongProfile.ErrorValue().code.Value() == PlatformProviderManifestCookErrors::InvalidInput.code.Value());
        CHECK_FALSE(std::filesystem::exists(project.root / "build"));
    }

    TEST_CASE("Cook rechecks host revision authority after staging and preserves an obsolete expected-output base",
              "[platform-cook-publication]") {
        Project project;
        project.InitializeCurrent();
        CookFiles files;
        const auto source = Source(project);
        REQUIRE(Publish(project, source, files, {}).HasValue());
        const auto previous = Output(project);
        std::uint32_t checks{};
        const auto stale = Publish(project, source, files, previous.identity, {}, [&] {
            ++checks;
            return checks == 1 ? Result<void>::Success()
                               : Result<void>::Failure(MakeError(PlatformProviderManifestCookErrors::StaleGeneration));
        });
        REQUIRE(stale.HasError());
        CHECK(checks == 2);
        CHECK(stale.ErrorValue().code.Value() == PlatformProviderManifestCookErrors::StaleGeneration.code.Value());
        CHECK(Output(project).bytes == previous.bytes);
        CHECK(Publish(project, source, files, {}).HasError());
        CHECK(Output(project).bytes == previous.bytes);
    }

    TEST_CASE("Exact-provider cook requires the private host revision witness and rechecks it before commit",
              "[platform-cook-publication]") {
        Project project;
        project.InitializeCurrent();
        auto metadata = nlohmann::json::parse(project.Read(".horo/project.json"));
        metadata["settings"]["platformServices"]["provider"] = {{"mode", "exact"}, {"key", "platform.fixture"}};
        project.Write(".horo/project.json", metadata.dump());
        PlatformServicesProjectValidationContext context{.profile = PlatformServicesHostProfile::Cook};
        PlatformProviderModuleContribution contribution{.module = ModuleId{"horo.platform.fixture"},
                                                        .providerKey = "platform.fixture",
                                                        .provider = PlatformProviderId{41},
                                                        .interfaceVersion = {PlatformServicesBackendInterfaceMajor,
                                                                             PlatformServicesBackendInterfaceMinor},
                                                        .allowedProfiles = PlatformServicesHostProfileMask::Cook};
        contribution.supportedServices.fill(true);
        context.contributions.push_back(contribution);
        context.trustedModules.push_back(contribution.module);
        auto source = CapturePlatformServicesProjectSources(project.root, InspectProjectCompatibility(project.root), context);
        REQUIRE(source.HasValue());
        CookFiles files;
        const auto noWitness = Publish(project, source.Value(), files, {}, {}, {}, 7);
        REQUIRE(noWitness.HasError());
        CHECK(noWitness.ErrorValue().code.Value() == PlatformProviderManifestCookErrors::StaleGeneration.code.Value());
        CHECK_FALSE(std::filesystem::exists(project.root / "build"));
        std::uint32_t checks{};
        const auto stale = Publish(project, source.Value(), files, {}, {}, [&] {
            return ++checks == 1 ? Result<void>::Success()
                                 : Result<void>::Failure(MakeError(PlatformProviderManifestCookErrors::StaleGeneration));
        }, 7);
        REQUIRE(stale.HasError());
        CHECK(checks == 2);
        CHECK_FALSE(Output(project).identity.exists);
        CHECK(files.commits == 0);
        const auto valid = Publish(project, source.Value(), files, {}, {}, [] {
            return Result<void>::Success();
        }, 7);
        REQUIRE(valid.HasValue());
        CHECK(Output(project).identity.digest == valid.Value().generationFingerprint);
    }

    TEST_CASE("Cook retains the complete committed pair when native durability fails or throws after replacement",
              "[platform-cook-publication]") {
        Project project;
        project.InitializeCurrent();
        CookFiles files;
        SECTION("Typed failure after commit") {
            files.failAfterCommit = true;
        }
        SECTION("Exception after commit") {
            files.throwAfterCommit = true;
        }
        const auto published = Publish(project, Source(project), files, {});
        REQUIRE(published.HasValue());
        CHECK(published.Value().publication.status == Assets::AssetSourcePublicationStatus::ReconciliationRequired);
        REQUIRE(published.Value().publication.durabilityError.has_value());
        const auto current = Output(project);
        CHECK(current.identity.digest == published.Value().generationFingerprint);
        CHECK(DecodePlatformProviderManifestCookGeneration(current.bytes, published.Value().generationFingerprint).HasValue());
        CHECK(files.commits == 1);
    }
}  // namespace Horo::Tests::PlatformMigration
