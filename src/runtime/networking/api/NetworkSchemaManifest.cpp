#include "Horo/Network/NetworkSchemaManifest.h"

#include "Horo/Network/NetworkErrors.h"
#include "NetworkSchemaSerializers.h"
#include "NetworkTargetTransport.h"

#include <algorithm>
#include <nlohmann/json.hpp>

namespace Horo::Network {
    namespace {
        using Json = nlohmann::json;

        template <class T> Result<T> Invalid() {
            return Result<T>::Failure(MakeError(NetworkErrors::NetworkTargetManifestInvalid));
        }

        /** @brief Hash explicit canonical JSON, never object memory, filenames or runtime state. */
        Sha256Digest DigestText(std::string_view value) {
            return ComputeSha256(std::as_bytes(std::span{value}));
        }

        /** @brief Registry validation precedes all copies. Numeric arrays avoid compiler and locale representations. */
        template <class T, class Encode> Json Canonical(std::span<const T> rows, Encode encode) {
            std::vector<T> sorted(rows.begin(), rows.end());
            std::ranges::sort(sorted);
            auto result = Json::array();
            for (const auto &row : sorted)
                result.push_back(encode(row));
            return result;
        }

        /** @brief Require a complete codec for every emitted message in one bounded protocol family. */
        Result<Sha256Digest> ProtocolDigest(const NetworkSchemaDeclarations &input, ProtocolVersion &minimumRequired) {
            const auto &protocol = input.protocol;
            if (protocol.protocols.size() != 1 || protocol.messages.empty() || protocol.messages.size() != input.messages.codecs.size())
                return Invalid<Sha256Digest>();
            const auto identities = ProtocolIdentityRegistry::Create(protocol);
            if (identities.HasError())
                return Result<Sha256Digest>::Failure(identities.ErrorValue());
            const auto codecs = MessageCodecRegistry::Create(input.messages, identities.Value());
            if (codecs.HasError())
                return Result<Sha256Digest>::Failure(codecs.ErrorValue());
            const auto &family = protocol.protocols.front();
            for (const auto &message : protocol.messages) {
                const auto codec = codecs.Value().FindCodec(family.id, message.id);
                if (!codec || codec->schema != message.schema || !codec->supportedVersions.Contains(message.version))
                    return Invalid<Sha256Digest>();
            }
            if (input.requiredFeatures.size() > protocol.features.size())
                return Invalid<Sha256Digest>();
            std::vector<ProtocolFeatureId> required(input.requiredFeatures.begin(), input.requiredFeatures.end());
            std::ranges::sort(required);
            if (std::ranges::adjacent_find(required) != required.end())
                return Invalid<Sha256Digest>();
            minimumRequired = family.versions.minimum;
            Json out;
            out["required"] = Json::array();
            for (const auto id : required) {
                const auto feature = identities.Value().FindFeature(family.id, id);
                if (!feature)
                    return Invalid<Sha256Digest>();
                minimumRequired = std::max(minimumRequired, feature->introduced);
                out["required"].push_back(id.Value());
            }
            out["family"] = family.id.Value();
            out["messages"] = Canonical(protocol.messages, [](const auto &row) {
                return Json::array({row.id.Value(), row.schema.Value(), row.version.major, row.version.minor, row.optional});
            });
            out["features"] = Canonical(protocol.features, [](const auto &row) {
                return Json::array({row.id.Value(), row.introduced.major, row.introduced.minor});
            });
            out["close"] = Canonical(protocol.closeReasons, [](const auto &row) {
                return Json::array({row.id.Value(), static_cast<unsigned>(row.kind)});
            });
            out["codecs"] = Canonical(input.messages.codecs, [](const auto &row) {
                return Json::array({row.message.Value(), row.schema.Value(), row.supportedVersions.minimum.major,
                                    row.supportedVersions.minimum.minor, row.supportedVersions.maximum.major,
                                    row.supportedVersions.maximum.minor, row.maximumPayloadBytes});
            });
            out["extensions"] = Canonical(input.messages.fields, [](const auto &row) {
                return Json::array({row.message.Value(), row.id.Value(), row.maximumEncodedBytes});
            });
            return Result<Sha256Digest>::Success(DigestText(out.dump()));
        }

        /** @brief Compare complete rows before projecting the first mismatch to its public numeric identity. */
        template <typename T, class Identity>
        std::uint64_t FirstChange(std::span<const T> a, std::span<const T> b, Identity identity) noexcept {
            const auto [left, right] = std::ranges::mismatch(a, b);
            if (left == a.end())
                return right == b.end() ? 0 : identity(*right);
            if (right == b.end())
                return identity(*left);
            return std::min(identity(*left), identity(*right));
        }

        /** @brief An absent registry differs from a present registry, even if the latter has no active members. */
        template <class Registry> bool DifferentRegistry(const Registry &left, const Registry &right) noexcept {
            if (!left || !right)
                return bool(left) != bool(right);
            return left->Fingerprint() != right->Fingerprint();
        }

        /** @brief Prefer active member changes, then compare the canonical retired identities of the same declaration. */
        template <class T, class Members, class Retired>
        NetworkSchemaDifference Difference(std::span<const T> left, std::span<const T> right, NetworkSchemaMismatch group,
                                           NetworkSchemaMismatch member, Members members, Retired retired) noexcept {
            const auto identity = [](const auto &row) {
                return row.id.Value();
            };
            const auto [a, b] = std::ranges::mismatch(left, right);
            if (a == left.end() || b == right.end() || a->id != b->id)
                return {group, FirstChange(left, right, identity)};
            auto id = FirstChange(std::span{(*a).*members}, std::span{(*b).*members}, identity);
            if (!id)
                id = FirstChange(std::span{(*a).*retired}, std::span{(*b).*retired}, [](const auto value) {
                    return value.Value();
                });
            return {id ? member : group, a->id.Value(), id};
        }

        /** @brief After target admission, test only the selected provider at packaging and installation. */
        bool SelectedSupports(const NetworkSchemaCandidate &target, const auto &accept) {
            const auto supports = [&](const auto &source) {
                const auto providers = std::span{source.providers}.first(source.providerCount);
                return std::ranges::any_of(providers, [&](const auto &entry) {
                    return entry.id == target.selection.provider && accept(entry.capabilities);
                });
            };
            return supports(target.product) && supports(target.host);
        }

        /** @brief Each selected provider must satisfy the remote contract at both packaging and installation. */
        bool SupportsPeer(const NetworkSchemaCandidate &target, const NetworkProjectSettings &peer) {
            return SelectedSupports(target, [&](const TransportCapabilities &caps) {
                return Detail::TransportMeetsProject(caps, peer);
            });
        }

        /** @brief Match the exact alternatives admitted by RPC dispatch. A delivery mode must work end to end. */
        RpcId UnsupportedRpc(const RpcDescriptorSnapshotPtr &rpcs, const NetworkSchemaCandidate &target,
                             const NetworkSchemaCandidate *peer = nullptr) {
            if (!rpcs)
                return {};
            const auto common = [&](DeliveryPolicy mode) {
                const auto available = [mode](const TransportCapabilities &caps) {
                    return caps.delivery[static_cast<std::size_t>(mode)] == TransportSupport::Available;
                };
                return SelectedSupports(target, available) && (!peer || SelectedSupports(*peer, available));
            };
            const bool reliable = common(DeliveryPolicy::ReliableOrdered);
            const bool unreliable = common(DeliveryPolicy::UnreliableUnordered) || common(DeliveryPolicy::UnreliableSequenced);
            for (const auto &rpc : rpcs->Descriptors()) {
                if ((rpc.delivery == RpcDelivery::ReliableOrdered && !reliable) || (rpc.delivery == RpcDelivery::Unreliable && !unreliable))
                    return rpc.id;
            }
            return {};
        }

        /** @brief Distinguish unavailable RPC delivery from stale or invalid candidate evidence. */
        Result<void> RevalidateManifest(const NetworkWireSchema &schema, const NetworkSchemaCandidate &candidate,
                                        std::string_view manifest) {
            const auto expected = schema.Manifest(candidate);
            if (expected.HasError())
                return Result<void>::Failure(expected.ErrorValue());
            if (expected.Value() != manifest)
                return Invalid<void>();
            return Result<void>::Success();
        }

        /** @brief Pin role constraints and authored requirements independently from the packaged capabilities. */
        Sha256Digest RequirementsDigest(const NetworkSchemaCandidate &input) {
            const auto &policy = input.project.Transport();
            const auto &caps = policy.capabilities;
            const auto values = Json::array({static_cast<unsigned>(input.requirements.requiredRoles),
                                             input.requirements.requiredProvider.Value(), static_cast<unsigned>(policy.requirement),
                                             caps.requiredDelivery, caps.requiredChannels, caps.requiredMaximumMessageBytes,
                                             static_cast<unsigned>(caps.deadline), caps.requiredMaximumDeadlineMilliseconds});
            return DigestText(values.dump());
        }

        /** @brief Verify the frozen metadata came from this project's complete declaration inventory. */
        bool MatchesCook(const ReplicationMetadataCapture &capture, const NetworkSchemaCandidate &candidate) {
            if (candidate.candidate == Sha256Digest{} || candidate.archive == Sha256Digest{} ||
                candidate.cookedReplication != capture.Fingerprint() ||
                RequireCompleteNetworkReplicationInventory(candidate.project).HasError())
                return false;
            const auto &snapshot = capture.Registered();
            const auto schemas = snapshot ? snapshot->Schemas() : std::span<const ReplicationSchemaDescriptor>{};
            const auto expected = ReplicationMetadataCapture::Build(candidate.project.ReplicationInventory(), schemas, capture.Modules());
            return expected.HasValue() && expected.Value()->Fingerprint() == candidate.cookedReplication;
        }
    }  // namespace

    /** @copydoc NetworkWireSchema::Build */
    Result<NetworkWireSchema> NetworkWireSchema::Build(const NetworkSchemaDeclarations &input) {
        using Outcome = Result<NetworkWireSchema>;
        try {
            if (!input.replication || !input.replication->Inventory())
                return Invalid<NetworkWireSchema>();
            const auto assessment = input.replication->Assess(ReplicationDeclarationUse::Cook);
            if (assessment.HasError())
                return Outcome::Failure(assessment.ErrorValue());
            if (const auto admitted = assessment.Value().RequireAdmission(); admitted.HasError())
                return Outcome::Failure(admitted.ErrorValue());
            NetworkWireSchema result;
            const auto protocol = ProtocolDigest(input, result.minimumRequired_);
            if (protocol.HasError())
                return Outcome::Failure(protocol.ErrorValue());
            const auto &registered = input.replication->Registered();
            const auto serializers = Detail::NetworkSchemaSerializerFingerprint(registered, input.rpcs, input.serializers);
            if (serializers.HasError())
                return Outcome::Failure(serializers.ErrorValue());
            result.protocol_ = input.protocol.protocols.front();
            result.replication_ = input.replication;
            result.rpcs_ = input.rpcs;
            result.protocolDigest_ = protocol.Value();
            result.serializerDigest_ = serializers.Value();
            const Json identity = {{"version", 1},
                                   {"protocol", FormatSha256(result.protocolDigest_)},
                                   {"replication", registered ? FormatSha256(registered->Fingerprint()) : ""},
                                   {"rpc", input.rpcs ? FormatSha256(input.rpcs->Fingerprint()) : ""},
                                   {"serializers", FormatSha256(result.serializerDigest_)}};
            result.digest_ = DigestText(identity.dump());
            if (!result.HandshakeFingerprint())
                return Invalid<NetworkWireSchema>();
            return Outcome::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(NetworkErrors::NetworkTargetManifestCapacityExceeded));
        }
    }

    /** @copydoc NetworkWireSchema::HandshakeFingerprint */
    std::uint64_t NetworkWireSchema::HandshakeFingerprint() const noexcept {
        std::uint64_t token{};
        for (std::size_t i{}; i < sizeof(token); ++i)
            token = (token << 8U) | digest_.bytes[i];
        return token;
    }

    /** @copydoc NetworkWireSchema::Compare */
    NetworkSchemaDifference NetworkWireSchema::Compare(const NetworkWireSchema &peer) const noexcept {
        using enum NetworkSchemaMismatch;
        if (!replication_ || !peer.replication_ || protocolDigest_ != peer.protocolDigest_)
            return {Protocol};
        if (protocol_.versions.maximum < peer.protocol_.versions.minimum || peer.protocol_.versions.maximum < protocol_.versions.minimum)
            return {Version};
        const auto &a = replication_->Registered();
        const auto &b = peer.replication_->Registered();
        if (DifferentRegistry(a, b))
            return Difference(a ? a->Schemas() : std::span<const ReplicationSchemaDescriptor>{},
                              b ? b->Schemas() : std::span<const ReplicationSchemaDescriptor>{}, Replication, Field,
                              &ReplicationSchemaDescriptor::fields, &ReplicationSchemaDescriptor::tombstonedFields);
        if (DifferentRegistry(rpcs_, peer.rpcs_))
            return Difference(rpcs_ ? rpcs_->Descriptors() : std::span<const RpcDescriptor>{},
                              peer.rpcs_ ? peer.rpcs_->Descriptors() : std::span<const RpcDescriptor>{}, Rpc, Parameter,
                              &RpcDescriptor::parameters, &RpcDescriptor::tombstonedParameters);
        if (serializerDigest_ != peer.serializerDigest_)
            return {Serializer};
        return {};
    }

    /** @copydoc NetworkWireSchema::Manifest */
    Result<std::string> NetworkWireSchema::Manifest(const NetworkSchemaCandidate &input) const {
        try {
            const auto &selected = input.selection;
            if (!replication_ || selected.protocolVersion < minimumRequired_ || selected.role == NetworkProjectRole::Standalone ||
                !AssessNetworkTarget(input.project, input.product, input.inventory, input.host, input.requirements, selected).Admitted() ||
                input.product.protocol.protocol != protocol_.id || input.product.protocol.schemaFingerprint != HandshakeFingerprint() ||
                input.product.protocol.supportedVersions != protocol_.versions || !MatchesCook(*replication_, input))
                return Invalid<std::string>();
            if (UnsupportedRpc(rpcs_, input).IsValid())
                return Result<std::string>::Failure(MakeError(NetworkErrors::TransportDeliveryUnsupported));
            const auto &product = input.product;
            const auto encoded = SerializeNetworkProductCapabilityManifest(product);
            if (encoded.HasError())
                return Result<std::string>::Failure(encoded.ErrorValue());
            const Json manifest = {{"version", 1},
                                   {"candidate", FormatSha256(input.candidate)},
                                   {"archive", FormatSha256(input.archive)},
                                   {"requirements", FormatSha256(RequirementsDigest(input))},
                                   {"metadata", FormatSha256(input.cookedReplication)},
                                   {"product", FormatSha256(DigestText(encoded.Value()))},
                                   {"build", product.build.Value()},
                                   {"role", static_cast<unsigned>(selected.role)},
                                   {"provider", selected.provider.Value()},
                                   {"project", input.project.Fingerprint().Value()},
                                   {"protocol", protocol_.id.Value()},
                                   {"selectedVersion", Json::array({selected.protocolVersion.major, selected.protocolVersion.minor})},
                                   {"wire", FormatSha256(digest_)},
                                   {"handshake", HandshakeFingerprint()}};
            return Result<std::string>::Success(manifest.dump());
        } catch (const std::bad_alloc &) {
            return Result<std::string>::Failure(MakeError(NetworkErrors::NetworkTargetManifestCapacityExceeded));
        }
    }

    /** @copydoc CompareNetworkSchemaManifests */
    Result<NetworkSchemaDifference> CompareNetworkSchemaManifests(const NetworkWireSchema &client,
                                                                  const NetworkSchemaCandidate &clientTarget,
                                                                  std::string_view clientManifest, const NetworkWireSchema &server,
                                                                  const NetworkSchemaCandidate &serverTarget,
                                                                  std::string_view serverManifest) {
        using Outcome = Result<NetworkSchemaDifference>;
        if (const auto a = RevalidateManifest(client, clientTarget, clientManifest); a.HasError())
            return Outcome::Failure(a.ErrorValue());
        if (const auto b = RevalidateManifest(server, serverTarget, serverManifest); b.HasError())
            return Outcome::Failure(b.ErrorValue());
        using enum NetworkProjectRole;
        const auto &left = clientTarget.selection;
        const auto &right = serverTarget.selection;
        if (left.role != Client || (right.role != DedicatedServer && right.role != ListenServer))
            return Outcome::Success({NetworkSchemaMismatch::Role});
        if (left.provider != right.provider || !SupportsPeer(clientTarget, serverTarget.project) ||
            !SupportsPeer(serverTarget, clientTarget.project))
            return Outcome::Success({NetworkSchemaMismatch::Provider});
        if (left.protocolVersion != right.protocolVersion)
            return Outcome::Success({NetworkSchemaMismatch::Version});
        const auto difference = client.Compare(server);
        if (difference.kind != NetworkSchemaMismatch::None)
            return Outcome::Success(difference);
        if (const auto rpc = UnsupportedRpc(client.rpcs_, clientTarget, &serverTarget); rpc.IsValid())
            return Outcome::Success({NetworkSchemaMismatch::Provider, rpc.Value()});
        return Outcome::Success({});
    }
}  // namespace Horo::Network
