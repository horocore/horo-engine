#include "../../helpers/GameplayModuleTestSupport.h"
#include "../../unit/runtime/physics/PhysicsSceneActivationTestSupport.h"
#include "HeadlessInitialStateAuthority.h"
#include "HeadlessPrefabIntent.h"
#include "Horo/Assets/AssetCook.h"
#include "Horo/Assets/AssetProvider.h"
#include "Horo/Network/NetworkPrefabLifecycle.h"
#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Runtime/Save/SaveCanonicalCodec.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Scene/CookedSceneDefinition.h"
#include "NetworkInitialStateProductTestSupport.h"
#include "NetworkModeHostTestSupport.h"
#include "NetworkProductPrefabTestSupport.h"

#include <array>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <thread>

namespace Horo::Network {
    namespace {
        using namespace PrefabProductTestSupport;

        /** @brief Explicit replica-side delegate for the server-only initial-state fixture. */
        class UnusedInitialReceiver final : public INetworkInitialStateHost {
        public:
            Result<NetworkPeerId> ClientRecipient(const PeerSessionLifecycle &) override {
                return Unexpected<NetworkPeerId>();
            }

            Result<std::optional<ReplicationInitialStateSnapshot>> Capture(const ReplicationWorldReadLease &,
                                                                           const ReplicationWorldLifecycle &, const PeerSessionLifecycle &,
                                                                           std::size_t) override {
                return Unexpected<std::optional<ReplicationInitialStateSnapshot>>();
            }

            Result<NetworkInitialStateTarget> PrepareReceiver(const ReplicationInboundAuthority &, ReplicationWorldLifecycle &,
                                                              std::span<const ReplicationInitialOwnership>, std::uint64_t) override {
                return Unexpected<NetworkInitialStateTarget>();
            }

            unsigned calls{};

        private:
            template <typename T> Result<T> Unexpected() {
                ++calls;
                return Result<T>::Failure(MakeError(NetworkErrors::AuthenticationRejected));
            }
        };

        /** @brief Test composition's explicit mapping from a live accepted credential to a simulation peer. */
        class PrefabInitialAuthority final : public Application::Internal::IHeadlessInitialStateAuthority {
        public:
            Result<Application::Internal::HeadlessInitialRecipient> Resolve(const AuthenticationResult &authenticated,
                                                                            const ReplicationWorldReadLease &world) const override {
                using Grant = Result<Application::Internal::HeadlessInitialRecipient>;
                ++resolutions;
                const auto recipient = std::ranges::find(credentials, authenticated, &Credential::first);
                if (recipient == credentials.end())
                    return Grant::Failure(MakeError(NetworkErrors::AuthenticationRejected));
                Application::Internal::HeadlessInitialRecipient grant{recipient->second, 9, {}};
                for (const auto &row : world.Mapping().Entries())
                    grant.ownership.push_back({row.object, Id<ReplicationRoleRevision>(owner ? 7 : 6), owner});
                grant.activity = activity;
                if (afterResolve)
                    afterResolve();
                return Grant::Success(std::move(grant));
            }

            using Credential = std::pair<AuthenticationResult, NetworkPeerId>;
            std::vector<Credential> credentials;
            std::optional<NetworkPeerId> owner;
            std::vector<ReplicationUpdateActivity> activity;
            std::function<void()> afterResolve;
            mutable unsigned resolutions{};
        };

        /** @brief Confirms the exact delivered manifest through the authenticated product control lane. */
        void ConfirmInitialManifest(ModeBindingTests::BindingFixture &wire, ConnectionHandle peer, const NetworkInitialStateStamp &stamp,
                                    std::uint64_t now) {
            const auto receipt = EncodeNetworkInitialStateReceipt(stamp).Value();
            const auto &route = wire.setup.policy.initialState->control;
            const MessageEnvelopePayloadView frame{route.protocol, route.id, route.schema, {1, 0}, MessageSequenceNumber{1}, {}, 0,
                                                   receipt};
            std::array<std::byte, 512> buffer{};
            const auto bytes = EncodeMessageEnvelopePayloadInto(frame, *wire.setup.codecs, buffer).Value();
            wire.transport.event = {.kind = NetworkTransportEventKind::PacketReceived,
                                    .connection = peer,
                                    .channel = {},
                                    .delivery = DeliveryPolicy::ReliableOrdered,
                                    .payload = {buffer.begin(), buffer.begin() + bytes}};
            wire.transport.queued = true;
            const auto report = wire.dispatcher->RunNetworkPoll(now).Value();
            if (report.lastPacketRejection)
                UNSCOPED_INFO(report.lastPacketRejection->message);
            REQUIRE(report.rejectedPackets == 0);
        }

        /** @brief Decodes the full Update against independent, exact recipient, schema and committed Scene evidence. */
        NetworkObjectId CheckCommittedSnapshot(const MessageEnvelope &frame, const ReplicationWorldReadLease &world,
                                               NetworkPeerId recipient, std::uint64_t tick, const Runtime::RuntimeSceneView &scene) {
            // Decode against the current roster without relying on selection order or private wire offsets.
            const auto serializers = MovementRegistry();
            for (const auto &mapping : world.Mapping().Entries()) {
                const ReplicationInitialOwnership ownership{mapping.object, Id<ReplicationRoleRevision>(6)};
                const auto role = ProjectInitialReplicationRole(ownership, mapping, world.Descriptor().session, recipient).Value();
                auto codec = ReplicationStateCodec::Create(serializers, role, ReplicationRecordKind::Update, 9).Value();
                const auto decoded = codec->Decode(frame.payload, mapping);
                if (decoded.HasError())
                    continue;
                CHECK(decoded.Value().SimulationTick() == tick);
                CHECK(decoded.Value().PublicationRevision() == tick);
                const auto fields = decoded.Value().Fields();
                REQUIRE(fields.size() == 1);
                CHECK(fields.front().field == NativePrefabDeclaration().schema.fields.front().id);
                const auto transform = scene.Get(mapping.entity).Value().localTransform;
                REQUIRE(transform);
                CHECK(std::get<double>(fields.front().value) == transform->translation.x);
                return decoded.Value().Object();
            }
            FAIL("Expected an independently decodable full snapshot for a current object.");
        }

        /** @brief Delivers Prefab records through the authenticated client dispatcher used by the product. */
        void DeliverReplicaRecord(ProductOwners &owners, const NetworkPrefabLifecycleRecord &record,
                                  MessageSequenceNumber::ValueType sequence) {
            const auto payload = EncodeNetworkPrefabLifecycle(record).Value();
            const auto &message = owners.worldSetup.policy.prefabLifecycle->control;
            MessageEnvelopePayloadView frame{message.protocol, message.id, message.schema, {1, 0}, MessageSequenceNumber{sequence}, {}, 0,
                                             payload};
            std::array<std::byte, 1024> bytes{};
            const auto size = EncodeMessageEnvelopePayloadInto(frame, *owners.worldSetup.codecs, bytes).Value();
            auto &transport = owners.binding->transport;
            transport.event = {.kind = NetworkTransportEventKind::PacketReceived,
                               .connection = Connection(),
                               .channel = {},
                               .delivery = DeliveryPolicy::ReliableOrdered,
                               .payload = {bytes.begin(), bytes.begin() + size}};
            transport.queued = true;
            const auto delivered = owners.binding->dispatcher->RunNetworkPoll(22);
            REQUIRE(delivered.HasValue());
            REQUIRE(delivered.Value().rejectedPackets == 0);
        }

        /** @brief Check one committed update attempt and return its correlation for comparison across ticks. */
        std::uint64_t CheckUpdateTrace(NetworkTrace &trace, ConnectionHandle connection, std::uint64_t tick, bool encoded) {
            constexpr std::array stages{NetworkTraceStage::Schedule, NetworkTraceStage::Capture, NetworkTraceStage::Encode};
            std::array<NetworkTraceRecord, stages.size() + 1> records{};
            const auto drained = trace.Drain(records);
            CHECK(drained.dropped == 0);
            REQUIRE(drained.copied == (encoded ? stages.size() : 1));
            REQUIRE(records.front().correlation != 0);
            for (std::size_t i{}; i < drained.copied; ++i) {
                const auto &record = records[i];
                CHECK(record.connection == connection);
                CHECK(record.tick == tick);
                CHECK(record.stage == stages[i]);
                CHECK(record.correlation == records.front().correlation);
                CHECK(record.status == Telemetry::SpanStatus::Succeeded);
                CHECK(record.duration.count() >= 0);
                CHECK(record.operation != 0);
                if (i)
                    CHECK(record.operation != records[i - 1].operation);
            }
            return records.front().correlation;
        }

        /** @brief Builds the authority wire fixture for an exact replicated parent reference. */
        std::vector<std::byte> IntentWithReplicatedParent(NetworkObjectId parent) {
            Runtime::CanonicalValueWriter writer;
            REQUIRE(writer.WriteUInt16(1).HasValue());
            REQUIRE(writer.WriteVec3({3, 4, 5}).HasValue());
            REQUIRE(writer.WriteQuaternion({}).HasValue());
            REQUIRE(writer.WriteVec3({1, 1, 1}).HasValue());
            REQUIRE(writer.WriteBool(true).HasValue());
            REQUIRE(writer.WriteUInt8(2).HasValue());
            REQUIRE(writer.WriteUInt64(parent.Epoch().Value()).HasValue());
            REQUIRE(writer.WriteUInt64(parent.Slot()).HasValue());
            REQUIRE(writer.WriteUInt32(parent.Generation()).HasValue());
            REQUIRE(writer.WriteUInt16(0).HasValue());
            REQUIRE(writer.WriteUInt16(0).HasValue());
            REQUIRE(writer.WriteBool(false).HasValue());
            const auto encoded = std::move(writer).Finalize().Value();
            return {encoded.Bytes().begin(), encoded.Bytes().end()};
        }
    }  // namespace

    TEST_CASE("Dedicated product authority maps a real native cooked Prefab through the canonical world",
              "[integration][network][mode][replication][prefab]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for actual product world activation.");
        enum class GrantCase {
            SharedInitial,
            ReplacePeer,
            StreamSnapshots,
            ScheduledSnapshots
        };
        const auto grantCase =
            GENERATE(GrantCase::SharedInitial, GrantCase::ReplacePeer, GrantCase::StreamSnapshots, GrantCase::ScheduledSnapshots);
        CAPTURE(grantCase);
        const bool replacePeerDuringGrant = grantCase == GrantCase::ReplacePeer;
        const bool scheduled = grantCase == GrantCase::ScheduledSnapshots;
        const bool streamSnapshots = scheduled || grantCase == GrantCase::StreamSnapshots;
        using namespace Application::Internal;
        const auto kind = NetworkModeWorldKind::AuthorityServer;
        const auto mode = NetworkProjectRole::DedicatedServer;
        const std::array worlds{World(kind, 51)};
        const auto prefab = Assets::AssetId::Parse("12345678-1234-4234-8234-123456789abc").Value();
        const auto type = Assets::AssetTypeId::Parse("core.prefab").Value();
        JobSystem jobs{{1, 8}};
        Assets::AssetRegistry registry;
        Assets::MemoryAssetProvider bytes;
        Assets::AssetLoadService loads{jobs, bytes};
        REQUIRE(registry
                    .Publish({{prefab, type, ProjectPath::Parse("assets/spawn.prefab").Value(),
                               ProjectPath::Parse("assets/spawn.prefab.horo").Value()}})
                    .status == Assets::AssetRegistryBuildStatus::Complete);
        const auto artifact = PutNetworkPrefab(bytes, prefab, type);
        Runtime::SceneDefinitionBuilder builder{{19}, {1}};
        constexpr auto spawnerObject = Runtime::SceneObjectId{10};
        Runtime::RuntimeEntityDefinition spawner{.object = spawnerObject};
        spawner.components.behaviors.emplace_back(Gameplay::BehaviorInstanceId{1},
                                                  Gameplay::BehaviorTypeId::Parse("game.tests.prefab_spawner").Value(), 1, true,
                                                  std::vector<Gameplay::BehaviorField>{{"asset", prefab.ToString()},
                                                                                       {"digest", FormatSha256(artifact)}});
        builder.Add(std::move(spawner));
        constexpr auto otherObject = Runtime::SceneObjectId{11};
        if (scheduled)
            builder.Add(Runtime::RuntimeEntityDefinition{.object = otherObject, .localTransform = {.translation = {17, 0, 0}}});
        auto definition = std::make_shared<const Runtime::RuntimeSceneDefinition>(std::move(builder).Build().Value());
        HeadlessSceneLoadBoundary load = ProductSceneLoad();
        const auto declaration = NativePrefabDeclaration();
        HeadlessSceneActivationInput input{.mode = Physics::PhysicsRuntimeMode::Canonical,
                                           .settings = Physics::Settings(),
                                           .registry = registry,
                                           .loads = loads,
                                           .load = load,
                                           .prefabLoads = &loads,
                                           .publicTransforms =
                                               HeadlessSceneTransformReplication{declaration.schema.id,
                                                                                 declaration.schema.version,
                                                                                 {{declaration.schema.fields.front().id,
                                                                                   SceneReplicationProperty::TranslationX}}}};
        if (streamSnapshots)
            input.replicatedSceneObjects.push_back({declaration.schema.id, declaration.schema.version, spawnerObject});
        if (scheduled)
            input.replicatedSceneObjects.push_back({declaration.schema.id, declaration.schema.version, otherObject});
        const auto authoredCount = input.replicatedSceneObjects.size();
        Gameplay::GameplayReplicationAdmissionPolicy admission;
        admission.inventory.completeness = NetworkReplicationInventoryCompleteness::Complete;
        admission.inventory.declarations = {declaration};
        admission.use = ReplicationDeclarationUse::ServerActivation;
        const GameplayWorldSelection selection{.moduleId = "game.tests",
                                               .nativeArtifact = HORO_TEST_GAME_MODULE_PATH,
                                               .descriptorRevision = Tests::ReadDescriptorRevision(HORO_TEST_GAME_MODULE_REVISION_PATH),
                                               .prefabPermission = GameplayPrefabPermission::Granted,
                                               .moduleRetirements = std::make_shared<Gameplay::GameModuleRetirementQueue>()};
        auto projectInput = DefaultNetworkProjectSettings(Id<NetworkProjectSettingsId>(10)).Value();
        projectInput.supportedRoles = NetworkProjectRoleSet::Standalone | NetworkProjectRoleSet::DedicatedServer;
        projectInput.transport.requirement = NetworkProjectTransportRequirement::Required;
        projectInput.transport.capabilities.requiredDelivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] = true;
        projectInput.transport.capabilities.requiredChannels = 2;
        projectInput.transport.capabilities.requiredMaximumMessageBytes = 1024;
        projectInput.replication = admission.inventory;
        const auto project = NetworkProjectSettings::Create(projectInput).Value();
        const auto facts = ProductFacts(project, mode, false);
        const auto owners = std::make_shared<ProductOwners>();
        const auto authority = std::make_shared<PrefabInitialAuthority>();
        const auto delegate = std::make_shared<UnusedInitialReceiver>();
        std::shared_ptr<NetworkTrace> updateTrace;
        std::optional<HeadlessAuthorityUpdateLimits> limits;
        if (streamSnapshots) {
            const auto &profile = project.Profile();
            limits = HeadlessAuthorityUpdateLimits{profile.maxCapturedObjectsPerTick.value, profile.maxCandidatesPerConnectionPerTick.value,
                                                   profile.maxSerializedFieldsPerConnectionPerTick.value};
            if (scheduled) {
                updateTrace = std::make_shared<NetworkTrace>();
                limits->trace = updateTrace;
                limits->scheduling = std::make_shared<const NetworkProjectSettings>(project);
                limits->probe = {std::make_shared<NetworkDebugger>(), {1, 2, worlds.front().scene.value, 1}};
                REQUIRE(limits->probe.debugger->Begin(limits->probe.source, true));
            }
        }
        const auto initialState = std::make_shared<HeadlessInitialStateHost>(authority, delegate, nullptr, nullptr, limits);
        input.initialSceneState = initialState;
        owners->worldSetup =
            InitialProductTestSupport::InitialSetup(initialState, streamSnapshots ? initialState : nullptr, streamSnapshots);
        if (auto &updates = owners->worldSetup.policy.stateUpdates; updates)
            updates->maximumBytesPerTick = 1024;
        if (scheduled)
            owners->worldSetup.policy.stateUpdates->maximumMessagesPerTick = 1;
        std::uint64_t fixedTick{};
        owners->onTransportFixed = [&fixedTick, authority](const Runtime::FixedStepContext &context) {
            fixedTick = context.simulationTick;
            for (auto &row : authority->activity)
                row.committedTick = fixedTick;
        };
        auto factories = ComposeHeadlessSceneNetworkServices(definition, input, ProductFactories(owners), selection, admission);
        REQUIRE(factories.HasValue());
        auto composition = std::move(factories).Value();
        const INetworkModeService *sceneOwner{};
        auto &sceneFactory = composition.factories.services[static_cast<std::size_t>(NetworkModeServiceKind::Scene)];
        sceneFactory = [factory = std::move(sceneFactory), &sceneOwner](const NetworkModeServiceRequest &request) {
            auto created = factory(request);
            if (created.HasValue())
                sceneOwner = created.Value().get();
            return created;
        };
        DeterministicClock clock;
        auto host = NetworkProductHost::Create(clock,
                                               {project,
                                                facts.product,
                                                facts.inventory,
                                                facts.host,
                                                facts.requirements,
                                                facts.selection,
                                                6,
                                                worlds,
                                                {},
                                                owners->sessions,
                                                NetworkWorldCompositionPurpose::Gameplay,
                                                owners->worldSetup,
                                                composition.fixedParticipant,
                                                composition.pollRetirement},
                                               std::move(composition.factories))
                        .Value();
        const auto started = host->Startup();
        if (started.HasError())
            UNSCOPED_INFO(started.ErrorValue().message);
        REQUIRE(started.HasValue());
        REQUIRE(host->RunFrame().HasValue());
        REQUIRE(sceneOwner);
        const auto source = AcquireHeadlessPublicTransforms(*sceneOwner);
        REQUIRE(source);
        const auto scene = worlds.front().scene;
        const auto role = host->Role(kind, scene).Value();
        const auto snapshot = [&] {
            return host
                ->AcquireReplication(kind, {scene, *role.worldSession, Runtime::RuntimePhase::NetworkFlush, 1},
                                     ReplicationWorldCapability::CaptureCanonicalState)
                .Value();
        };
        REQUIRE(snapshot().Mapping().Entries().size() == authoredCount);
        const auto awaitMappings = [&](std::size_t count) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            do {
                clock.Advance(Duration::FromNanoseconds(16'666'667));
                REQUIRE(host->RunFrame().HasValue());
                auto captured = snapshot();
                if (captured.Mapping().Entries().size() == count)
                    return captured;
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL("Expected the complete Prefab mapping transition.");
            return snapshot();
        };
        const auto spawned = awaitMappings(authoredCount + 2);
        const auto initialEntries = spawned.Mapping().Entries();
        if (streamSnapshots)
            REQUIRE(initialEntries.front().provenance.authoredObject == spawnerObject);
        if (scheduled)
            REQUIRE(initialEntries[1].provenance.authoredObject == otherObject);
        const auto mappings = initialEntries.subspan(authoredCount);
        REQUIRE(mappings.size() == 2);
        const auto spawnFrameTick = fixedTick;
        REQUIRE(spawnFrameTick > 0);
        // Deferred Scene publication follows fixed commitment and invalidates that frame's old Scene view.
        const auto beforeFixed = source->BeginRead(mappings.front(), spawnFrameTick);
        REQUIRE(beforeFixed.HasError());
        CHECK(beforeFixed.ErrorValue().code.Value() == ReplicationCaptureErrors::Uncommitted.code.Value());
        std::vector<std::uint32_t> slots;
        for (const auto &mapping : mappings) {
            CHECK(mapping.entity.runtime == scene);
            CHECK(mapping.provenance.schema == admission.inventory.declarations.front().schema.id);
            CHECK_FALSE(mapping.provenance.authoredObject);
            REQUIRE(mapping.provenance.prefab);
            const auto &origin = *mapping.provenance.prefab;
            CHECK(origin.occurrence == mappings.front().object);
            CHECK(origin.source.recipe == NetworkPrefabTemplateIdentity{prefab, artifact, 3});
            slots.push_back(origin.source.entitySlot);
        }
        CHECK(slots == std::vector<std::uint32_t>{0, 2});
        const auto encodedSpawn = CaptureNetworkPrefabSpawn(spawned, mappings.front().object).Value();
        const auto prefabWire = EncodeNetworkPrefabLifecycle(encodedSpawn).Value();
        const auto decoded = DecodeNetworkPrefabLifecycle(prefabWire).Value();
        REQUIRE(decoded.spawn);
        CHECK(decoded.session == *role.worldSession);
        CHECK(decoded.spawn->recipe == NetworkPrefabTemplateIdentity{prefab, artifact, 3});
        CHECK(decoded.spawn->members[1].entitySlot == 2);
        CHECK(decoded.spawn->members[1].object == mappings[1].object);
        REQUIRE_FALSE(decoded.spawn->intent.empty());
        auto replica = Runtime::RuntimeScene::Create(*definition, {52}).Value();
        const auto reconstructed = DecodeHeadlessPrefabIntent(decoded, AssetCookTargetId::Parse("linux-x64").Value(),
                                                              Prefab::PrefabLimitProfile::Create({}).Value(), replica->View(), {});
        REQUIRE(reconstructed.HasValue());
        CHECK(reconstructed.Value().source.asset == prefab);
        CHECK(reconstructed.Value().source.artifactDigest == artifact);

        // Attach the product's live stream and send its world, authored and Prefab controls without advancing simulation.
        auto &wire = *owners->binding;
        wire.setup = owners->worldSetup;
        wire.AttachOwner(owners->sessions->WorldBinding());
        const auto binding = wire.binding.lock();
        REQUIRE(binding);
        const auto admitPeer = [&](ConnectionHandle connection, NetworkOperationGeneration generation, NetworkPeerId recipient,
                                   std::uint64_t at = 22) {
            const auto peer = ModeBindingTests::Negotiating(connection, generation);
            const auto &updates = wire.setup.policy.stateUpdates;
            ModeBindingTests::CompleteAdmission(peer, generation, owners->worldSetup.policy.initialState->feature,
                                                updates ? updates->feature : ProtocolFeatureId{},
                                                updates ? updates->ownershipFeature : ProtocolFeatureId{});
            REQUIRE(peer->Authentication());
            authority->credentials.emplace_back(*peer->Authentication(), recipient);
            REQUIRE(owners->sessions->OnSessionActivated(AdmissionEndpoint::Server, peer, generation, at).HasValue());
            wire.RegisterClient(peer);
            return peer;
        };
        const auto peer = admitPeer(Connection(), Session(), Id<NetworkPeerId>(71));
        std::shared_ptr<PeerSessionLifecycle> secondPeer;
        if (!replacePeerDuringGrant)
            secondPeer = admitPeer(ConnectionHandle::Create(3, 1).Value(), Session(8), Id<NetworkPeerId>(72));
        std::vector<std::pair<ConnectionHandle, NetworkInitialStateStamp>> manifests;
        wire.transport.observeSend = [&](ConnectionHandle destination, std::span<const std::byte> payload) {
            const auto frame = DecodeMessageEnvelope(payload, *wire.setup.codecs).Value();
            if (frame.message == wire.setup.policy.initialState->control.id)
                manifests.emplace_back(destination, ReadNetworkInitialStateStamp(frame.payload).Value());
        };
        owners->onTransportFlush = [&] {
            REQUIRE(binding->Flush(22).HasValue());
        };
        for (std::size_t frame{}; frame < 10 && authority->resolutions < authority->credentials.size(); ++frame)
            REQUIRE(host->RunFrame().HasValue());
        REQUIRE(authority->resolutions >= authority->credentials.size());
        CHECK(fixedTick == spawnFrameTick);
        REQUIRE(wire.transport.size > 0);
        CHECK(manifests.empty());
        CHECK(peer->State() == PeerSessionState::Active);

        bool replacedActivePeer{};
        if (replacePeerDuringGrant) {
            auto replacement = ModeBindingTests::Negotiating(peer->Connection(), Session(8));
            ModeBindingTests::CompleteAdmission(replacement, Session(8), owners->worldSetup.policy.initialState->feature);
            authority->afterResolve = [&, replacement] {
                *peer = std::move(*replacement);
                replacedActivePeer = peer->State() == PeerSessionState::Active && peer->Authentication()->sessionGeneration == Session(8);
            };
        }
        std::optional<Result<ReplicationCommittedRead>> committed;
        bool currentAtFlush{};
        owners->onTransportFlush = [&] {
            committed.emplace(source->BeginRead(mappings.front(), fixedTick));
            if (committed->HasValue()) {
                currentAtFlush = source->IsCurrent(committed->Value());
                source->EndRead(committed->Value());
            }
            REQUIRE(binding->Flush(22).HasValue());
        };
        clock.Advance(Duration::FromNanoseconds(16'666'667));
        const auto capturedFrame = host->RunFrame();
        owners->onTransportFlush = {};
        authority->afterResolve = {};
        wire.transport.observeSend = {};
        REQUIRE(capturedFrame.HasValue());
        REQUIRE(fixedTick > spawnFrameTick);
        REQUIRE(committed.has_value());
        if (committed->HasError())
            UNSCOPED_INFO(committed->ErrorValue().message);
        REQUIRE(committed->HasValue());
        CHECK(currentAtFlush);
        if (replacePeerDuringGrant) {
            CHECK(replacedActivePeer);
            CHECK(manifests.empty());
        } else {
            REQUIRE(manifests.size() == 2);
            CHECK(manifests[0].first == peer->Connection());
            CHECK(manifests[1].first == secondPeer->Connection());
            const NetworkInitialStateStamp expected{spawned.Descriptor().session, spawned.Descriptor().authority, fixedTick};
            CHECK(manifests[0].second == expected);
            CHECK(manifests[1].second == expected);
        }
        CHECK(delegate->calls == 0);

        if (streamSnapshots) {
            for (std::size_t index{}; index < initialEntries.size(); ++index)
                REQUIRE(binding->Flush(22).HasValue());  // Complete both bounded reliable field streams.
            CHECK(binding->AdmitWorldDispatch(peer->Connection(), Session(), *peer, 22).HasError());
            ConfirmInitialManifest(wire, peer->Connection(), manifests.front().second, 22);
            CHECK(binding->AdmitWorldDispatch(peer->Connection(), Session(), *peer, 22).HasValue());
            CHECK(binding->AdmitWorldDispatch(secondPeer->Connection(), Session(8), *secondPeer, 22).HasError());

            std::vector<std::pair<ConnectionHandle, MessageEnvelope>> updates;
            wire.transport.observeSend = [&](ConnectionHandle destination, std::span<const std::byte> payload) {
                auto frame = DecodeMessageEnvelope(payload, *wire.setup.codecs).Value();
                if (frame.message == wire.setup.policy.stateUpdates->snapshot.id)
                    updates.emplace_back(destination, std::move(frame));
            };
            auto now = std::uint64_t{22};
            owners->onTransportFlush = [&] {
                REQUIRE(binding->Flush(now).HasValue());
            };
            auto live = snapshot();
            std::vector<NetworkObjectId> delivered;
            auto lastDeliveredTick = manifests.front().second.tick;
            for (std::size_t frame{}; frame < 6; ++frame) {
                ++now;
                updates.clear();
                owners->sessionSource->Advance(Duration::FromNanoseconds(1));
                clock.Advance(Duration::FromNanoseconds(16'666'667));
                const auto updateFrame = host->RunFrame();
                if (updateFrame.HasError())
                    UNSCOPED_INFO(updateFrame.ErrorValue().message);
                REQUIRE(updateFrame.HasValue());
                live = snapshot();
                UNSCOPED_INFO("fixedTick=" << fixedTick << " mapped=" << live.Mapping().Entries().size() << " snapshots=" << updates.size()
                                           << " grantCalls=" << authority->resolutions);
                if (live.Mapping().Entries().size() != authoredCount || (delivered.empty() && updates.empty()))
                    continue;
                // A saturated stream owes both authored transforms a turn. The second peer has no receipt.
                REQUIRE(updates.size() == 1);
                REQUIRE(fixedTick > lastDeliveredTick);
                lastDeliveredTick = fixedTick;
                REQUIRE(wire.transport.lastDelivery == DeliveryPolicy::UnreliableUnordered);
                CHECK(updates.front().first == peer->Connection());
                const auto active = InspectHeadlessScene(*sceneOwner).value();
                delivered.push_back(CheckCommittedSnapshot(updates.front().second, live, Id<NetworkPeerId>(71), fixedTick, active));
                if (delivered.size() == authoredCount)
                    break;
            }
            REQUIRE(live.Mapping().Entries().size() == authoredCount);
            REQUIRE(delivered.size() == authoredCount);
            const auto nextFrame = [&] {
                ++now;
                owners->sessionSource->Advance(Duration::FromNanoseconds(1));
                clock.Advance(Duration::FromNanoseconds(16'666'667));
                REQUIRE(host->RunFrame().HasValue());
            };
            if (scheduled) {
                const auto &probe = limits->probe;
                REQUIRE(probe.debugger->Publish(probe.source, 1));
                const auto history = probe.debugger->Snapshot().scheduling;
                REQUIRE(history.size >= delivered.size());
                const auto &deferred = history.records[history.size - 1];
                CHECK(deferred.tick == lastDeliveredTick);
                CHECK(deferred.session == live.Descriptor().session);
                CHECK(deferred.recipient == Id<NetworkPeerId>(71));
                CHECK(deferred.object == delivered.front());
                CHECK(deferred.reason == NetworkBudgetOutcome::Messages);
                std::array<NetworkTraceRecord, NetworkTraceCapacity> earlier{};
                CHECK(updateTrace->Drain(earlier).dropped == 0);

                // Enable activity on a live recipient after initial publication. Drop both full updates locally.
                for (const auto &row : live.Mapping().Entries())
                    authority->activity.push_back({row.object, Id<ReplicationRoleRevision>(6), fixedTick, 1, {4}});
                const auto nextObject = [&] {
                    updates.clear();
                    nextFrame();
                    REQUIRE(updates.size() == 1);
                    REQUIRE(updates.front().first == peer->Connection());
                    return CheckCommittedSnapshot(updates.front().second, live, Id<NetworkPeerId>(71), fixedTick,
                                                  InspectHeadlessScene(*sceneOwner).value());
                };
                const auto first = nextObject();
                const auto correlation = CheckUpdateTrace(*updateTrace, peer->Connection(), fixedTick, true);
                const auto second = nextObject();
                CHECK(CheckUpdateTrace(*updateTrace, peer->Connection(), fixedTick, true) != correlation);
                REQUIRE(first != second);
                updates.clear();
                nextFrame();
                CHECK(updates.empty());
                CheckUpdateTrace(*updateTrace, peer->Connection(), fixedTick, false);
                updateTrace->Close();
                auto dirty = std::ranges::find(authority->activity, second, &ReplicationUpdateActivity::object);
                REQUIRE(dirty != authority->activity.end());
                ++dirty->publicationRevision;
                CHECK(nextObject() == second);
                CHECK(updateTrace->Drain(earlier).copied == 0);
                updateTrace.reset();
                CHECK(nextObject() == first);
                authority->activity.clear();
            }
            owners->onTransportFlush = {};
            wire.transport.observeSend = {};
            std::ranges::sort(delivered);
            for (std::size_t i{}; i < authoredCount; ++i)
                CHECK(delivered[i] == initialEntries[i].object);

            // Only a new recipient has a confirmed roster matching the post-despawn world.
            const auto joined = admitPeer(ConnectionHandle::Create(4, 1).Value(), Session(9), Id<NetworkPeerId>(73), now);
            std::optional<NetworkInitialStateStamp> fresh;
            std::vector<ConnectionHandle> proposals;
            wire.transport.observeSend = [&](ConnectionHandle destination, std::span<const std::byte> payload) {
                const auto frame = DecodeMessageEnvelope(payload, *wire.setup.codecs).Value();
                if (frame.message != wire.setup.policy.initialState->control.id)
                    return;
                if (frame.payload.size() == 104 && frame.payload.front() == std::byte{0x48}) {
                    proposals.push_back(destination);
                    CHECK(frame.payload.back() == std::byte{73});
                } else if (destination == joined->Connection() && !fresh) {
                    fresh = ReadNetworkInitialStateStamp(frame.payload).Value();
                }
            };
            owners->onTransportFlush = [&] {
                REQUIRE(binding->Flush(now).HasValue());
            };
            for (int i = 0; i < 8 && !fresh; ++i)
                nextFrame();
            REQUIRE(fresh);
            for (std::size_t i{}; i < authoredCount; ++i)
                nextFrame();
            ConfirmInitialManifest(wire, joined->Connection(), *fresh, now);
            REQUIRE(binding->AdmitWorldDispatch(joined->Connection(), Session(9), *joined, now).HasValue());
            authority->owner = Id<NetworkPeerId>(73);
            nextFrame();
            CHECK(binding->AdmitWorldDispatch(joined->Connection(), Session(9), *joined, now).HasError());
            nextFrame();
            owners->onTransportFlush = {};
            wire.transport.observeSend = {};
            CHECK(proposals == std::vector<ConnectionHandle>{joined->Connection()});
            CHECK(binding->AdmitWorldDispatch(peer->Connection(), Session(), *peer, now).HasValue());
        }

        const auto committedTick = fixedTick;
        CHECK(awaitMappings(authoredCount).Mapping().Entries().size() == authoredCount);
        CHECK(CaptureNetworkPrefabSpawn(snapshot(), decoded.occurrence).HasError());
        host->Shutdown();
        CHECK(spawned.IsRevoked());
        CHECK(CaptureNetworkPrefabSpawn(spawned, decoded.occurrence).HasError());
        CHECK(source->BeginRead(mappings.front(), committedTick).HasError());
    }

    TEST_CASE("Network Prefab intent reconstructs typed inputs and authored references in the local Scene",
              "[integration][network][mode][replication][prefab]") {
        using namespace Application::Internal;
        Runtime::SceneDefinitionBuilder builder{{19}, {1}};
        builder.Add(Runtime::RuntimeEntityDefinition{.object = {10}});
        const auto definition = std::move(builder).Build().Value();
        auto authority = Runtime::RuntimeScene::Create(definition, {51}).Value();
        auto replica = Runtime::RuntimeScene::Create(definition, {52}).Value();
        const auto source = authority->View().Find({10}).value();
        const auto local = replica->View().Find({10}).value();
        REQUIRE(source != local);
        const auto binding = Prefab::PrefabPropertyId::Create(21).Value();
        const Prefab::PrefabSpawnRequest request{
            .placement = {.translation = {3.0F, 4.0F, 5.0F}, .scale = {2.0F, 3.0F, 4.0F}},
            .parent = source,
            .initialization = {{{7}, Math::Quaternion{}},
                               {{6}, Math::Vec3{1, 2, 3}},
                               {{5}, Math::Vec2{4, 5}},
                               {{4}, std::string{"ready"}},
                               {{3}, 3.5},
                               {{2}, std::int64_t{-24}},
                               {{1}, true}},
            .bindings = {{binding, source}},
        };
        const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
        auto encoded = EncodeHeadlessPrefabIntent(request, limits, authority->View(), {});
        REQUIRE(encoded.HasValue());
        const auto target = AssetCookTargetId::Parse("linux-x64").Value();
        NetworkPrefabLifecycleRecord record{.spawn = NetworkPrefabSpawnRecord{.intent = std::move(encoded).Value()}};
        const auto result = DecodeHeadlessPrefabIntent(record, target, limits, replica->View(), {});
        REQUIRE(result.HasValue());
        const auto &restored = result.Value();
        CHECK(restored.placement.translation == request.placement.translation);
        CHECK(restored.placement.scale == request.placement.scale);
        CHECK(restored.parent == local);
        REQUIRE(restored.bindings.size() == 1);
        CHECK(restored.bindings.front().id == binding);
        CHECK(restored.bindings.front().target == local);
        REQUIRE(restored.initialization.size() == request.initialization.size());
        for (std::size_t index = 0; index < restored.initialization.size(); ++index) {
            const auto &expected = request.initialization[request.initialization.size() - index - 1];
            CHECK(restored.initialization[index].id == expected.id);
            CHECK(restored.initialization[index].value == expected.value);
        }
        record.spawn->intent.push_back(std::byte{});
        CHECK(DecodeHeadlessPrefabIntent(record, target, limits, replica->View(), {}).HasError());
    }

    TEST_CASE("Configured network client automatically reconstructs and retires a protected cooked Prefab",
              "[integration][network][mode][replication][prefab]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for actual product world activation.");
        using namespace Application::Internal;
        constexpr auto kind = NetworkModeWorldKind::Client;
        constexpr auto mode = NetworkProjectRole::Client;
        const std::array worlds{World(kind, 52)};
        const auto asset = Assets::AssetId::FromBytes({8});
        const auto type = Assets::AssetTypeId::Parse("core.prefab").Value();
        JobSystem jobs{{1, 8}};
        Assets::AssetRegistry registry;
        Assets::MemoryAssetProvider bytes;
        Assets::AssetLoadService loads{jobs, bytes};
        REQUIRE(registry
                    .Publish({{asset, type, ProjectPath::Parse("assets/replica.prefab").Value(),
                               ProjectPath::Parse("assets/replica.prefab.horo").Value()}})
                    .status == Assets::AssetRegistryBuildStatus::Complete);
        const auto artifact = PutNetworkPrefab(bytes, asset, type);
        Runtime::SceneDefinitionBuilder builder{{19}, {1}};
        builder.Add(Runtime::RuntimeEntityDefinition{.object = {10}});
        auto definition = std::make_shared<const Runtime::RuntimeSceneDefinition>(std::move(builder).Build().Value());
        const HeadlessSceneLoadBoundary load = ProductSceneLoad();
        const HeadlessSceneActivationInput input{.mode = Physics::PhysicsRuntimeMode::Canonical,
                                                 .settings = Physics::Settings(),
                                                 .registry = registry,
                                                 .loads = loads,
                                                 .load = load,
                                                 .prefabLoads = &loads,
                                                 .prefabTarget = AssetCookTargetId::Parse("linux-x64").Value()};
        Gameplay::GameplayReplicationAdmissionPolicy admission;
        admission.inventory.completeness = NetworkReplicationInventoryCompleteness::Complete;
        admission.inventory.declarations = {NativePrefabDeclaration()};
        const GameplayWorldSelection selection{.moduleId = "game.tests",
                                               .nativeArtifact = HORO_TEST_GAME_MODULE_PATH,
                                               .descriptorRevision = Tests::ReadDescriptorRevision(HORO_TEST_GAME_MODULE_REVISION_PATH),
                                               .prefabPermission = GameplayPrefabPermission::Granted,
                                               .moduleRetirements = std::make_shared<Gameplay::GameModuleRetirementQueue>()};
        auto projectInput = DefaultNetworkProjectSettings(Id<NetworkProjectSettingsId>(10)).Value();
        projectInput.supportedRoles = NetworkProjectRoleSet::Standalone | NetworkProjectRoleSet::Client;
        projectInput.transport.requirement = NetworkProjectTransportRequirement::Required;
        projectInput.transport.capabilities.requiredDelivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] = true;
        projectInput.transport.capabilities.requiredChannels = 2;
        projectInput.transport.capabilities.requiredMaximumMessageBytes = 1024;
        projectInput.replication = admission.inventory;
        const auto project = NetworkProjectSettings::Create(projectInput).Value();
        const auto facts = ProductFacts(project, mode, false);
        const auto owners = std::make_shared<ProductOwners>();
        owners->selectedMode = mode;
        owners->worldSetup = ModeBindingTests::Setup(800);
        owners->worldSetup.policy.prefabLifecycle = NetworkPrefabLifecyclePolicy{{owners->worldSetup.policy.control.protocol,
                                                                                  WireIdentity<MessageTypeId>(12),
                                                                                  WireIdentity<MessageSchemaId>(13),
                                                                                  {1, 0},
                                                                                  false},
                                                                                 owners->worldSetup.policy.feature};
        auto factories = ComposeHeadlessSceneNetworkServices(definition, input, ProductFactories(owners), selection, admission);
        REQUIRE(factories.HasValue());
        DeterministicClock clock;
        auto host = NetworkProductHost::Create(clock,
                                               {project,
                                                facts.product,
                                                facts.inventory,
                                                facts.host,
                                                facts.requirements,
                                                facts.selection,
                                                6,
                                                worlds,
                                                {.localPlayer = true},
                                                owners->sessions,
                                                NetworkWorldCompositionPurpose::Gameplay,
                                                owners->worldSetup},
                                               std::move(factories).Value().factories)
                        .Value();
        REQUIRE(host->Startup().HasValue());
        owners->binding->binding = owners->sessions->WorldBinding();
        auto peer = AdmittedSession();
        REQUIRE(host->AdmitClientSession(kind, peer, Connection(), Session()).HasValue());
        PublishProductClient(*host, owners, peer);
        const auto scene = worlds.front().scene;
        const auto session = host->Role(kind, scene).Value().worldSession.value();
        const auto read = [&] {
            return host
                ->AcquireReplication(kind, {scene, session, Runtime::RuntimePhase::NetworkPoll},
                                     ReplicationWorldCapability::ApplyAuthoritativeState)
                .Value();
        };
        REQUIRE(read().Mapping().Entries().empty());
        const auto epoch = read().Descriptor().authority;
        const auto anchor = NetworkObjectId::Create(epoch, 8, 2).Value();
        const auto child = NetworkObjectId::Create(epoch, 9, 3).Value();
        const auto schema = admission.inventory.declarations.front().schema.id;
        auto authorityScene = Runtime::RuntimeScene::Create(*definition, {51}).Value();
        const auto parent = authorityScene->View().Find({10}).value();
        const Prefab::PrefabSpawnRequest request{.placement = {.translation = {3, 4, 5}}, .parent = parent};
        const auto limits = Prefab::PrefabLimitProfile::Create({}).Value();
        auto intent = EncodeHeadlessPrefabIntent(request, limits, authorityScene->View(), {}).Value();
        const NetworkPrefabLifecycleRecord spawn{session, anchor,
                                                 NetworkPrefabSpawnRecord{{asset, artifact, 3},
                                                                          {{0, anchor, schema, {1, 0}}, {2, child, schema, {1, 0}}},
                                                                          std::move(intent)}};
        SECTION("unknown cooked template is rejected before publication") {
            const auto empty = read();
            auto unknown = spawn;
            unknown.spawn->recipe.asset = Assets::AssetId::FromBytes({99});
            DeliverReplicaRecord(*owners, unknown, 2);
            TestSupport::RequireError(host->RunFrame(), Prefab::PrefabErrors::AssetNotFound);
            CHECK(empty.Mapping().Entries().empty());
            CHECK(empty.IsRevoked());
        }
        SECTION("shutdown cancels accepted but unpublished reconstruction") {
            const auto empty = read();
            DeliverReplicaRecord(*owners, spawn, 2);
            host->Shutdown();
            CHECK(empty.Mapping().Entries().empty());
            CHECK(empty.IsRevoked());
        }
        const auto awaitMapping = [&](std::size_t count, std::size_t previous) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            do {
                clock.Advance(Duration::FromNanoseconds(16'666'667));
                auto frame = host->RunFrame();
                if (frame.HasError())
                    UNSCOPED_INFO(frame.ErrorValue().message);
                REQUIRE(frame.HasValue());
                const auto current = read();
                const auto entries = current.Mapping().Entries();
                if (entries.size() == count)
                    return;
                CHECK(entries.size() == previous);
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL("Timed out waiting for the complete client Prefab mapping.");
        };
        SECTION("a replicated parent may arrive after its dependent") {
            const auto delayedAnchor = NetworkObjectId::Create(epoch, 6, 2).Value();
            const auto delayedChild = NetworkObjectId::Create(epoch, 7, 3).Value();
            const NetworkPrefabLifecycleRecord dependent{session, delayedAnchor,
                                                         NetworkPrefabSpawnRecord{spawn.spawn->recipe,
                                                                                  {{0, delayedAnchor, schema, {1, 0}},
                                                                                   {2, delayedChild, schema, {1, 0}}},
                                                                                  IntentWithReplicatedParent(anchor)}};
            DeliverReplicaRecord(*owners, dependent, 2);
            REQUIRE(host->RunFrame().HasValue());
            CHECK(read().Mapping().Entries().empty());
            SECTION("later arrival releases the dependent") {
                DeliverReplicaRecord(*owners, spawn, 3);
                awaitMapping(2, 0);
                awaitMapping(4, 2);
                const auto complete = read();
                CHECK(complete.Mapping().Entries().front().object == delayedAnchor);
                DeliverReplicaRecord(*owners, {session, delayedAnchor, std::nullopt}, 4);
                awaitMapping(2, 4);
                DeliverReplicaRecord(*owners, {session, anchor, std::nullopt}, 5);
                awaitMapping(0, 2);
                host->Shutdown();
            }
            SECTION("a lost prerequisite exhausts the recovery window without publishing a partial group") {
                const auto empty = read();
                auto result = Result<void>::Success();
                for (int frame = 0; frame < 256 && result.HasValue(); ++frame)
                    result = host->RunFrame();
                TestSupport::RequireError(result, NetworkErrors::NetworkObjectMappingUnknown);
                CHECK(empty.Mapping().Entries().empty());
                CHECK(empty.IsRevoked());
            }
        }
        SECTION("a complete replica is published before any later lifecycle change") {
            DeliverReplicaRecord(*owners, spawn, 2);
            awaitMapping(2, 0);
            const auto published = read();
            const auto entries = published.Mapping().Entries();
            REQUIRE(entries.size() == 2);
            CHECK(entries.front().object == anchor);
            CHECK(entries.front().entity.runtime == scene);
            CHECK(entries.back().object == child);
            REQUIRE(entries.back().provenance.prefab);
            CHECK(entries.back().provenance.prefab->source.entitySlot == 2);
            SECTION("despawn retires the whole group") {
                DeliverReplicaRecord(*owners, {session, anchor, std::nullopt}, 3);
                awaitMapping(0, 2);
                host->Shutdown();
            }
            SECTION("duplicate occurrence stops the client with the original mapping intact") {
                DeliverReplicaRecord(*owners, spawn, 3);
                TestSupport::RequireError(host->RunFrame(), NetworkErrors::NetworkObjectMappingConflict);
            }
            SECTION("stale despawn stops the client with the original mapping intact") {
                const auto stale = NetworkObjectId::Create(epoch, anchor.Slot(), 1).Value();
                DeliverReplicaRecord(*owners, {session, stale, std::nullopt}, 3);
                TestSupport::RequireError(host->RunFrame(), NetworkErrors::ReplicationWorldStale);
            }
            CHECK(published.IsRevoked());
            CHECK(published.Mapping().Entries().size() == 2);
        }
    }

}  // namespace Horo::Network
