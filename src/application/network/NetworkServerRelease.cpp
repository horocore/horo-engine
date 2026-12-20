#include "Horo/Application/NetworkServerRelease.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace Horo::Application {
    namespace {
        using namespace Release;
        using Manifest = Result<ReleaseArtifactManifest>;

        /** @brief Avoid exposing paths, credential handles or parser diagnostics. */
        template <typename T> Result<T> RejectServer() {
            return Result<T>::Failure(MakeError(Network::NetworkErrors::NetworkTargetManifestInvalid));
        }

#if defined(__linux__) || defined(__APPLE__)
        /** @brief The release digest covers file bytes. POSIX targets also require executable mode on the staged entry point. */
        bool HasLauncherMode(DistributionPlatform platform, const std::filesystem::path &path) {
            if (platform != DistributionPlatform::Linux && platform != DistributionPlatform::MacOS)
                return true;
            using std::filesystem::perms;
            constexpr auto executable = perms::owner_exec | perms::group_exec | perms::others_exec;
            std::error_code error;
            const auto status = std::filesystem::symlink_status(path, error);
            return !error && std::filesystem::is_regular_file(status) && status.permissions() != perms::unknown &&
                   (status.permissions() & executable) != perms::none;
        }
#endif

        /** @brief Match the dedicated product to the preflight-selected artifacts and provider role. */
        bool ServerProfile(const NetworkServerReleaseInput &input) noexcept {
            const auto &request = input.plan.Request();
            const auto &profile = request.profile;
            const auto &target = input.network;
            const auto &content = profile.Content();
            return profile.Product().kind == DistributionProductKind::GameDedicatedServer &&
                   profile.ArtifactClass() == DistributionArtifactClass::InstallableProduct && content.executables &&
                   content.assets == ReleaseAssetPolicy::SinglePackage && (content.runtimeLibraries || input.libraries.empty()) &&
                   request.signingSelected == input.signing.has_value() &&
                   (!input.signing || input.signing->signedPayloadDigest != Sha256Digest{}) &&
                   target.selection.role == Network::NetworkProjectRole::DedicatedServer &&
                   target.product.supportedRoles == Network::NetworkProjectRoleSet::DedicatedServer &&
                   target.requirements.requiredRoles == Network::NetworkProjectRoleSet::DedicatedServer;
        }

        /** @brief Require actual runtime bytes. ReleaseArtifactManifest checks portable paths and duplicate identities. */
        bool ServerFiles(const NetworkServerReleaseInput &input) {
            const auto present = [](const ReleaseArtifactRecord &file) {
                return file.size && file.digest != Sha256Digest{};
            };
            const auto binary = [&](const ReleaseArtifactRecord &file) {
                return present(file) && file.role == ReleaseArtifactRole::Binary && file.path.starts_with("bin/");
            };
            if (!binary(input.executable) || !std::ranges::all_of(input.libraries, binary) || !present(input.archive) ||
                input.archive.role != ReleaseArtifactRole::AssetArchive || input.archive.path != "assets.horo")
                return false;
            bool notices = false;
            for (const auto &file : input.notices) {
                if (!present(file) || file.role != ReleaseArtifactRole::Notice)
                    return false;
                if (file.path == "checksums.txt")
                    continue;
                if (!file.path.starts_with("notices/"))
                    return false;
                notices = true;
            }
            return notices == input.plan.Request().profile.IncludesLicensesAndNotices();
        }

        /** @brief Retain the exact manifest spelling alongside the portable sort key. */
        struct ServerPath final {
            std::string_view spelling;
            std::string folded;
        };

        /** @brief A shared directory must have one exact spelling, even on a case-insensitive staging volume. */
        bool ConflictingPaths(const ServerPath &left, const ServerPath &right) {
            if (right.folded.starts_with(left.folded))
                return true;
            const auto mismatch = std::ranges::mismatch(left.folded, right.folded);
            const std::string_view common{left.folded.begin(), mismatch.in1};
            const auto separator = common.rfind('/');
            return separator != std::string_view::npos && left.spelling.substr(0, separator) != right.spelling.substr(0, separator);
        }

        /** @brief Folded sorting groups all descendants of each directory, so adjacent pairs suffice. */
        bool HasLayoutConflict(std::span<const ReleaseArtifactRecord> artifacts) {
            std::vector<ServerPath> paths;
            paths.reserve(artifacts.size());
            for (const auto &artifact : artifacts) {
                auto &path = paths.emplace_back(ServerPath{artifact.path, artifact.path}).folded;
                std::ranges::transform(path, path.begin(), [](char c) {
                    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
                });
                // Sort at a component boundary so "game.helper" cannot separate "game/" from "game/lib".
                path.push_back('/');
            }
            std::ranges::sort(paths, {}, &ServerPath::folded);
            return std::ranges::adjacent_find(paths, ConflictingPaths) != paths.end();
        }

        /** @brief Only the server assembler emits network claims. Release validates canonical JSON and distinct names. */
        bool ServerEvidence(const NetworkServerReleaseInput &input) {
            const auto foreign = [](const ReleaseManifestExtension &item) {
                return !item.name.starts_with("horo.network.");
            };
            const auto declared = [&](const ReleaseManifestExtension &item) {
                return foreign(item) && item.canonicalJson.starts_with('{') && item.canonicalJson != "{}";
            };
            return declared(input.gameplay) && declared(input.scene) && std::ranges::all_of(input.additionalEvidence, foreign);
        }

        /** @brief Use release-owned identity and version fields. Never serialize the plan or a host command line. */
        ReleaseArtifactManifestData ServerInventory(const NetworkServerReleaseInput &input) {
            const auto &request = input.plan.Request();
            ReleaseArtifactManifestData data;
            data.candidate = input.candidate;
            data.product = request.profile.Product();
            data.version = request.version.productVersion;
            data.sourceRevision = request.version.sourceRevision;
            data.platform = request.profile.Platform();
            data.architecture = request.architecture;
            data.configuration = request.configuration;
            data.build = input.network.build;
            data.toolchainId = request.toolchainId;
            data.frozen = input.plan.Identities();
            data.runtimeFeatures = input.additionalFeatures;
            data.runtimeFeatures.emplace_back("network");
            data.assetArchiveFormatVersion = input.archiveFormatVersion;
            data.signing = input.signing;
            data.artifacts = {input.executable, input.archive};
            data.artifacts.insert(data.artifacts.end(), input.libraries.begin(), input.libraries.end());
            data.artifacts.insert(data.artifacts.end(), input.notices.begin(), input.notices.end());
            data.extensions = input.additionalEvidence;
            data.extensions.push_back(input.gameplay);
            data.extensions.push_back(input.scene);
            return data;
        }

        /** @brief Bind schema evidence to the exact portable layout before publishing its manifest. */
        Manifest BindServerSchema(const NetworkSchemaReleaseInput &network, ReleaseArtifactManifestData &&data) {
            auto schema = NetworkSchemaReleaseMetadata(network, data);
            if (schema.HasError())
                return Manifest::Failure(schema.ErrorValue());
            // Schema binding has already enforced Release's portable grammar, count and path length bounds.
            if (HasLayoutConflict(data.artifacts))
                return RejectServer<ReleaseArtifactManifest>();
            data.extensions.push_back(std::move(schema).Value());
            return ReleaseArtifactManifest::Create(std::move(data));
        }
    }  // namespace

    /** @copydoc AssembleNetworkServerManifest */
    Result<Release::ReleaseArtifactManifest> AssembleNetworkServerManifest(const NetworkServerReleaseInput &input) {
        try {
            if (!ServerProfile(input) || !ServerFiles(input) || !ServerEvidence(input))
                return RejectServer<ReleaseArtifactManifest>();
            auto data = ServerInventory(input);
            const auto product = Network::SerializeNetworkProductCapabilityManifest(input.network.product);
            if (product.HasError())
                return RejectServer<ReleaseArtifactManifest>();
            data.extensions.push_back(
                {"horo.network.product", Network::NetworkProductCapabilityManifest::CurrentContractVersion, product.Value()});
            const nlohmann::json launch{{"entryPoint", input.executable.path},
                                        {"role", "dedicated"},
                                        {"scene", input.scene.name},
                                        {"gameplay", input.gameplay.name}};
            data.extensions.push_back({"horo.network.server", 1, launch.dump()});
            return BindServerSchema(input.network, std::move(data));
        } catch (const std::exception &) {
            return RejectServer<ReleaseArtifactManifest>();
        }
    }

    /** @copydoc VerifyNetworkServerArtifact */
    Result<void> VerifyNetworkServerArtifact(const NetworkServerReleaseInput &input, const Release::VerifiedReleaseCandidate &verified) {
        const auto expected = AssembleNetworkServerManifest(input);
        if (expected.HasError())
            return Result<void>::Failure(expected.ErrorValue());
        try {
            if (verified.RevalidateTree(expected.Value()).HasError())
                return RejectServer<void>();
#if defined(__linux__) || defined(__APPLE__)
            if (!HasLauncherMode(expected.Value().Data().platform, verified.Root() / input.executable.path))
                return RejectServer<void>();
#endif
        } catch (const std::exception &) {
            return RejectServer<void>();
        }
        return Result<void>::Success();
    }
}  // namespace Horo::Application
