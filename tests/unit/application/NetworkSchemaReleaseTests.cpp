#include "Horo/Application/NetworkSchemaRelease.h"
#include "Horo/Application/NetworkServerRelease.h"
#include "NetworkProjectSettingsTestSupport.h"
#include "NetworkSchemaTestSupport.h"
#include "ReplicationDescriptorTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <utility>

namespace Horo::Application {
    namespace {
        using namespace Network;
        using namespace Release;
        using Network::TestSupport::Manifest::Fixture;
        using Network::TestSupport::Manifest::WireFixture;
        using Network::TestSupport::RequireError;

        /** @brief Build one exact registered field so a cross-profile mismatch can identify its source. */
        NetworkWireSchema FieldSchema(WireFixture &wire, ReplicationCondition condition, std::optional<FieldId> retired = {}) {
            auto schema = Network::TestSupport::Schema();
            schema.fields.front().condition = condition;
            if (retired)
                schema.tombstonedFields = {*retired};
            wire.inventory.declarations = {{schema}};
            wire.capture = ReplicationMetadataCapture::Build(wire.inventory, std::array{schema}, std::array{schema.owner}).Value();
            const std::array adapters{ReplicationSerializerDescriptor{.valueType = schema.fields.front().valueType,
                                                                      .codec = schema.fields.front().codec,
                                                                      .owner = schema.owner,
                                                                      .valueKind = ReplicationValueKind::SignedInteger,
                                                                      .quantization = {},
                                                                      .maximumEncodedBytes = 8,
                                                                      .maximumElementCount = 1}};
            return wire.Build(adapters).Value();
        }

        /** @brief Independent client and server packages share wire declarations but no release or target identity. */
        struct Package final {
            WireFixture wire;
            NetworkWireSchema schema;
            Fixture target;
            ReleaseArtifactManifestData data;

            explicit Package(NetworkProjectRole role, ReplicationCondition condition = ReplicationCondition::Always,
                             std::optional<FieldId> retired = {})
                : schema(FieldSchema(wire, condition, retired)), target(schema.HandshakeFingerprint()) {
                const bool client = role == NetworkProjectRole::Client;
                const bool dedicated = role == NetworkProjectRole::DedicatedServer;
                auto settings = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(target.project)).Value();
                settings.replication = wire.inventory;
                settings.profile.id = NetworkProjectProfileId::Create(client ? 17 : 23).Value();
                target.project = NetworkProjectSettings::Create(settings).Value();
                target.product.profile = settings.profile.id;
                target.product.build = target.inventory.build = target.selection.expectedBuild =
                    NetworkProductBuildId::Create(client ? 100 : 200).Value();
                target.selection.role = role;
                if (!client)
                    target.requirements.requiredRoles =
                        dedicated ? NetworkProjectRoleSet::DedicatedServer : NetworkProjectRoleSet::ListenServer;
                data.candidate = {client ? 42U : 43U};
                data.product.kind = dedicated ? DistributionProductKind::GameDedicatedServer : DistributionProductKind::GameRuntime;
                data.version = GameProductVersion{{1, 2, 3, {}, {}}};
                data.sourceRevision = {"abc123"};
                data.build = {client ? "build_client" : "build_server"};
                data.toolchainId = "clang_20";
                data.frozen.profile.bytes[0] = client ? 1 : 2;
                data.runtimeFeatures = {"network", "audio"};
                data.artifacts = {{"bin/game", ReleaseArtifactRole::Binary, 12, Sha256Digest{{3}}},
                                  {"assets.horo", ReleaseArtifactRole::AssetArchive, 28, Sha256Digest{{4}}}};
                data.extensions = {{"example.audit", 1, "{}"}};
            }

            NetworkSchemaReleaseInput Input() const {
                return {schema,      target.project,      target.product,   target.inventory,
                        target.host, target.requirements, target.selection, wire.capture->Fingerprint(),
                        data.build};
            }

            /** @brief Exercise canonical release serialization before promotion sees the immutable artifact. */
            ReleaseArtifactManifest Freeze() const {
                auto document = data;
                const auto extension = NetworkSchemaReleaseMetadata(Input(), document);
                REQUIRE(extension.HasValue());
                REQUIRE(extension.Value().name == "horo.network.schema");
                REQUIRE(extension.Value().version == 1);
                document.extensions.push_back(extension.Value());
                const auto final = ReleaseArtifactManifest::Create(std::move(document));
                REQUIRE(final.HasValue());
                auto parsed = ReleaseArtifactManifest::ParseCanonical(final.Value().CanonicalJson());
                REQUIRE(parsed.HasValue());
                REQUIRE(parsed.Value().Digest() == final.Value().Digest());
                return std::move(parsed).Value();
            }
        };

        /** @brief A real staged tree with small, deterministic artifact contents. */
        struct StagedPackage final {
            std::filesystem::path root;
            ReleaseArtifactManifest manifest;

            static void Write(const std::filesystem::path &path, std::string_view bytes) {
                std::ofstream output(path, std::ios::binary | std::ios::trunc);
                output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                output.close();
                REQUIRE(output.good());
            }

            static ReleaseArtifactManifest Stage(Package &package, const std::filesystem::path &root) {
                REQUIRE(std::filesystem::create_directories(root / "bin"));
                for (auto &file : package.data.artifacts) {
                    const std::string contents = package.data.build.value + file.path;
                    file.size = contents.size();
                    file.digest = ComputeSha256(std::as_bytes(std::span{contents}));
                    Write(root / file.path, contents);
                }
                auto manifest = package.Freeze();
                Write(root / ReleaseManifestFilename, manifest.CanonicalJson());
                return manifest;
            }

            explicit StagedPackage(Package &package)
                : root(std::filesystem::temp_directory_path() /
                       ("horo network-" + package.data.build.value + "-" +
                        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))),
                  manifest(Stage(package, root)) {}

            StagedPackage(const StagedPackage &) = delete;
            StagedPackage &operator=(const StagedPackage &) = delete;

            ~StagedPackage() {
                std::error_code error;
                std::filesystem::remove_all(root, error);
            }

            Result<VerifiedReleaseCandidate> Verify(IReleaseCandidateSmokeProbe &probe) const {
                return VerifyReleaseCandidate(root, manifest, std::array{probe.Kind()}, nullptr, std::array{&probe});
            }
        };

        /** @brief A separate, minimal host check for the first candidate in the pair. */
        struct ArchiveCheck final : IReleaseCandidateSmokeProbe {
            ReleaseCandidateSmokeKind Kind() const noexcept override {
                return ReleaseCandidateSmokeKind::ArchiveReadable;
            }

            Result<void> Check(const std::filesystem::path &root, const ReleaseArtifactManifest &) override {
                REQUIRE(std::ifstream(root / "assets.horo", std::ios::binary).good());
                return Result<void>::Success();
            }
        };

        /** @brief Resolve a desktop game preset and run the actual release preflight without a signing service. */
        ReleaseExecutionPlan ServerPlan(bool signing = false, bool libraries = true) {
            ReleaseProfilePreset preset;
            preset.id = {"server"};
            preset.product = DistributionProductIdentity{DistributionProductKind::GameDedicatedServer, {}};
            preset.artifactClass = DistributionArtifactClass::InstallableProduct;
            preset.platform = DistributionPlatform::Linux;
            preset.packageFormat = DistributionPackageFormat::TarGzip;
            preset.content = ReleaseContentPolicy{true, libraries, ReleaseAssetPolicy::SinglePackage, false, false};
            preset.symbols = ReleaseSymbolPolicy::SeparateArtifact;
            preset.signing = signing ? ReleaseSigningPolicy::WhenSupported : ReleaseSigningPolicy::Disabled;
            preset.notarizationRequired = false;
            preset.includeLicensesAndNotices = true;
            preset.includeReleaseNotes = false;
            preset.updateEligible = false;
            preset.patchEligible = false;
            preset.eligibleDestinations = std::vector<ReleaseDestinationId>{};
            preset.requiredCapabilities = std::vector<ReleaseCapabilityId>{};
            const auto catalog = ReleaseProfileCatalog::Create({preset});
            REQUIRE(catalog.HasValue());
            auto profile = catalog.Value().Resolve({"server"}, {});
            REQUIRE(profile.HasValue());
            const auto temp = std::filesystem::temp_directory_path();
            ReleasePreflightRequest request{.projectRoot = temp / "horo project source",
                                            .projectId = "game",
                                            .version = {GameProductVersion{{1, 2, 3, {}, {}}}, {"abc123"}},
                                            .profile = std::move(profile).Value(),
                                            .toolchainId = "clang-20",
                                            .outputRoot = temp / "horo release output",
                                            .requiredFreeBytes = 1024,
                                            .credentials = {{178395}},
                                            .signingSelected = signing};
            const auto serialized = request.profile.SerializeCanonical();
            const auto digest = ComputeSha256(std::as_bytes(std::span{serialized}));
            const ReleasePreflightFacts facts{
                .requestedProjectRoot = request.projectRoot,
                .requestedOutputRoot = request.outputRoot,
                .canonicalProjectRoot = request.projectRoot,
                .canonicalOutputRoot = request.outputRoot,
                .projectReadable = true,
                .outputWritable = true,
                .availableBytes = 2048,
                .targetSupported = true,
                .toolchainAvailable = true,
                .currentVersion = request.version,
                .sourceTreeDigest = {{1}},
                .dependencyLockDigest = {{2}},
                .profileDigest = digest,
                .toolchainDigest = {{4}},
                .policyDigest = {{5}},
                .availableCredentials = {{178395}},
                .releaseNotesSnapshot =
                    R"json({"schemaVersion":1,"product":"game","version":"1.2.3","locale":"en-US","date":"2026-09-26","sections":[{"category":"Added","items":["Server."]}],"markdown":"## [1.2.3] — 2026-09-26\n\n### Added\n- Server.\n"})json"};
            auto outcome = PreflightRelease(request, facts);
            INFO((outcome.issues.empty() ? "" : outcome.issues.front().message));
            REQUIRE(outcome.plan);
            return std::move(*outcome.plan);
        }

        /** @brief Freeze only the approved dedicated role and runtime outputs. */
        NetworkServerReleaseInput ServerInput(Package &server, const ReleaseExecutionPlan &plan) {
            server.target.product.supportedRoles = server.target.inventory.supportedRoles = NetworkProjectRoleSet::DedicatedServer;
            return {.plan = plan,
                    .network = server.Input(),
                    .candidate = server.data.candidate,
                    .executable = server.data.artifacts.front(),
                    .archive = server.data.artifacts.back(),
                    .gameplay = {"game.modules", 1, R"({"revision":14})"},
                    .scene = {"game.scenes", 1, R"({"entry":71})"},
                    .notices = {
                        {"notices/runtime.txt", ReleaseArtifactRole::Notice, 4, ComputeSha256(std::as_bytes(std::span{"note", 4}))}}};
        }

        TEST_CASE("Dedicated server release binds the preflight, approved binaries and content to one verified tree",
                  "[network][release][server]") {
            Package server(NetworkProjectRole::DedicatedServer);
            StagedPackage tree(server);
            const auto plan = ServerPlan();
            auto input = ServerInput(server, plan);
            const auto assembled = AssembleNetworkServerManifest(input);
            REQUIRE(assembled.HasValue());
            tree.manifest = assembled.Value();
            const auto &data = tree.manifest.Data();
            CHECK(data.frozen == plan.Identities());
            CHECK(data.runtimeFeatures == std::vector<std::string>{"network"});
            CHECK(data.extensions.size() == 5);
            CHECK(tree.manifest.CanonicalJson().find("horo project source") == std::string::npos);
            CHECK(tree.manifest.CanonicalJson().find("178395") == std::string::npos);
            const auto product = std::ranges::find(data.extensions, "horo.network.product", &ReleaseManifestExtension::name);
            REQUIRE(product != data.extensions.end());
            auto parsed = ParseNetworkProductCapabilityManifest(product->canonicalJson);
            REQUIRE(parsed.HasValue());
            CHECK(parsed.Value().supportedRoles == NetworkProjectRoleSet::DedicatedServer);
            const auto launch = std::ranges::find(data.extensions, "horo.network.server", &ReleaseManifestExtension::name);
            REQUIRE(launch != data.extensions.end());
            CHECK(launch->canonicalJson ==
                  R"({"entryPoint":"bin/game","gameplay":"game.modules","role":"dedicated","scene":"game.scenes"})");
            REQUIRE(std::filesystem::create_directory(tree.root / "notices"));
            tree.Write(tree.root / "notices/runtime.txt", "note");
            tree.Write(tree.root / ReleaseManifestFilename, tree.manifest.CanonicalJson());
#if defined(__linux__) || defined(__APPLE__)
            const auto launcher = tree.root / input.executable.path;
            using std::filesystem::perms;
            std::filesystem::permissions(launcher, perms::owner_exec, std::filesystem::perm_options::add);
#endif
            ArchiveCheck archive;
            const auto verified = tree.Verify(archive);
            REQUIRE(verified.HasValue());
            REQUIRE(VerifyNetworkServerArtifact(input, verified.Value()).HasValue());
#if defined(__linux__) || defined(__APPLE__)
            SECTION("launcher lost its executable mode after verification") {
                std::filesystem::permissions(launcher, perms::owner_exec | perms::group_exec | perms::others_exec,
                                             std::filesystem::perm_options::remove);
                REQUIRE(verified.Value().RevalidateTree(tree.manifest).HasValue());
            }
#endif
            SECTION("scene declaration changed") {
                input.scene.canonicalJson = R"({"entry":72})";
            }
            SECTION("unlisted presentation binary") {
                tree.Write(tree.root / "bin/editor", "extra");
            }
            SECTION("archive bytes changed") {
                tree.Write(tree.root / "assets.horo", "other");
            }
            SECTION("explicitly added runtime capability") {
                input.additionalFeatures = {"audio"};
            }
            RequireError(VerifyNetworkServerArtifact(input, verified.Value()), NetworkErrors::NetworkTargetManifestInvalid);
        }

        TEST_CASE("Dedicated server assembly rejects incomplete or conflicting role inputs", "[network][release][server]") {
            Package server(NetworkProjectRole::DedicatedServer);
            const auto plan = ServerPlan(false, false);
            auto input = ServerInput(server, plan);
            SECTION("invalid provider count") {
                server.target.product.providerCount = MaximumNetworkTargetProviders + 1;
            }
            SECTION("mislabelled duplicate owner evidence") {
                input.gameplay = input.scene;
            }
            SECTION("mixed client inventory") {
                server.target.inventory.supportedRoles = server.target.product.supportedRoles = server.target.project.SupportedRoles();
            }
            SECTION("legacy empty scene") {
                input.scene.canonicalJson = "{}";
            }
            SECTION("missing gameplay declaration") {
                input.gameplay.canonicalJson = "null";
            }
            SECTION("feature injected as archive") {
                input.archive.path = "content/editor.horo";
            }
            SECTION("required launcher missing") {
                input.executable.size = 0;
            }
            SECTION("misclassified launcher") {
                input.executable.role = ReleaseArtifactRole::Notice;
            }
            SECTION("runtime library outside profile") {
                input.libraries = {{"bin/gui", ReleaseArtifactRole::Binary, 2, Sha256Digest{{2}}}};
            }
            SECTION("symbols cannot accompany the runtime") {
                input.notices.push_back({"symbols/server", ReleaseArtifactRole::Symbols, 2, Sha256Digest{{1}}});
            }
            SECTION("selected notice missing") {
                input.notices.clear();
            }
            SECTION("no signing selected") {
                input.signing = ReleaseManifestSigning{"test", "issuer", "id", Sha256Digest{{1}}};
            }
            SECTION("provider absent") {
                server.target.host.providers[0].installed = false;
            }
            SECTION("extra server claim") {
                input.additionalEvidence = {{"horo.network.future", 1, "{}"}};
            }
            CHECK(AssembleNetworkServerManifest(input).HasError());
        }

        TEST_CASE("Dedicated server metadata is stable across provider and library collection order", "[network][release][server]") {
            Package server(NetworkProjectRole::DedicatedServer);
            const auto plan = ServerPlan();
            auto input = ServerInput(server, plan);
            auto &target = server.target;
            target.product.providerCount = target.inventory.providerCount = 2;
            auto extra = target.product.providers[0];
            extra.id = NetworkTransportProviderId::Create(3).Value();
            target.product.providers[1] = target.inventory.providers[1] = extra;
            input.libraries = {{"bin/extra.so", ReleaseArtifactRole::Binary, 3, Sha256Digest{{2}}},
                               {"bin/runtime.so", ReleaseArtifactRole::Binary, 4, Sha256Digest{{3}}}};
            const auto initial = AssembleNetworkServerManifest(input);
            REQUIRE(initial.HasValue());
            std::ranges::reverse(input.libraries);
            std::swap(target.product.providers[0], target.product.providers[1]);
            const auto reordered = AssembleNetworkServerManifest(input);
            REQUIRE(reordered.HasValue());
            CHECK(initial.Value().Digest() == reordered.Value().Digest());
        }

        TEST_CASE("Dedicated server assembly honors selected signing before freezing metadata", "[network][release][server]") {
            Package server(NetworkProjectRole::DedicatedServer);
            const auto plan = ServerPlan(true);
            auto input = ServerInput(server, plan);
            CHECK(AssembleNetworkServerManifest(input).HasError());
            input.signing = ReleaseManifestSigning{"test", "issuer", "id", Sha256Digest{{1}}};
            input.libraries = {{"bin/network.so", ReleaseArtifactRole::Binary, 42, Sha256Digest{{2}}}};
            const auto result = AssembleNetworkServerManifest(input);
            REQUIRE(result.HasValue());
            CHECK(result.Value().Data().signing == input.signing);
            CHECK(result.Value().Artifacts().size() == 4);
        }

        TEST_CASE("Offline automation checks both verified trees in canonical role order", "[network][schema][release][automation]") {
            using enum NetworkReleasePhase;
            using enum NetworkReleaseOutcome;
            using Side = NetworkReleaseSide;

            struct Progress final : INetworkReleaseProgress {
                CancellationSource cancellation;
                std::array<NetworkReleasePhase, 3> phases{};
                std::size_t count{};
                std::optional<NetworkReleasePhase> stop;
                std::array<Side, 2> trees{};
                std::size_t treeCount{};
                Side stopTree{};

                void CheckingTree(Side side) noexcept override {
                    if (treeCount < trees.size())
                        trees[treeCount] = side;
                    ++treeCount;
                    if (side == stopTree)
                        cancellation.RequestCancellation();
                }

                void Started(NetworkReleasePhase phase) noexcept override {
                    if (count < phases.size())
                        phases[count] = phase;
                    ++count;
                    if (phase == stop)
                        cancellation.RequestCancellation();
                }
            } progress;

            Package client(NetworkProjectRole::Client);
            Package server(NetworkProjectRole::DedicatedServer);
            StagedPackage left(client);
            StagedPackage right(server);
            ArchiveCheck archive;
            const auto checkedClient = left.Verify(archive);
            const auto checkedServer = right.Verify(archive);
            REQUIRE(checkedClient.HasValue());
            REQUIRE(checkedServer.HasValue());
            const NetworkReleaseArtifact first{client.Input(), left.manifest, checkedClient.Value()};
            const NetworkReleaseArtifact second{server.Input(), right.manifest, checkedServer.Value()};
            const auto verify = [&] {
                return CheckNetworkReleasePair(first, second, progress.cancellation.Token(), &progress);
            };

            SECTION("entry point order and observation do not change terminal identity") {
                const auto report = verify();
                CHECK(report.outcome == Compatible);
                CHECK(report.difference.kind == NetworkSchemaMismatch::None);
                CHECK(report.client == NetworkArtifactIdentity{left.manifest.Data().candidate, left.manifest.Digest()});
                CHECK(report.server == NetworkArtifactIdentity{right.manifest.Data().candidate, right.manifest.Digest()});
                CHECK(report == CheckNetworkReleasePair(second, first));
                CHECK(report.failedTree == Side::None);
                Progress reversed;
                CHECK(report == CheckNetworkReleasePair(second, first, {}, &reversed));
                CHECK(progress.treeCount == 2);
                CHECK(progress.trees == std::array{Side::Client, Side::Server});
                CHECK(reversed.treeCount == progress.treeCount);
                CHECK(reversed.trees == progress.trees);
                REQUIRE(progress.count == 3);
                CHECK(progress.phases == std::array{ResolveRoles, CompareSchemas, VerifyTrees});
            }
            SECTION("closed role set requires one client and one server") {
                CHECK(CheckNetworkReleasePair(first, first) == NetworkReleaseReport{InvalidEvidence, ResolveRoles});
                CHECK(CheckNetworkReleasePair(second, second) == NetworkReleaseReport{InvalidEvidence, ResolveRoles});
            }
            SECTION("pre-cancelled check does not publish progress") {
                progress.cancellation.RequestCancellation();
                CHECK(verify() == NetworkReleaseReport{Cancelled, ResolveRoles});
                CHECK(progress.count == 0);
            }
            SECTION("cancellation at every phase suppresses remaining work and receipt identities") {
                constexpr std::array phases{ResolveRoles, CompareSchemas, VerifyTrees};
                for (std::size_t index = 0; index < phases.size(); ++index) {
                    Progress step;
                    step.stop = phases[index];
                    const auto report = CheckNetworkReleasePair(second, first, step.cancellation.Token(), &step);
                    CHECK(report == NetworkReleaseReport{Cancelled, phases[index]});
                    CHECK(step.count == index + 1);
                    CHECK(step.treeCount == 0);
                }
            }
            SECTION("stale host selection fails before tree admission") {
                auto stale = first;
                stale.input.selection.expectedBuild = second.input.selection.expectedBuild;
                CHECK(CheckNetworkReleasePair(stale, second) == NetworkReleaseReport{InvalidEvidence, CompareSchemas});
            }
            SECTION("a host can cancel before either tree without exposing the stale receipt") {
                SECTION("before client verification") {
                    progress.stopTree = Side::Client;
                    StagedPackage::Write(left.root / "bin/game", "changed");
                }
                SECTION("between client and server verification") {
                    progress.stopTree = Side::Server;
                    StagedPackage::Write(right.root / "assets.horo", "changed");
                }
                const auto report = CheckNetworkReleasePair(second, first, progress.cancellation.Token(), &progress);
                CHECK(report == NetworkReleaseReport{Cancelled, VerifyTrees});
                CHECK(progress.treeCount == (progress.stopTree == Side::Client ? 1u : 2u));
                CHECK(progress.cancellation.Token().IsCancellationRequested());
            }
            SECTION("a stale receipt for either artifact suppresses promotion") {
                Side failed{};
                SECTION("server archive changed") {
                    failed = Side::Server;
                    StagedPackage::Write(right.root / "assets.horo", "changed");
                }
                SECTION("client executable changed") {
                    failed = Side::Client;
                    StagedPackage::Write(left.root / "bin/game", "changed");
                }
                const NetworkReleaseReport expected{InvalidEvidence, VerifyTrees, {}, {}, {}, failed};
                CHECK(verify() == expected);
                CHECK(CheckNetworkReleasePair(second, first) == expected);
                CHECK(progress.treeCount == (failed == Side::Client ? 1u : 2u));
            }
            SECTION("foreign receipt with valid declarations cannot be relabelled") {
                NetworkReleaseArtifact wrong{server.Input(), right.manifest, checkedClient.Value()};
                CHECK(CheckNetworkReleasePair(first, wrong) ==
                      NetworkReleaseReport{InvalidEvidence, VerifyTrees, {}, {}, {}, Side::Server});
            }
            SECTION("listen server and client preserve exact incompatible member without leaking metadata") {
                Package other(NetworkProjectRole::ListenServer, ReplicationCondition::OwnerOnly);
                StagedPackage tree(other);
                const auto receipt = tree.Verify(archive);
                REQUIRE(receipt.HasValue());
                const NetworkReleaseArtifact listen{other.Input(), tree.manifest, receipt.Value()};
                const auto report = CheckNetworkReleasePair(listen, first);
                CHECK(report.outcome == Incompatible);
                CHECK(report.difference == NetworkSchemaDifference{NetworkSchemaMismatch::Field, 10, 1});
                CHECK(report.server.manifest == tree.manifest.Digest());
                CHECK(report == CheckNetworkReleasePair(first, listen));
            }
        }

        TEST_CASE("Network compatibility smoke pins both artifact trees across verification order", "[network][schema][release][pair]") {
            Package client(NetworkProjectRole::Client);
            Package server(NetworkProjectRole::DedicatedServer);
            StagedPackage left(client);
            StagedPackage right(server);
            ArchiveCheck archive;
            const auto checked = left.Verify(archive);
            REQUIRE(checked.HasValue());
            NetworkReleaseCompatibilityProbe probe(server.Input(), client.Input(), left.manifest, checked.Value());
            REQUIRE(probe.Kind() == ReleaseCandidateSmokeKind::Compatibility);
            const auto verified = right.Verify(probe);
            REQUIRE(verified.HasValue());
            NetworkReleaseCompatibilityProbe reverse(client.Input(), server.Input(), right.manifest, verified.Value());
            REQUIRE(left.Verify(reverse).HasValue());

            SECTION("the peer archive changes after verification") {
                StagedPackage::Write(left.root / "assets.horo", "changed");
                RequireError(right.Verify(probe), NetworkErrors::NetworkTargetManifestInvalid);
            }
            SECTION("the peer receipt belongs to a different candidate") {
                NetworkReleaseCompatibilityProbe wrong(server.Input(), client.Input(), left.manifest, verified.Value());
                RequireError(right.Verify(wrong), NetworkErrors::NetworkTargetManifestInvalid);
            }
            SECTION("the local tree changes after verification") {
                StagedPackage::Write(right.root / "bin/game", "changed");
                REQUIRE(right.Verify(probe).HasError());
                RequireError(left.Verify(reverse), NetworkErrors::NetworkTargetManifestInvalid);
            }
            SECTION("an individually valid replacement declares incompatible field semantics") {
                Package incompatible(NetworkProjectRole::ListenServer, ReplicationCondition::OwnerOnly);
                StagedPackage replacement(incompatible);
                NetworkReleaseCompatibilityProbe mismatch(incompatible.Input(), client.Input(), left.manifest, checked.Value());
                RequireError(replacement.Verify(mismatch), NetworkErrors::HandshakeIncompatible);
            }
        }

        TEST_CASE("Release schema evidence survives canonical packaging across compatible profiles", "[network][schema][release]") {
            Package client(NetworkProjectRole::Client);
            const auto left = client.Freeze();
            const auto base = ReleaseArtifactManifest::Create(client.data);
            REQUIRE(base.HasValue());
            auto expected = client.wire.Candidate(client.target);
            expected.candidate = base.Value().Digest();
            expected.archive = client.data.artifacts.back().digest;
            const auto evidence = client.schema.Manifest(expected);
            REQUIRE(evidence.HasValue());
            CHECK(left.Data().extensions.back().canonicalJson == evidence.Value());
            std::ranges::reverse(client.data.artifacts);
            std::ranges::reverse(client.data.runtimeFeatures);
            CHECK(client.Freeze().CanonicalJson() == left.CanonicalJson());
            for (const auto role : {NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
                Package server(role);
                const auto right = server.Freeze();
                REQUIRE(left.Digest() != right.Digest());
                const auto comparison = CompareNetworkSchemaReleases(client.Input(), left, server.Input(), right);
                REQUIRE(comparison.HasValue());
                CHECK(comparison.Value().kind == NetworkSchemaMismatch::None);

                auto stale = client.Input();
                ++stale.cookedReplication.bytes[0];
                RequireError(CompareNetworkSchemaReleases(stale, left, server.Input(), right), NetworkErrors::NetworkTargetManifestInvalid);
                server.target.host.providers[0].installed = false;
                RequireError(CompareNetworkSchemaReleases(client.Input(), left, server.Input(), right),
                             NetworkErrors::NetworkTargetManifestInvalid);
            }
            const auto twoClients = CompareNetworkSchemaReleases(client.Input(), left, client.Input(), left);
            REQUIRE(twoClients.HasValue());
            CHECK(twoClients.Value().kind == NetworkSchemaMismatch::Role);
        }

        TEST_CASE("Promotion rejects changed release bytes even when the outer manifest remains canonical", "[network][schema][release]") {
            const Package client(NetworkProjectRole::Client);
            const Package server(NetworkProjectRole::DedicatedServer);
            const auto left = client.Freeze();
            const auto right = server.Freeze();
            auto changed = right.Data();
            REQUIRE(changed.extensions.back().name == "horo.network.schema");
            REQUIRE(changed.artifacts.front().role == ReleaseArtifactRole::AssetArchive);
            SECTION("missing extension") {
                changed.extensions.pop_back();
            }
            SECTION("unsupported extension version") {
                ++changed.extensions.back().version;
            }
            SECTION("substituted extension") {
                changed.extensions.back() = left.Data().extensions.back();
            }
            SECTION("tampered extension") {
                changed.extensions.back().canonicalJson = "{}";
            }
            SECTION("other extension changed") {
                changed.extensions.front().canonicalJson = "[]";
            }
            SECTION("new candidate identity") {
                ++changed.candidate.value;
            }
            SECTION("different release build") {
                changed.build.value += "_new";
            }
            SECTION("different frozen profile") {
                ++changed.frozen.profile.bytes[0];
            }
            SECTION("recooked archive") {
                ++changed.artifacts.front().digest.bytes[0];
            }
            SECTION("replaced binary") {
                ++changed.artifacts.back().digest.bytes[0];
            }
            const auto candidate = ReleaseArtifactManifest::Create(std::move(changed));
            REQUIRE(candidate.HasValue());
            RequireError(CompareNetworkSchemaReleases(client.Input(), left, server.Input(), candidate.Value()),
                         NetworkErrors::NetworkTargetManifestInvalid);
        }

        TEST_CASE("Release schema assembly rejects unsupported roles and incomplete cook evidence", "[network][schema][release]") {
            Package client(NetworkProjectRole::Client);
            auto input = client.Input();
            auto data = client.data;
            SECTION("no archive") {
                data.artifacts.pop_back();
            }
            SECTION("zero archive size") {
                data.artifacts.back().size = 0;
            }
            SECTION("zero archive digest") {
                data.artifacts.back().digest = {};
            }
            SECTION("ambiguous archives") {
                data.artifacts.push_back({"other.horo", ReleaseArtifactRole::AssetArchive, 11, Sha256Digest{{5}}});
            }
            SECTION("already stamped") {
                data = client.Freeze().Data();
            }
            SECTION("foreign component") {
                data.product.componentId = "renderer";
            }
            SECTION("wrong version family") {
                data.version = EngineProductVersion{{1, 2, 3, {}, {}}};
            }
            SECTION("dedicated package on client") {
                data.product.kind = DistributionProductKind::GameDedicatedServer;
            }
            SECTION("wrong platform") {
                data.platform = DistributionPlatform::MacOS;
            }
            SECTION("stale build") {
                input.build.value += "_old";
            }
            SECTION("stale cook metadata") {
                ++input.cookedReplication.bytes[0];
            }
            SECTION("missing host capability") {
                client.target.host.providers[0].installed = false;
            }
            SECTION("migrated project lacks an authored inventory") {
                const auto legacy =
                    Network::TestSupport::LegacyNetworkSettingsDocument(client.target.project,
                                                                        Network::TestSupport::LegacyNetworkSettingsVersion::Two);
                client.target.project = NetworkProjectSettings::Create(ParseNetworkProjectSettings(legacy.dump()).Value()).Value();
                REQUIRE(client.target.project.ReplicationInventory().completeness == NetworkReplicationInventoryCompleteness::Unknown);
            }
            RequireError(NetworkSchemaReleaseMetadata(input, data), NetworkErrors::NetworkTargetManifestInvalid);
        }

        TEST_CASE("Individually valid network packages retain actionable peer mismatch identities", "[network][schema][release]") {
            Package client(NetworkProjectRole::Client);
            Package server(NetworkProjectRole::DedicatedServer);
            NetworkSchemaDifference expected{};
            SECTION("retired field identity") {
                server = Package(NetworkProjectRole::DedicatedServer, ReplicationCondition::Always, FieldId::Create(41).Value());
                expected = {NetworkSchemaMismatch::Field, 10, 41};
            }
            SECTION("field condition") {
                server = Package(NetworkProjectRole::DedicatedServer, ReplicationCondition::OwnerOnly);
                expected = {NetworkSchemaMismatch::Field, 10, 1};
            }
            SECTION("protocol declaration") {
                ++server.wire.codecs.front().maximumPayloadBytes;
                server.schema = FieldSchema(server.wire, ReplicationCondition::Always);
                auto policy = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(server.target.project)).Value();
                policy.protocol.schemaFingerprint = server.schema.HandshakeFingerprint();
                server.target.project = NetworkProjectSettings::Create(policy).Value();
                server.target.product.protocol = server.target.inventory.protocol = server.target.host.protocol = policy.protocol;
                expected.kind = NetworkSchemaMismatch::Protocol;
            }
            SECTION("provider cannot meet the peer profile") {
                auto policy = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(client.target.project)).Value();
                policy.transport.capabilities.requiredChannels = 4;
                client.target.project = NetworkProjectSettings::Create(policy).Value();
                server.target.product.providers[0].capabilities.maximumChannels = 2;
                server.target.inventory.providers[0] = server.target.product.providers[0];
                server.target.host.providers[0].capabilities.maximumChannels = 2;
                expected.kind = NetworkSchemaMismatch::Provider;
            }
            const auto left = client.Freeze();
            const auto right = server.Freeze();
            const auto difference = CompareNetworkSchemaReleases(client.Input(), left, server.Input(), right);
            REQUIRE(difference.HasValue());
            CHECK(difference.Value() == expected);
        }

        TEST_CASE("Dedicated server directories keep one portable spelling across nested siblings", "[network][release][server]") {
            Package server(NetworkProjectRole::DedicatedServer);
            const auto plan = ServerPlan();
            auto input = ServerInput(server, plan);
            input.libraries = {{"bin/Runtime/Net/a.so", ReleaseArtifactRole::Binary, 3, Sha256Digest{{2}}},
                               {"bin/Runtime/Other/net/b.so", ReleaseArtifactRole::Binary, 4, Sha256Digest{{3}}},
                               {"bin/Runtime/Net/Codec/c.so", ReleaseArtifactRole::Binary, 5, Sha256Digest{{4}}}};
            REQUIRE(AssembleNetworkServerManifest(input).HasValue());
            SECTION("nonadjacent libraries disagree on a nested directory") {
                input.libraries.back().path = "bin/Runtime/net/Codec/c.so";
            }
            SECTION("different subtrees disagree on their common parent") {
                input.libraries.back().path = "bin/runtime/Audio/c.so";
            }
            RequireError(AssembleNetworkServerManifest(input), NetworkErrors::NetworkTargetManifestInvalid);
            std::ranges::reverse(input.libraries);
            RequireError(AssembleNetworkServerManifest(input), NetworkErrors::NetworkTargetManifestInvalid);
        }

        TEST_CASE("Dedicated server files cannot also be portable package directories", "[network][release][server]") {
            Package server(NetworkProjectRole::DedicatedServer);
            const auto plan = ServerPlan();
            auto input = ServerInput(server, plan);
            input.libraries = {{"bin/game.helper", ReleaseArtifactRole::Binary, 3, Sha256Digest{{2}}},
                               {"bin/game-assets/modules/transport.so", ReleaseArtifactRole::Binary, 4, Sha256Digest{{3}}}};
            REQUIRE(AssembleNetworkServerManifest(input).HasValue());
            SECTION("launcher becomes a parent despite intervening siblings in sort order") {
                input.libraries.back().path = "bin/Game/modules/transport.so";
            }
            SECTION("launcher requires a directory occupied by a library") {
                input.executable.path = "bin/GAME.helper/server";
            }
            SECTION("library becomes a parent of another library listed first") {
                input.libraries.front().path = "bin/game-assets";
                std::ranges::reverse(input.libraries);
            }
            SECTION("notice becomes a directory") {
                input.notices.push_back({"notices/RUNTIME.txt/license", ReleaseArtifactRole::Notice, 2, Sha256Digest{{4}}});
            }
            RequireError(AssembleNetworkServerManifest(input), NetworkErrors::NetworkTargetManifestInvalid);
        }
    }  // namespace
}  // namespace Horo::Application
