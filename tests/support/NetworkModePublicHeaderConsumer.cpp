#include "Horo/Network/AdmissionProtection.h"
#include "Horo/Network/InboundMessageDispatcher.h"
#include "Horo/Network/InterestPolicy.h"
#include "Horo/Network/LocalCorrectionPresentation.h"
#include "Horo/Network/NetworkAdmissionController.h"
#include "Horo/Network/NetworkAuthoredScenePage.h"
#include "Horo/Network/NetworkInitialStateStream.h"
#include "Horo/Network/NetworkModeComposition.h"
#include "Horo/Network/NetworkObjectMapping.h"
#include "Horo/Network/NetworkPrefabLifecycle.h"
#include "Horo/Network/NetworkWorldBinding.h"
#include "Horo/Network/RemotePresentationBuffer.h"
#include "Horo/Network/ReplicationDormancy.h"
#include "Horo/Network/ReplicationInboundApply.h"
#include "Horo/Network/ReplicationInspection.h"
#include "Horo/Network/ReplicationInterest.h"
#include "Horo/Network/ReplicationScheduler.h"
#include "Horo/Network/ReplicationSnapshotHistory.h"
#include "Horo/Network/ReplicationStateCapture.h"
#include "Horo/Network/ReplicationStateCodec.h"
#include "Horo/Network/ReplicationWorldBudget.h"
#include "Horo/Network/RpcGameplayDispatch.h"
#include "Horo/Network/SceneReplicationApplyOwner.h"
#include "Horo/Network/SceneReplicationCommitSource.h"
#include "Horo/Network/SpatialInterest.h"

#include <type_traits>

static_assert(std::is_same_v<decltype(&Horo::Network::NetworkModeComposition::CurrentClientOwnership),
                             decltype(&Horo::Network::NetworkModeComposition::InitialClientOwnership)>);
static_assert(std::is_trivially_copyable_v<Horo::Network::ReplicationOwnershipTransfer>);
static_assert(std::is_same_v<decltype(&Horo::Network::RpcGameplayDispatch::TransferOwnershipAtSafePoint),
                             Horo::Result<Horo::Network::ReplicationRoleBinding> (Horo::Network::RpcGameplayDispatch::*)(
                                 const Horo::Network::ReplicationWorldWorkRequest &, const Horo::Network::ReplicationOwnershipTransfer &,
                                 std::uint64_t)>);

namespace {
    template <typename Dispatcher>
    concept BypassesRpcFactory =
        requires(Horo::Network::RpcDescriptorSnapshotPtr descriptors, Horo::Network::ReplicationWorldLifecycle &world,
                 const Horo::Network::RpcDispatchLimits &limits) { Dispatcher({}, descriptors, world, limits); };
    template <typename Dispatcher>
    concept BypassesInboundFactory =
        requires(Horo::Network::INetworkTransport &transport, const Horo::Network::MessageCodecRegistry &codecs,
                 const Horo::Network::InboundDispatchLimits &limits) { Dispatcher({}, transport, codecs, limits); };
    template <typename Capture>
    concept BypassesCaptureFactory = requires { Capture({}, nullptr); };
    template <typename Codec>
    concept BypassesStateCodecFactory =
        requires(std::shared_ptr<const Horo::Network::ReplicationSerializerRegistry> serializers,
                 Horo::Network::ReplicationRoleBinding recipient, Horo::Network::ReplicationStateCodecLimits limits,
                 std::vector<Horo::Network::FieldId> fields,
                 Horo::Sha256Digest fingerprint) { Codec({}, serializers, recipient, std::uint64_t{1}, limits, fields, fingerprint); };
    template <typename Source>
    concept BypassesSceneSourceFactory =
        requires(std::shared_ptr<Horo::Runtime::RuntimeScene> scene, std::vector<Horo::Network::SceneReplicationFieldBinding> fields) {
            Source({}, scene, fields);
        };
    static_assert(!std::is_default_constructible_v<Horo::Network::ProofIssuanceAuthorization>);
    static_assert(!std::is_copy_constructible_v<Horo::Network::NetworkAdmissionController>);
    static_assert(!std::is_copy_constructible_v<Horo::Network::NetworkInitialStateInbox>);
    static_assert(std::is_abstract_v<Horo::Network::INetworkStateUpdateHost>);
    static_assert(std::is_default_constructible_v<Horo::Network::NetworkStateUpdatePolicy>);
    static_assert(std::is_same_v<decltype(Horo::Network::NetworkWorldBindingSetup::stateUpdateHost),
                                 std::shared_ptr<Horo::Network::INetworkStateUpdateHost>>);
    static_assert(!std::is_default_constructible_v<Horo::Network::NetworkAdmissionController>);
    template <typename Controller>
    concept BypassesAdmissionFactory = requires { Controller{{}, {}}; };
    static_assert(!BypassesAdmissionFactory<Horo::Network::NetworkAdmissionController>);
    static_assert(std::is_same_v<decltype(&Horo::Network::IInboundSessionHost::OnTransportEvent),
                                 void (Horo::Network::IInboundSessionHost::*)(const Horo::Network::NetworkTransportEvent &) noexcept>);
    static_assert(!BypassesRpcFactory<Horo::Network::RpcGameplayDispatch>);
    static_assert(!BypassesInboundFactory<Horo::Network::InboundMessageDispatcher>);
    static_assert(!BypassesCaptureFactory<Horo::Network::ReplicationStateCapture>);
    static_assert(!BypassesStateCodecFactory<Horo::Network::ReplicationStateCodec>);
    static_assert(!BypassesSceneSourceFactory<Horo::Network::SceneReplicationCommitSource>);
    using SceneApplyOwner = Horo::Network::SceneReplicationApplyOwner;
    using SceneServiceApplyFactory = Horo::Result<std::shared_ptr<SceneApplyOwner>> (*)(
        std::weak_ptr<Horo::Runtime::RuntimeSceneService>, Horo::Runtime::RuntimeSceneView, Horo::Runtime::RuntimeDispatchEvidence,
        Horo::Network::ReplicationSchemaId, Horo::Network::ReplicationSchemaVersion,
        std::span<const Horo::Network::SceneReplicationFieldBinding>);
    static_assert(std::is_same_v<decltype(&SceneApplyOwner::CreateForService), SceneServiceApplyFactory>);
    static_assert(std::is_same_v<decltype(&Horo::Network::SceneReplicationCommitSource::AcquireCaptureReadAfterCommit),
                                 Horo::Result<Horo::Network::ReplicationWorldCaptureRead> (Horo::Network::SceneReplicationCommitSource::*)(
                                     const Horo::Network::ReplicationWorldLifecycle &, Horo::Runtime::RuntimePhase,
                                     const Horo::CancellationToken &) const>);
    static_assert(std::is_same_v<Horo::Network::RpcScalar, std::variant<std::int64_t, std::uint64_t, double>>);
    static_assert(std::is_default_constructible_v<Horo::Network::RpcGameplayPolicy>);
    static_assert(!std::is_copy_constructible_v<Horo::Network::ReplicationStateCapture>);
    static_assert(!std::is_copy_constructible_v<Horo::Network::ReplicationStateCodec>);
    static_assert(!std::is_copy_constructible_v<Horo::Network::ReplicationSnapshotHistory>);
    static_assert(!std::is_default_constructible_v<Horo::Network::ReplicationSnapshotHistory>);
    static_assert(!std::is_default_constructible_v<Horo::Network::ReplicationDecodedState>);
    static_assert(!std::is_default_constructible_v<Horo::Network::ReplicationInboundApply>);
    static_assert(!std::is_default_constructible_v<Horo::Network::SceneReplicationApplyOwner>);
    static_assert(!std::is_copy_constructible_v<Horo::Network::ReplicationCaptureWriter>);
    static_assert(std::is_trivially_copyable_v<Horo::Network::RpcTerminalTotals>);
}  // namespace

int main() {
    static_assert(std::is_same_v<decltype(&Horo::Network::NetworkModeComposition::ServicesStarted),
                                 bool (Horo::Network::NetworkModeComposition::*)() const noexcept>);
    static_assert(Horo::Network::NetworkWorldBindingWireBytes == 60);
    static_assert(std::is_trivially_copyable_v<Horo::Network::NetworkWorldBindingRecord>);
    constexpr auto prefabAsset = Horo::Assets::AssetId::FromBytes({1});
    constexpr Horo::Network::NetworkPrefabTemplateIdentity prefabRecipe{prefabAsset, Horo::Sha256Digest{{2}}, 3};
    static_assert(Horo::Network::NetworkPrefabMemberSource{prefabRecipe, 2}.IsValid());
    static_assert(!Horo::Network::NetworkPrefabMemberSource{prefabRecipe, 3}.IsValid());
    static_assert(Horo::Network::MaximumNetworkPrefabLegacyBytes == 7254);
    static_assert(Horo::Network::MaximumNetworkPrefabLifecycleBytes == 11352);
    static_assert(Horo::Network::MaximumNetworkAuthoredScenePageBytes == 666);
    static_assert(!std::is_copy_constructible_v<Horo::Network::NetworkAuthoredSceneAssembly>);
    static_assert(std::is_default_constructible_v<Horo::Network::NetworkClientPrefabInbox>);
    return Horo::Network::NetworkProjectRole::Standalone == Horo::Network::NetworkProjectRole::Count ? 1 : 0;
}
