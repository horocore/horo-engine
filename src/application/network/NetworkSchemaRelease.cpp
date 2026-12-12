#include "Horo/Application/NetworkSchemaRelease.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <exception>
#include <string_view>
#include <utility>
#include <variant>

namespace Horo::Application {
    namespace {
        using Network::NetworkSchemaCandidate;
        using Network::NetworkSchemaDifference;
        using Release::ReleaseArtifactManifest;
        using Release::ReleaseArtifactManifestData;
        using Release::ReleaseManifestExtension;

        constexpr std::string_view ExtensionName{"horo.network.schema"};
        constexpr std::uint32_t ExtensionVersion = 1;

        /** @brief Avoid exposing release paths, source revisions or parser diagnostics. */
        template <typename T> [[nodiscard]] Result<T> Invalid() {
            return Result<T>::Failure(MakeError(Network::NetworkErrors::NetworkTargetManifestInvalid));
        }

        /** @brief Match typed platform identities whose numeric values differ across the two contracts. */
        [[nodiscard]] bool MatchesPlatform(Release::DistributionPlatform platform, Network::NetworkTargetPlatform target) noexcept {
            using enum Release::DistributionPlatform;
            switch (platform) {
                case Linux:
                    return target == Network::NetworkTargetPlatform::Linux;
                case MacOS:
                    return target == Network::NetworkTargetPlatform::MacOS;
                case Windows:
                    return target == Network::NetworkTargetPlatform::Windows;
            }
            return false;
        }

        /** @brief Dedicated authorities have a separate release product while a listen server uses the game runtime. */
        [[nodiscard]] bool MatchesProduct(const NetworkSchemaReleaseInput &input, const ReleaseArtifactManifestData &data) noexcept {
            using enum Network::NetworkProjectRole;
            if (data.build != input.build || !data.product.componentId.empty() ||
                !std::holds_alternative<Release::GameProductVersion>(data.version) ||
                !MatchesPlatform(data.platform, input.product.platform))
                return false;
            if (input.selection.role == DedicatedServer)
                return data.product.kind == Release::DistributionProductKind::GameDedicatedServer;
            return (input.selection.role == Client || input.selection.role == ListenServer) &&
                   data.product.kind == Release::DistributionProductKind::GameRuntime;
        }

        /** @brief Pin the complete canonical candidate before the network extension, including all other evidence. */
        [[nodiscard]] Result<NetworkSchemaCandidate> Bind(const NetworkSchemaReleaseInput &input, ReleaseArtifactManifestData data) {
            if (!MatchesProduct(input, data))
                return Invalid<NetworkSchemaCandidate>();

            const auto base = ReleaseArtifactManifest::Create(std::move(data));
            if (base.HasError() || std::ranges::find(base.Value().Data().extensions, ExtensionName, &ReleaseManifestExtension::name) !=
                                       base.Value().Data().extensions.end())
                return Invalid<NetworkSchemaCandidate>();

            Sha256Digest archive{};
            for (const auto &artifact : base.Value().Artifacts()) {
                if (artifact.role != Release::ReleaseArtifactRole::AssetArchive)
                    continue;
                if (archive != Sha256Digest{} || artifact.size == 0 || artifact.digest == Sha256Digest{})
                    return Invalid<NetworkSchemaCandidate>();
                archive = artifact.digest;
            }
            if (archive == Sha256Digest{})
                return Invalid<NetworkSchemaCandidate>();
            return Result<NetworkSchemaCandidate>::Success({input.project, input.product, input.inventory, input.host, input.requirements,
                                                            input.selection, base.Value().Digest(), archive, input.cookedReplication});
        }

        /** @brief The text always borrows from the caller's immutable manifest, never the temporary projection. */
        struct Evidence final {
            NetworkSchemaCandidate candidate;
            std::string_view text;
        };

        /** @brief Remove only our own extension to reproduce the candidate pin without a self-reference. */
        [[nodiscard]] Result<Evidence> Read(const NetworkSchemaReleaseInput &input, const ReleaseArtifactManifest &manifest) {
            const auto &extensions = manifest.Data().extensions;
            const auto found = std::ranges::find(extensions, ExtensionName, &ReleaseManifestExtension::name);
            if (found == extensions.end() || found->version != ExtensionVersion)
                return Invalid<Evidence>();
            auto projection = manifest.Data();
            projection.extensions.erase(projection.extensions.begin() + (found - extensions.begin()));
            const auto candidate = Bind(input, std::move(projection));
            if (candidate.HasError())
                return Result<Evidence>::Failure(candidate.ErrorValue());
            return Result<Evidence>::Success({candidate.Value(), found->canonicalJson});
        }
    }  // namespace

    /** @copydoc NetworkSchemaReleaseMetadata */
    Result<ReleaseManifestExtension> NetworkSchemaReleaseMetadata(const NetworkSchemaReleaseInput &input,
                                                                  ReleaseArtifactManifestData data) {
        try {
            const auto candidate = Bind(input, std::move(data));
            if (candidate.HasError())
                return Result<ReleaseManifestExtension>::Failure(candidate.ErrorValue());
            auto text = input.schema.Manifest(candidate.Value());
            if (text.HasError())
                return Result<ReleaseManifestExtension>::Failure(text.ErrorValue());
            return Result<ReleaseManifestExtension>::Success({std::string{ExtensionName}, ExtensionVersion, std::move(text).Value()});
        } catch (const std::exception &) {
            // Release canonicalization can throw on malformed text. Keep its diagnostics outside the network contract.
            return Invalid<ReleaseManifestExtension>();
        }
    }

    /** @copydoc CompareNetworkSchemaReleases */
    Result<NetworkSchemaDifference> CompareNetworkSchemaReleases(const NetworkSchemaReleaseInput &client,
                                                                 const ReleaseArtifactManifest &clientManifest,
                                                                 const NetworkSchemaReleaseInput &server,
                                                                 const ReleaseArtifactManifest &serverManifest) {
        try {
            const auto left = Read(client, clientManifest);
            if (left.HasError())
                return Result<NetworkSchemaDifference>::Failure(left.ErrorValue());
            const auto right = Read(server, serverManifest);
            if (right.HasError())
                return Result<NetworkSchemaDifference>::Failure(right.ErrorValue());
            return Network::CompareNetworkSchemaManifests(client.schema, left.Value().candidate, left.Value().text, server.schema,
                                                          right.Value().candidate, right.Value().text);
        } catch (const std::exception &) {
            return Invalid<NetworkSchemaDifference>();
        }
    }

    /** @copydoc NetworkReleaseCompatibilityProbe::NetworkReleaseCompatibilityProbe */
    NetworkReleaseCompatibilityProbe::NetworkReleaseCompatibilityProbe(NetworkSchemaReleaseInput candidate, NetworkSchemaReleaseInput peer,
                                                                       ReleaseArtifactManifest manifest,
                                                                       Release::VerifiedReleaseCandidate verified)
        : candidate_(std::move(candidate)), peer_(std::move(peer)), manifest_(std::move(manifest)), verified_(std::move(verified)) {}

    /** @copydoc NetworkReleaseCompatibilityProbe::Kind */
    Release::ReleaseCandidateSmokeKind NetworkReleaseCompatibilityProbe::Kind() const noexcept {
        return Release::ReleaseCandidateSmokeKind::Compatibility;
    }

    /** @copydoc NetworkReleaseCompatibilityProbe::Check */
    Result<void> NetworkReleaseCompatibilityProbe::Check(const std::filesystem::path &, const ReleaseArtifactManifest &manifest) {
        // A peer receipt binds the previous check, not the current contents of its staging directory.
        try {
            if (verified_.RevalidateTree(manifest_).HasError())
                return Invalid<void>();
        } catch (const std::exception &) {
            return Invalid<void>();
        }
        const auto comparison = candidate_.selection.role == Network::NetworkProjectRole::Client
                                    ? CompareNetworkSchemaReleases(candidate_, manifest, peer_, manifest_)
                                    : CompareNetworkSchemaReleases(peer_, manifest_, candidate_, manifest);
        if (comparison.HasError())
            return Result<void>::Failure(comparison.ErrorValue());
        if (comparison.Value().kind != Network::NetworkSchemaMismatch::None)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::HandshakeIncompatible));
        return Result<void>::Success();
    }
}  // namespace Horo::Application
