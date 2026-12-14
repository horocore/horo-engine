#include "AiTestSupport.h"
#include "Horo/AI/AISaveCapture.h"
#include "Horo/AI/AIScenePerceptionSource.h"
#include "Horo/AI/PerceptionSenseProvider.h"
#include "Horo/Gameplay/PerceptionEventSource.h"
#include "Horo/Network/NetworkWorldBinding.h"
#include "Horo/Runtime/RuntimeHost.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace Horo::AI {
    namespace {
        using Gameplay::CommittedPerceptionDelivery;
        using Gameplay::PerceptionEventSource;
        using Gameplay::PerceptionFilterDecision;
        using TestSupport::ExpectError;
        using TestSupport::MakeIdentity;

        static_assert(!std::is_default_constructible_v<PerceptionEventAdmission>);

        [[nodiscard]] PerceptionListenerDescriptor Listener(const std::uint64_t id, const SenseTypeId sense,
                                                            const StimulusTypeId stimulus) {
            PerceptionListenerDescriptor descriptor;
            descriptor.identity = MakeIdentity<PerceptionListenerTypeId>(id);
            descriptor.origin = {.provider = MakeIdentity<PerceptionProviderId>(1)};
            descriptor.displayName = "event listener";
            descriptor.sense = sense;
            descriptor.stimuli[0].identity = stimulus;
            descriptor.stimulusCount = 1;
            return descriptor;
        }

        [[nodiscard]] PerceptionDescriptorRegistry Registry() {
            const PerceptionDescriptorOrigin origin{.provider = MakeIdentity<PerceptionProviderId>(1)};
            const std::array senses{SenseTypeDescriptor{SenseTypeIds::Damage, origin, "damage", {}},
                                    SenseTypeDescriptor{SenseTypeIds::Touch, origin, "touch", {}},
                                    SenseTypeDescriptor{SenseTypeIds::Hearing, origin, "hearing", {}},
                                    SenseTypeDescriptor{SenseTypeIds::Team, origin, "team", {}}};
            const std::array stimuli{StimulusTypeDescriptor{StimulusTypeIds::Damage, origin, "damage", 1, {}},
                                     StimulusTypeDescriptor{StimulusTypeIds::Contact, origin, "contact", 1, {}},
                                     StimulusTypeDescriptor{StimulusTypeIds::Sound, origin, "sound", 1, {}},
                                     StimulusTypeDescriptor{StimulusTypeIds::Team, origin, "team", 1, {}}};
            const std::array listeners{Listener(10, SenseTypeIds::Damage, StimulusTypeIds::Damage),
                                       Listener(11, SenseTypeIds::Touch, StimulusTypeIds::Contact),
                                       Listener(12, SenseTypeIds::Team, StimulusTypeIds::Team),
                                       Listener(13, SenseTypeIds::Hearing, StimulusTypeIds::Sound)};
            auto result = PerceptionDescriptorRegistry::Capture({senses, stimuli, listeners}, {});
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        /** @brief Fake service readiness; role validation executes in the production host composition. */
        class ReadyService final : public Network::INetworkModeService {
        public:
            Result<void> Prepare() override {
                return Result<void>::Success();
            }

            Result<void> Activate() override {
                return Result<void>::Success();
            }

            Result<void> RunPhase(Runtime::RuntimePhase) override {
                return Result<void>::Success();
            }

            Result<void> RunFixedTick(const Runtime::FixedStepContext &) override {
                return Result<void>::Success();
            }

            void Shutdown() noexcept override {
                // This readiness-only fixture owns no resources; the production host revokes its role grants.
            }
        };

        /** @brief Author a real canonical server control inventory; no peer authentication or role is fabricated. */
        [[nodiscard]] Network::NetworkWorldBindingSetup ServerWorldBinding() {
            const Network::ProtocolIdentityDescriptor protocol{MakeIdentity<Network::ProtocolId>(1), {{1, 0}, {1, 0}}};
            const Network::MessageIdentityDescriptor message{protocol.id,
                                                             MakeIdentity<Network::MessageTypeId>(1),
                                                             MakeIdentity<Network::MessageSchemaId>(1),
                                                             {1, 0},
                                                             false};
            const Network::FeatureIdentityDescriptor feature{protocol.id, MakeIdentity<Network::ProtocolFeatureId>(1), {1, 0}};
            auto identities =
                Network::ProtocolIdentityRegistry::Create({std::span{&protocol, 1}, std::span{&message, 1}, std::span{&feature, 1}, {}});
            REQUIRE(identities.HasValue());
            const Network::MessageCodecDescriptor codec{protocol.id,
                                                        message.id,
                                                        message.schema,
                                                        {{1, 0}, {1, 0}},
                                                        Network::NetworkWorldBindingWireBytes};
            auto codecs = Network::MessageCodecRegistry::Create({std::span{&codec, 1}, {}}, identities.Value());
            REQUIRE(codecs.HasValue());
            return {{message, feature.id, MakeIdentity<Network::NetworkPrincipalId>(1), MakeIdentity<Network::CredentialProvenanceId>(1),
                     MakeIdentity<Network::NetworkCapabilityId>(1)},
                    std::make_shared<const Network::MessageCodecRegistry>(std::move(codecs).Value()),
                    1};
        }

        [[nodiscard]] Network::NetworkModeComposition Host(const Network::NetworkProjectRole mode) {
            Network::NetworkTargetAssessment assessment;
            auto &matrix = assessment.matrix;
            matrix.build = MakeIdentity<Network::NetworkProductBuildId>(10);
            matrix.productRevision = MakeIdentity<Network::NetworkProductCapabilityRevision>(11);
            matrix.hostRevision = MakeIdentity<Network::NetworkHostCapabilityRevision>(12);
            matrix.projectRevision = MakeIdentity<Network::NetworkProjectSettingsRevision>(13);
            matrix.roles[static_cast<std::size_t>(mode)].selected = true;
            assessment.diagnostic.reason = Network::NetworkTargetFailureReason::None;
            Network::NetworkTargetSelection selection{.role = mode,
                                                      .expectedBuild = matrix.build,
                                                      .expectedProductRevision = matrix.productRevision,
                                                      .expectedHostRevision = matrix.hostRevision,
                                                      .expectedProjectRevision = matrix.projectRevision};
            Network::NetworkModeWorld world{.kind = Network::NetworkModeWorldKind::Standalone, .scene = Runtime::SceneRuntimeId{99}};
            if (mode != Network::NetworkProjectRole::Standalone) {
                selection.provider = MakeIdentity<Network::NetworkTransportProviderId>(14);
                selection.protocolVersion = {1, 0};
                world.kind = mode == Network::NetworkProjectRole::Client ? Network::NetworkModeWorldKind::Client
                                                                         : Network::NetworkModeWorldKind::AuthorityServer;
            }
            const Network::NetworkModePresentation presentation{.localPlayer = mode == Network::NetworkProjectRole::Client};
            auto plan = Network::ResolveNetworkModePlan(assessment, selection, 17, std::span{&world, 1}, presentation);
            REQUIRE(plan.HasValue());
            Network::NetworkModeFactories factories;
            for (auto &factory : factories.services)
                factory = [](const Network::NetworkModeServiceRequest &) {
                    return Result<std::unique_ptr<Network::INetworkModeService>>::Success(std::make_unique<ReadyService>());
                };
            const bool server = mode == Network::NetworkProjectRole::DedicatedServer;
            auto host = Network::NetworkModeComposition::Create(plan.Value(), std::move(factories),
                                                                server ? Network::NetworkWorldCompositionPurpose::Gameplay
                                                                       : Network::NetworkWorldCompositionPurpose::TransportQualification,
                                                                server ? std::optional{ServerWorldBinding()} : std::nullopt);
            REQUIRE(host.HasValue());
            auto composition = std::move(host).Value();
            REQUIRE(composition.Start().HasValue());
            if (server) {
                REQUIRE(composition.Role(world.kind, world.scene).HasError());
                REQUIRE(composition.RunPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges).HasValue());
                const auto published = composition.Role(world.kind, world.scene);
                REQUIRE(published.HasValue());
                REQUIRE(published.Value().authority.IsValid());
                REQUIRE(published.Value().worldSession.has_value());
            }
            return composition;
        }

        [[nodiscard]] AiControllerDescriptor Controller(const std::optional<PerceptionBlackboardProjection> projection = {}) {
            BlackboardSchemaDescriptor schemaInput;
            schemaInput.identity = MakeIdentity<BlackboardSchemaId>(1);
            schemaInput.version = 1;
            std::vector keys{BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(2),
                                                     .kind = BlackboardValueKind::Boolean,
                                                     .maximumCollectionElements = 1,
                                                     .defaultValue = BlackboardValue{BlackboardScalarValue{false}}}};
            if (projection) {
                const auto collection = [](BlackboardKeyId key, BlackboardValueKind kind) {
                    return BlackboardKeyDescriptor{.key = key,
                                                   .kind = kind,
                                                   .cardinality = BlackboardValueCardinality::Collection,
                                                   .maximumCollectionElements = 1,
                                                   .defaultValue = BlackboardValue{BlackboardCollectionValue{.elementKind = kind}}};
                };
                keys.push_back(collection(projection->sources, BlackboardValueKind::EntityReference));
                keys.push_back(collection(projection->positions, BlackboardValueKind::WorldCoordinate));
            }
            schemaInput.keys = keys;
            auto captured = BlackboardSchema::Capture(schemaInput);
            REQUIRE(captured.HasValue());
            auto schema = std::make_shared<const BlackboardSchema>(std::move(captured).Value());
            const DecisionNodeTypeId nodeType = MakeIdentity<DecisionNodeTypeId>(3);
            DecisionNodeDescriptor node;
            node.type = nodeType;
            node.origin = {DecisionDescriptorSourceKind::Native, MakeIdentity<DecisionProviderId>(4), 1};
            node.source = {"assets/ai/event_consumer.horo", 1, 1};
            DecisionAssetDescriptor asset;
            asset.asset = MakeIdentity<DecisionGraphAssetId>(5);
            asset.kind = DecisionPlanKind::BehaviorTree;
            asset.schemaVersion = CurrentDecisionAssetSchemaVersion;
            asset.blackboardSchema = schema->Identity();
            asset.requiredBlackboardSchemaVersion = {1, 1};
            asset.source = node.source;
            asset.nodes.push_back(
                {.id = MakeIdentity<DecisionNodeId>(6), .type = nodeType, .descriptorVersion = {1, 1}, .source = node.source});
            const auto compiled = DecisionAssetCompiler::Compile(asset, {}, std::array{node}, std::array{schema});
            REQUIRE(compiled.HasValue());
            REQUIRE(compiled.Value().IsValid());
            return {.controller = MakeIdentity<ControllerTypeId>(7),
                    .decisionAsset = asset.asset,
                    .decisionKind = asset.kind,
                    .blackboardSchema = std::move(schema),
                    .decisionPlan = compiled.Value().plan};
        }

        struct Fixture final {
            std::unique_ptr<Runtime::RuntimeScene> scene;
            AiSceneRuntime ai{std::move(AiSceneRuntime::Create()).Value()};
            Network::NetworkModeComposition host;
            PerceptionDescriptorRegistry registry{Registry()};
            std::unique_ptr<AiSceneActivationCandidate> activation;
            PerceptionSpatialBroadphase filtering;
            std::array<PerceptionSpatialSource, 4> sources{};
            std::array<PerceptionSpatialListener, 2> listeners{};
            AgentHandle recipient;
            AgentHandle other;

            explicit Fixture(const Network::NetworkProjectRole mode = Network::NetworkProjectRole::Standalone) : host(Host(mode)) {
                Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
                for (std::uint64_t object = 1; object <= 4; ++object) {
                    Runtime::RuntimeEntityDefinition entity;
                    entity.object = Runtime::SceneObjectId{object};
                    builder.Add(entity);
                }
                const auto definition = std::move(builder).Build();
                REQUIRE(definition.HasValue());
                auto created = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{99});
                REQUIRE(created.HasValue());
                scene = std::move(created).Value();
                const auto controller = Controller();
                AiControllerComponent binding;
                binding.controller = controller.controller;
                binding.decisionAsset = controller.decisionAsset;
                binding.blackboardSchema = controller.blackboardSchema->Identity();
                binding.requiredCapabilities = AiCapabilitySet::Of(AiCapability::Perception);
                const std::array agents{AiSceneAgentDescriptor{Entity(1), {.agent = MakeIdentity<AgentId>(1)}, binding},
                                        AiSceneAgentDescriptor{Entity(4), {.agent = MakeIdentity<AgentId>(4)}, binding}};
                auto prepared = ai.PrepareScene({AiRuntimeIncarnation::Create(77).Value(), scene->View().RuntimeId()}, agents,
                                                std::span{&controller, 1});
                REQUIRE(prepared.HasValue());
                activation = std::move(prepared).Value();
                REQUIRE(activation->ValidatePublication().HasValue());
                activation->Publish();
                const auto snapshot = ai.Snapshot().Value();
                recipient = snapshot.Agents()[0].handle;
                other = snapshot.Agents()[1].handle;
                const std::array senses{SenseTypeIds::Damage, SenseTypeIds::Touch, SenseTypeIds::Team, SenseTypeIds::Hearing};
                for (std::size_t index = 0; index < sources.size(); ++index) {
                    sources[index].entity = Entity(index + 1);
                    sources[index].layers = 1;
                    std::copy(senses.begin(), senses.end(), sources[index].senses.begin());
                    sources[index].senseCount = senses.size();
                }
                for (std::size_t index = 0; index < listeners.size(); ++index) {
                    listeners[index].entity = Entity(index == 0 ? 1 : 4);
                    std::copy(senses.begin(), senses.end(), listeners[index].senses.begin());
                    listeners[index].senseCount = senses.size();
                }
                REQUIRE(filtering.Publish(scene->View(), 1, listeners, sources).HasValue());
            }

            [[nodiscard]] Runtime::EntityRef Entity(const std::uint64_t object) const {
                return scene->View().Find(Runtime::SceneObjectId{object}).value();
            }

            [[nodiscard]] PerceptionSourceRef Source(const std::uint64_t object) const {
                return ProjectPerceptionSource(Entity(object));
            }

            [[nodiscard]] AIPerceptionMemory Memory(const AgentHandle agent) const {
                return std::move(AIPerceptionMemory::Create(99, agent)).Value();
            }

            [[nodiscard]] CommittedPerceptionDelivery Team() const {
                return {{recipient, MakeIdentity<PerceptionListenerTypeId>(12),
                         TeamMessagePerceptionEvent{41, Source(3), Source(2), Math::WorldCoordinate64::FromMillimeters(5, 0, 0)}, 1},
                        PerceptionFilterDecision::Accept};
            }

            [[nodiscard]] PerceptionEventSource Capture(const std::span<const CommittedPerceptionDelivery> records) const {
                auto captured = PerceptionEventSource::Capture(*scene, ai, host, Network::NetworkModeWorldKind::Standalone, registry,
                                                               filtering, records);
                REQUIRE(captured.HasValue());
                return std::move(captured).Value();
            }

            [[nodiscard]] CommittedPerceptionDelivery Sound() const {
                return {{recipient, MakeIdentity<PerceptionListenerTypeId>(13),
                         HearingPerceptionEvent{.source = Source(2),
                                                .location = Math::WorldCoordinate64::FromMillimeters(1000, 0, 0),
                                                .intensity = 0.5,
                                                .radiusMeters = 1,
                                                .tags = 7,
                                                .emittedTick = 3,
                                                .lifetimeTicks = 2},
                         4},
                        PerceptionFilterDecision::Accept};
            }
        };

        /** @brief Drives an approved Gameplay batch through the real scheduler's prepare and publication callbacks. */
        class HearingFixedParticipant final : public Runtime::RuntimeLifecycleParticipant {
        public:
            HearingFixedParticipant(Gameplay::GameplayHearingPublisher &publisher, const Runtime::RuntimeSceneView &scene,
                                    std::span<const Gameplay::GameplayHearingDelivery> deliveries)
                : publisher_(publisher), scene_(scene), deliveries_(deliveries) {}

            Result<void> Startup(const CancellationToken &) override {
                return Result<void>::Success();
            }

            Result<void> OnPhase(Runtime::RuntimePhase, const Runtime::FrameContext &) override {
                return Result<void>::Success();
            }

            Result<void> OnFixedUpdate(const Runtime::FixedStepContext &context) override {
                if (context.simulationTick < stageAt)
                    return Result<void>::Success();
                attempted = context.dispatchEvidence;
                auto result = sceneTick ? publisher_.PrepareForSceneTick(scene_, attempted, *sceneTick, deliveries_)
                                        : publisher_.Prepare(scene_, attempted, deliveries_);
                premature = publisher_.Commit(attempted);
                return result;
            }

            Result<void> PrepareFixedCommit(const Runtime::FixedStepContext &) override {
                return reject ? Result<void>::Failure(MakeError(AIErrors::PerceptionEventInvalid)) : Result<void>::Success();
            }

            void CommitFixedUpdate(const Runtime::FixedStepContext &context) noexcept override {
                if (context.simulationTick < stageAt)
                    return;
                committed = publisher_.Commit(context.dispatchEvidence);
                duplicate = publisher_.Commit(context.dispatchEvidence);
            }

            void AbortFixedUpdate(const Runtime::FixedStepContext &context) noexcept override {
                publisher_.Abort(context.dispatchEvidence);
            }

            void Shutdown() noexcept override {}

            Runtime::RuntimeDispatchEvidence attempted;
            std::optional<std::uint64_t> sceneTick;
            std::uint64_t stageAt{1};
            bool reject{};
            bool premature{};
            bool committed{};
            bool duplicate{};

        private:
            Gameplay::GameplayHearingPublisher &publisher_;
            Runtime::RuntimeSceneView scene_;
            std::span<const Gameplay::GameplayHearingDelivery> deliveries_;
        };

        /** @brief Checks the publisher's tick stamp and the ordinary committed hearing admission path. */
        void RequireCommittedHearing(const Fixture &fixture, const Gameplay::GameplayHearingPublisher &publisher, const bool committed) {
            const auto view = fixture.scene->View();
            CHECK(publisher.Read(view, 1).Value().empty());
            CHECK(publisher.Read(view, 3).Value().empty());
            const auto records = publisher.Read(view, 2).Value();
            REQUIRE(records.size() == (committed ? 1 : 0));
            if (records.empty())
                return;
            const auto &record = records.front();
            CHECK(record.delivery.simulationTick == 2);
            CHECK(std::get<HearingPerceptionEvent>(record.delivery.event).emittedTick == 2);
            auto memory = fixture.Memory(fixture.recipient);
            REQUIRE(fixture.Capture(std::span{&record, 1}).Deliver(0, memory).HasValue());
            CHECK(memory.StoredCount() == 1);
        }

        TEST_CASE("Gameplay hearing publishes only a committed fixed attempt to its next sensing tick", "[unit][ai][perception][hearing]") {
            Fixture fixture;
            const auto view = fixture.scene->View();
            const auto sound = fixture.Sound();
            const Gameplay::GameplayHearingDelivery proposal{sound.delivery.recipient, sound.delivery.listener,
                                                             std::get<HearingPerceptionEvent>(sound.delivery.event), sound.filter};
            std::array<Gameplay::GameplayHearingDelivery, PerceptionEventSource::MaximumDeliveries + 1> proposals;
            proposals.fill(proposal);

            struct TestClock final : Clock {
                Duration now{};

                Duration MonotonicNow() const override {
                    return now;
                }
            } clock;

            const auto quantum = Duration::FromMilliseconds(10);
            auto created = Runtime::FrameScheduler::Create(clock, {.fixedStep = quantum});
            REQUIRE(created.HasValue());
            auto scheduler = std::move(created).Value();
            Gameplay::GameplayHearingPublisher publisher{scheduler->DispatchSource(), view};
            Runtime::RuntimeLifecycle lifecycle;
            CancellationSource cancellation;
            std::size_t count = 1;
            bool rejectCommit{};
            std::optional<std::uint64_t> sceneTick;
            SECTION("successful commitment stamps an exact next-tick delivery") {}
            SECTION("a failed fixed preparation never publishes its staged hearing") {
                rejectCommit = true;
            }
            SECTION("an oversized producer batch fails before partial publication") {
                count = proposals.size();
            }
            SECTION("a Scene opened after the scheduler started uses its own sensing tick") {
                sceneTick = 1;
            }
            SECTION("a Scene cannot advance its sensing tick ahead of the scheduler") {
                sceneTick = 3;
            }
            const bool rejected = rejectCommit || count > PerceptionEventSource::MaximumDeliveries || sceneTick == 3;
            auto callback = std::make_unique<HearingFixedParticipant>(publisher, view, std::span{proposals}.first(count));
            auto &participant = *callback;
            participant.reject = rejectCommit;
            participant.sceneTick = sceneTick;
            if (sceneTick) {
                participant.stageAt = 2;
            }
            REQUIRE(lifecycle.AddParticipant(std::move(callback)).HasValue());
            REQUIRE(lifecycle.Startup(cancellation.Token()).HasValue());
            REQUIRE(scheduler->RunFrame(lifecycle, cancellation.Token(), false).HasValue());
            clock.now = quantum;
            if (sceneTick) {
                REQUIRE(scheduler->RunFrame(lifecycle, cancellation.Token(), false).HasValue());
                CHECK_FALSE(participant.committed);
                clock.now += quantum;
            }
            CHECK(scheduler->RunFrame(lifecycle, cancellation.Token(), false).HasError() == rejected);
            CHECK_FALSE(participant.premature);
            CHECK_FALSE(participant.duplicate);
            CHECK(participant.committed == !rejected);
            CHECK_FALSE(publisher.Commit(participant.attempted));
            RequireCommittedHearing(fixture, publisher, !rejected);
            if (sceneTick && !rejected) {
                clock.now += quantum;
                ExpectError(scheduler->RunFrame(lifecycle, cancellation.Token(), false), AIErrors::PerceptionEventStale);
                RequireCommittedHearing(fixture, publisher, true);
            }
            scheduler->RetireDispatch();
            const auto retired = publisher.Read(view, 2);
            REQUIRE(retired.HasError());
            CHECK(retired.ErrorValue().code.Value() == AIErrors::PerceptionEventUnauthorized.code.Value());
        }

        TEST_CASE("headless committed hearing coalesces sound facts for the same source and listener",
                  "[unit][ai][perception][events][hearing]") {
            Fixture server(Network::NetworkProjectRole::DedicatedServer);
            auto memory = server.Memory(server.recipient);
            auto other = server.Memory(server.other);
            std::array records{server.Sound(), server.Sound()};
            auto &latest = std::get<HearingPerceptionEvent>(records[1].delivery.event);
            latest.location = Math::WorldCoordinate64::FromMillimeters(900, 0, 0);
            const auto source =
                PerceptionEventSource::Capture(*server.scene, server.ai, server.host, Network::NetworkModeWorldKind::AuthorityServer,
                                               server.registry, server.filtering, records);
            REQUIRE(source.HasValue());
            REQUIRE(source.Value().Deliver(0, memory).HasValue());
            REQUIRE(source.Value().Deliver(1, memory).HasValue());
            REQUIRE(source.Value().Deliver(0, memory).HasValue());
            ExpectError(source.Value().Deliver(1, other), AIErrors::PerceptionEventInvalid);
            const auto snapshot = memory.Snapshot(4, PerceptionSceneLiveness(*server.scene)).Value();
            REQUIRE(snapshot.count == 1);
            CHECK(snapshot.entries[0].key.sense == SenseTypeIds::Hearing);
            CHECK(snapshot.entries[0].key.stimulus == StimulusTypeIds::Sound);
            CHECK(snapshot.entries[0].lastKnownPosition == latest.location);
            ExpectError(other.Observe({.key = snapshot.entries[0].key}, 4), AIErrors::PerceptionEventUnauthorized);
            CHECK(other.StoredCount() == 0);
        }

        /** @brief Uses the installed Save participant and decodes its sealed canonical AI record. */
        Result<AiCanonicalState> CaptureThroughSave(const std::shared_ptr<AiSceneRuntime> &runtime,
                                                    const Runtime::RuntimeSceneView &scene) {
            using namespace Runtime;
            constexpr std::size_t maximumBytes = 32 * 1024;
            const auto binding = BindAiSaveCapture(SaveParticipantId::Parse("horo.ai.scene").Value(), SaveRecordId::FromBytes({1}).Value(),
                                                   maximumBytes, runtime, [scene] {
                return scene;
            });
            REQUIRE(binding.HasValue());
            CanonicalStateParticipantRegistry registry;
            REQUIRE(registry.Register(binding.Value().descriptor, binding.Value().adapter).HasValue());
            const auto participants = registry.Snapshot();
            REQUIRE(participants.HasValue());
            const RuntimeSaveCaptureProvenance provenance{CapturedStateId::FromBytes({2}).Value(),
                                                          {1},
                                                          scene.RuntimeId().value,
                                                          scene.StructuralRevision(),
                                                          participants.Value().Generation()};
            auto prepared = RuntimeSaveCaptureBuilder::Create(provenance, participants.Value());
            REQUIRE(prepared.HasValue());
            auto builder = std::move(prepared).Value();
            const auto captured = builder.CaptureParticipants();
            if (captured.HasError())
                return Result<AiCanonicalState>::Failure(captured.ErrorValue());
            const auto sealed = builder.Seal();
            REQUIRE(sealed.HasValue());
            REQUIRE(sealed.Value().Records().size() == 1);
            const auto &record = sealed.Value().Records().front();
            REQUIRE(record.SegmentCount() == 1);
            const auto bytes = record.Segment(0);
            return DecodeAiCanonicalStateRecord({reinterpret_cast<const std::uint8_t *>(bytes.data()), bytes.size()}, maximumBytes);
        }

        TEST_CASE("Authoritative Gameplay events enter owned memory during Scene sensing", "[unit][ai][perception][hearing]") {
            const auto runtimeOwner = std::make_shared<AiSceneRuntime>(std::move(AiSceneRuntime::Create()).Value());
            auto &runtime = *runtimeOwner;
            auto host = Host(Network::NetworkProjectRole::DedicatedServer);
            auto registry = std::make_shared<const PerceptionDescriptorRegistry>(Registry());
            const PerceptionBlackboardProjection projection{MakeIdentity<BlackboardKeyId>(3), MakeIdentity<BlackboardKeyId>(4)};
            auto controller = Controller(projection);
            const auto damage = MakeIdentity<PerceptionListenerTypeId>(10);
            const auto contact = MakeIdentity<PerceptionListenerTypeId>(11);
            const auto team = MakeIdentity<PerceptionListenerTypeId>(12);
            const auto hearing = MakeIdentity<PerceptionListenerTypeId>(13);
            bool mixed{};
            bool descriptorConflict{};
            SECTION("hearing keeps one coalesced observation per source") {}
            SECTION("all authored event kinds share one sensing and projection window") {
                mixed = true;
            }
            SECTION("a descriptor failure withdraws the whole event batch") {
                mixed = true;
                descriptorConflict = true;
            }
            controller.perceptionEndpoints = std::make_shared<const AiControllerPerceptionEndpoints>(
                AiControllerPerceptionEndpoints{.registry = registry,
                                                .listeners = mixed ? std::vector{damage, contact, team, hearing} : std::vector{hearing},
                                                .sources = mixed ? std::vector{SenseTypeIds::Hearing, SenseTypeIds::Damage,
                                                                               SenseTypeIds::Touch, SenseTypeIds::Team}
                                                                 : std::vector{SenseTypeIds::Hearing},
                                                .blackboardProjection = projection});
            const AiControllerComponent binding{.controller = controller.controller,
                                                .decisionAsset = controller.decisionAsset,
                                                .blackboardSchema = controller.blackboardSchema->Identity(),
                                                .requiredCapabilities = AiCapabilitySet::Of(AiCapability::Perception)};
            Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
            for (std::uint64_t id : {1U, 2U, 3U}) {
                const AiAgentComponent agent{.agent = MakeIdentity<AgentId>(id)};
                builder.Add({.object = Runtime::SceneObjectId{id}, .components = {.aiAgent = agent, .aiController = binding}});
            }
            const auto definition = std::move(builder).Build().Value();
            const auto scene = Runtime::RuntimeScene::Create(definition, Runtime::SceneRuntimeId{99}).Value();
            const auto view = scene->View();
            const auto listener = *view.Find(Runtime::SceneObjectId{1});
            const auto source = *view.Find(Runtime::SceneObjectId{2});
            const auto independentSource = *view.Find(Runtime::SceneObjectId{3});
            const auto soundPosition = Math::WorldCoordinate64::FromMillimeters(500, 0, 0);
            const auto independentPosition = Math::WorldCoordinate64::FromMillimeters(600, 0, 0);
            PerceptionSpatialBroadphase spatial;
            const auto generation = PerceptionSenseGeneration::Capture({}, std::make_shared<const std::atomic_bool>(true)).Value();
            const auto positions = [&](const Runtime::RuntimeSceneView &) {
                return Result<std::vector<AiScenePerceptionPosition>>::Success(
                    {{listener, {}}, {source, soundPosition}, {independentSource, independentPosition}});
            };
            const AiScenePerceptionExecution execution{.generation = generation,
                                                       .memory = {.listenerMaximumEntries = 1},
                                                       .visibleLayers = 1,
                                                       .workUnitsPerTick = 1};
            AiSceneActivationParticipant participant{runtime, std::span{&controller, 1},
                                                     AiScenePerceptionActivationInput{spatial, {}, positions, execution}};
            auto activation = participant.Prepare(definition, view);
            REQUIRE(activation.HasValue());
            REQUIRE(activation.Value()->ValidatePublication().HasValue());
            activation.Value()->Publish();

            const auto capability = runtime.CapabilityAtSafePoint();
            const auto recipient = capability.ResolveAgent(MakeIdentity<AgentId>(1)).Value();
            const auto durableKey = MakeIdentity<BlackboardKeyId>(2);
            const BlackboardValue durableValue{BlackboardScalarValue{true}};
            const auto write = [&](BlackboardWrite value) {
                auto opened = capability.BeginBlackboardWrite(recipient);
                REQUIRE(opened.HasValue());
                auto staged = std::move(opened).Value();
                REQUIRE(staged.Stage(std::move(value)).HasValue());
                REQUIRE(capability.CommitBlackboardWrite(recipient, std::move(staged)).HasValue());
            };
            write({durableKey, durableValue});
            const auto canonicalBefore = runtime.CaptureCanonicalState(view);
            REQUIRE(canonicalBefore.HasValue());
            const CommittedPerceptionDelivery sound{{recipient, hearing,
                                                     HearingPerceptionEvent{ProjectPerceptionSource(source), soundPosition, 0.5, 1, 77, 1,
                                                                            1},
                                                     1},
                                                    PerceptionFilterDecision::Accept};
            const CommittedPerceptionDelivery independentSound{{recipient, hearing,
                                                                HearingPerceptionEvent{ProjectPerceptionSource(independentSource),
                                                                                       independentPosition, 0.5, 1, 77, 1, 1},
                                                                1},
                                                               PerceptionFilterDecision::Accept};
            auto superseded = sound;
            auto &older = std::get<HearingPerceptionEvent>(superseded.delivery.event);
            older.emittedTick = 0;
            older.lifetimeTicks = 2;
            std::vector batch{sound, independentSound, superseded};
            if (mixed) {
                const auto damagePosition = Math::WorldCoordinate64::FromMillimeters(200, 0, 0);
                const auto sourceRef = ProjectPerceptionSource(source);
                batch.push_back(
                    {{recipient, damage, DamagePerceptionEvent{sourceRef, damagePosition, 2}, 1}, PerceptionFilterDecision::Accept});
                batch.push_back(
                    {{recipient, contact, ProximityPerceptionEvent{sourceRef, soundPosition}, 1}, PerceptionFilterDecision::Accept});
                batch.push_back(
                    {{recipient, team,
                      TeamMessagePerceptionEvent{1, sourceRef, ProjectPerceptionSource(independentSource), independentPosition}, 1},
                     PerceptionFilterDecision::Accept});
                batch.push_back({{recipient, damage, DamagePerceptionEvent{sourceRef, {}, 0}, 1}, PerceptionFilterDecision::Accept});
                batch.push_back({{recipient, contact, ProximityPerceptionEvent{sourceRef, {}}, 1}, PerceptionFilterDecision::Reject});
                auto stale = sourceRef;
                ++stale.generation;
                batch.push_back({{recipient, contact, ProximityPerceptionEvent{stale, {}}, 1}, PerceptionFilterDecision::Accept});
                if (descriptorConflict)
                    batch.push_back({{recipient, contact, DamagePerceptionEvent{sourceRef, {}, 2}, 1}, PerceptionFilterDecision::Accept});
            }
            const auto quantum = Duration::FromNanoseconds(execution.memory.fixedStep.count());
            PerceptionSpatialBroadphase foreignSpatial;
            const auto inputs = spatial.Current()->Inputs();
            REQUIRE(foreignSpatial.Publish(view, 1, inputs.listeners, inputs.sources, inputs.filtering).HasValue());
            const auto impostor = Runtime::RuntimeScene::Create(definition, view.RuntimeId()).Value();
            const auto impostorView = impostor->View();
            REQUIRE(impostorView.Find(Runtime::SceneObjectId{1}) == listener);
            PerceptionSpatialBroadphase impostorSpatial;
            REQUIRE(impostorSpatial.Publish(impostorView, 1, inputs.listeners, inputs.sources, inputs.filtering).HasValue());
            ExpectError(PerceptionEventSource::Capture(impostorView, runtime, host, Network::NetworkModeWorldKind::AuthorityServer,
                                                       *registry, impostorSpatial, std::span{&sound, 1}),
                        AIErrors::PerceptionEventStale);
            const auto foreign = PerceptionEventSource::Capture(*scene, runtime, host, Network::NetworkModeWorldKind::AuthorityServer,
                                                                *registry, foreignSpatial, std::span{&sound, 1});
            REQUIRE(foreign.HasValue());
            ExpectError(runtime.PollPerceptionAtSensePoll(view, spatial, 1, quantum, foreign.Value().Feed()),
                        AIErrors::PerceptionEventStale);
            auto closed = PerceptionEventSource::Capture(*scene, runtime, host, Network::NetworkModeWorldKind::AuthorityServer, *registry,
                                                         spatial, std::span{&sound, 1});
            REQUIRE(closed.HasValue());
            auto closedWindow = std::move(closed).Value();
            const auto expiredFeed = closedWindow.Feed();
            closedWindow.Close();
            ExpectError(runtime.PollPerceptionAtSensePoll(view, spatial, 1, quantum, expiredFeed), AIErrors::PerceptionEventUnauthorized);
            using Window = Result<std::optional<PerceptionEventSource>>;
            std::size_t captures{};
            const Gameplay::PerceptionEventSourceFactory producer =
                [&](const Runtime::RuntimeSceneView &current, const AiSceneRuntime &owner, const PerceptionSpatialBroadphase &filter,
                    const std::uint64_t tick) -> Window {
                ++captures;
                CHECK(tick == sound.delivery.simulationTick);
                auto captured = PerceptionEventSource::Capture(current, owner, host, Network::NetworkModeWorldKind::AuthorityServer,
                                                               *registry, filter, batch);
                if (captured.HasError())
                    return Window::Failure(captured.ErrorValue());
                return Window::Success(std::move(captured).Value());
            };
            ExpectError(Gameplay::PollPerceptionWithGameplay(runtime, view, foreignSpatial, 1, quantum, producer),
                        AIErrors::PerceptionSpatialStale);
            ExpectError(Gameplay::PollPerceptionWithGameplay(runtime, view, spatial, 0, quantum, producer),
                        AIErrors::PerceptionMemoryInvalid);
            CHECK(captures == 0);
            if (descriptorConflict) {
                ExpectError(Gameplay::PollPerceptionWithGameplay(runtime, view, spatial, 1, quantum, producer),
                            AIErrors::PerceptionDependencyMissing);
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 2, quantum).HasValue());
                const auto afterTick = runtime.ReadPerceptionAtSafePoint(view, listener);
                REQUIRE(afterTick.HasValue());
                CHECK(afterTick.Value().count == 0);
                runtime.BeginShutdown();
                return;
            }
            REQUIRE(Gameplay::PollPerceptionWithGameplay(runtime, view, spatial, 1, quantum, producer).HasValue());
            REQUIRE(Gameplay::PollPerceptionWithGameplay(runtime, view, spatial, 1, quantum, producer).HasValue());
            CHECK(captures == 1);
            REQUIRE(runtime.PublishPerceptionBlackboardsAtBlackboardSync(view, spatial, 1).HasValue());
            const auto perceived = runtime.ReadPerceptionAtSafePoint(view, listener);
            REQUIRE(perceived.HasValue());
            REQUIRE(perceived.Value().count == (mixed ? 4 : 1));
            const auto observations = std::span{perceived.Value().entries}.first(perceived.Value().count);
            const auto findSense = [&](const SenseTypeId sense) {
                return std::ranges::find_if(observations, [sense](const auto &observation) {
                    return observation.key.sense == sense;
                });
            };
            const auto heard = findSense(SenseTypeIds::Hearing);
            REQUIRE(heard != observations.end());
            CHECK(heard->lastKnownPosition == independentPosition);
            if (mixed) {
                CHECK(findSense(SenseTypeIds::Damage) != observations.end());
                CHECK(findSense(SenseTypeIds::Touch) != observations.end());
                CHECK(findSense(SenseTypeIds::Team) != observations.end());
            }
            const auto inspection = runtime.CaptureAgentInspectionAtSafePoint(view, recipient, {});
            REQUIRE(inspection.HasValue());
            CHECK(inspection.Value().perceptionEventDrops == (mixed ? 3 : 0));
            CHECK(runtime.ReadPerceptionAtSafePoint(view, source).Value().count == 0);
            CHECK(runtime.ReadPerceptionAtSafePoint(view, independentSource).Value().count == 0);
            const auto projected = runtime.CapabilityAtSafePoint().ReadBlackboard(recipient, projection.positions);
            REQUIRE(projected.HasValue());
            REQUIRE(projected.Value());
            const auto &positionsValue = std::get<BlackboardCollectionValue>(*projected.Value());
            REQUIRE(positionsValue.count == 1);
            CHECK(std::get<Math::WorldCoordinate64>(positionsValue.elements[0]) == perceived.Value().entries[0].lastKnownPosition);
            if (!mixed) {
                const auto beforeCapture = runtime.CaptureDecisionSnapshotAtSafePoint(recipient);
                REQUIRE(beforeCapture.HasValue());
                const auto saved = CaptureThroughSave(runtimeOwner, view);
                REQUIRE(saved.HasValue());
                CHECK(saved.Value() == canonicalBefore.Value());
                const auto canonicalAfter = runtime.CaptureCanonicalState(view);
                REQUIRE(canonicalAfter.HasValue());
                const auto originalHash = HashAiReplayCanonicalState(canonicalBefore.Value(), 32 * 1024);
                const auto currentHash = HashAiReplayCanonicalState(canonicalAfter.Value(), 32 * 1024);
                REQUIRE(originalHash.HasValue());
                REQUIRE(currentHash.HasValue());
                CHECK(currentHash.Value() == originalHash.Value());
                const auto afterCapture = runtime.CaptureDecisionSnapshotAtSafePoint(recipient);
                REQUIRE(afterCapture.HasValue());
                CHECK(afterCapture.Value().CapturedRevision() == beforeCapture.Value().CapturedRevision());
                CHECK(afterCapture.Value().Read(projection.positions).Value() == projected.Value());

                const auto admittedLease = spatial.Current()->ReadAuthorization();
                write({projection.positions, *projected.Value(), std::make_shared<BlackboardValueAuthorization>()});
                ExpectError(CaptureThroughSave(runtimeOwner, view), AIErrors::BlackboardInstanceStale);
                write({projection.positions, *projected.Value(), admittedLease});
                write({durableKey, durableValue, admittedLease});
                ExpectError(CaptureThroughSave(runtimeOwner, view), AIErrors::BlackboardInstanceStale);
                write({durableKey, durableValue});

                REQUIRE(spatial.Publish(view, 2, inputs.listeners, inputs.sources, inputs.filtering).HasValue());
                ExpectError(capability.ReadBlackboard(recipient, projection.positions), AIErrors::BlackboardInstanceStale);
                const auto savedAfterRevocation = CaptureThroughSave(runtimeOwner, view);
                REQUIRE(savedAfterRevocation.HasValue());
                CHECK(savedAfterRevocation.Value() == canonicalBefore.Value());
            }
            const auto previous = spatial.Current();
            const auto prior = previous->Inputs();
            for (const bool hideEmitter : {false, true}) {
                const auto hidden = hideEmitter ? source : independentSource;
                std::vector revised(prior.sources.begin(), prior.sources.end());
                auto withdrawn = std::ranges::find(revised, hidden, &PerceptionSpatialSource::entity);
                REQUIRE(withdrawn != revised.end());
                withdrawn->visibility = PerceptionGameplayVisibility::Hidden;
                REQUIRE(spatial.Publish(view, spatial.Current()->Revision() + 1, prior.listeners, revised, prior.filtering).HasValue());

                const auto visible = runtime.ReadPerceptionAtSafePoint(view, listener);
                REQUIRE(visible.HasValue());
                CHECK(visible.Value().count == (hideEmitter ? 1 : (mixed ? 2 : 0)));
                const auto hiddenRef = ProjectPerceptionSource(hidden);
                CHECK(std::ranges::none_of(visible.Value().entries, [&](const PerceivedStimulus &record) {
                    return record.key.source == hiddenRef || record.provenance == hiddenRef;
                }));
            }
            REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 2, quantum).HasValue());
            const auto afterTick = runtime.CaptureAgentInspectionAtSafePoint(view, recipient, {});
            REQUIRE(afterTick.HasValue());
            CHECK(afterTick.Value().perceptionEventDrops == 0);
            runtime.BeginShutdown();
        }

        TEST_CASE("Gameplay sensing windows expire after structural publication", "[unit][ai][perception][events][hearing]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            const auto sound = fixture.Sound();
            const auto fromView =
                PerceptionEventSource::Capture(fixture.scene->View(), fixture.ai, fixture.host, Network::NetworkModeWorldKind::Standalone,
                                               fixture.registry, fixture.filtering, std::span{&sound, 1});
            REQUIRE(fromView.HasValue());
            auto fromOwner = fixture.Capture(std::span{&sound, 1});
            Runtime::SceneCommandBuffer addUnrelatedEntity;
            (void)addUnrelatedEntity.Create({});
            REQUIRE(fixture.scene->Commit(addUnrelatedEntity).HasValue());
            ExpectError(fromView.Value().Deliver(0, memory), AIErrors::PerceptionEventStale);
            ExpectError(fromOwner.Deliver(0, memory), AIErrors::PerceptionEventStale);
            CHECK(memory.StoredCount() == 0);

            REQUIRE(fixture.filtering.Publish(fixture.scene->View(), 2, fixture.listeners, fixture.sources).HasValue());
            const auto current = fixture.Capture(std::span{&sound, 1});
            REQUIRE(current.Deliver(0, memory).HasValue());
            CHECK(memory.StoredCount() == 1);
        }

        TEST_CASE("Interleaved hearing bursts keep separate winners by recipient, source and tick", "[unit][ai][perception][hearing]") {
            Fixture fixture;
            auto first = fixture.Memory(fixture.recipient);
            auto second = fixture.Memory(fixture.other);
            std::array<CommittedPerceptionDelivery, PerceptionEventSource::MaximumDeliveries> records;
            records.fill(fixture.Sound());
            for (std::size_t index = 0; index < records.size(); ++index) {
                auto &delivery = records[index].delivery;
                auto &sound = std::get<HearingPerceptionEvent>(delivery.event);
                sound.location = Math::WorldCoordinate64::FromMillimeters(index, 0, 0);
                switch (index % 4) {
                    case 1:
                        delivery.recipient = fixture.other;
                        break;
                    case 2:
                        sound.source = fixture.Source(3);
                        break;
                    case 3:
                        delivery.simulationTick = 5;
                        sound.emittedTick = 5;
                        break;
                }
            }
            const auto source = fixture.Capture(records);
            const auto liveness = PerceptionSceneLiveness(*fixture.scene);
            const auto winner = [&](const std::size_t group) {
                return std::get<HearingPerceptionEvent>(records[records.size() - 4 + group].delivery.event).location;
            };
            REQUIRE(source.Deliver(1, second).HasValue());
            REQUIRE(source.Deliver(2, first).HasValue());
            REQUIRE(source.Deliver(0, first).HasValue());
            const auto observed = first.Snapshot(4, liveness).Value();
            REQUIRE(observed.count == 2);
            CHECK(observed.entries[0].lastKnownPosition == winner(2));
            CHECK(observed.entries[1].lastKnownPosition == winner(0));
            CHECK(second.Snapshot(4, liveness).Value().entries[0].lastKnownPosition == winner(1));
            REQUIRE(source.Deliver(3, first).HasValue());
            CHECK(first.Snapshot(5, liveness).Value().entries[1].lastKnownPosition == winner(3));
        }

        TEST_CASE("Hearing checks the inclusive radius before coalescing diagonal sounds", "[unit][ai][perception][hearing]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            std::array records{fixture.Sound(), fixture.Sound()};
            auto &audible = std::get<HearingPerceptionEvent>(records[0].delivery.event);
            auto &outside = std::get<HearingPerceptionEvent>(records[1].delivery.event);
            // Both offsets are exactly 5000 mm long. Only the first radius reaches the listener.
            audible.location = Math::WorldCoordinate64::FromMillimeters(760, 2400, 4320);
            audible.radiusMeters = 5;
            outside.location = Math::WorldCoordinate64::FromMillimeters(1120, 3000, 3840);
            outside.radiusMeters = std::nextafter(5.0, 0.0);
            outside.emittedTick = 4;
            const auto source = fixture.Capture(records);
            ExpectError(source.Deliver(1, memory), AIErrors::PerceptionEventFiltered);
            CHECK(memory.StoredCount() == 0);
            REQUIRE(source.Deliver(0, memory).HasValue());
            const auto snapshot = memory.Snapshot(4, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().count == 1);
            CHECK(snapshot.Value().entries[0].lastKnownPosition == audible.location);
        }

        TEST_CASE("Hearing coalesces by emission tick before producer order and only among admitted sounds",
                  "[unit][ai][perception][events][hearing]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            std::array records{fixture.Sound(), fixture.Sound(), fixture.Sound()};
            auto &newest = std::get<HearingPerceptionEvent>(records[0].delivery.event);
            newest.emittedTick = 2;
            newest.lifetimeTicks = 3;
            newest.location = Math::WorldCoordinate64::FromMillimeters(700, 0, 0);
            auto &older = std::get<HearingPerceptionEvent>(records[1].delivery.event);
            older.emittedTick = 1;
            older.lifetimeTicks = 4;
            auto &unavailable = std::get<HearingPerceptionEvent>(records[2].delivery.event);
            SECTION("producer rejects the newest candidate") {
                records[2].filter = PerceptionFilterDecision::Reject;
            }
            SECTION("newest candidate is expired") {
                unavailable.lifetimeTicks = 1;
            }
            SECTION("newest candidate is outside the listener radius") {
                unavailable.radiusMeters = 0.1;
            }
            SECTION("newest candidate has malformed metadata") {
                unavailable.intensity = std::numeric_limits<double>::quiet_NaN();
            }
            const auto source = fixture.Capture(records);
            REQUIRE(source.Deliver(0, memory).HasValue());
            REQUIRE(source.Deliver(1, memory).HasValue());
            const auto snapshot = memory.Snapshot(4, PerceptionSceneLiveness(*fixture.scene));
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().count == 1);
            CHECK(snapshot.Value().entries[0].lastKnownPosition == newest.location);
        }

        TEST_CASE("Hearing decays after its delivery tick and refreshes only on a new sound", "[unit][ai][perception][hearing]") {
            Fixture fixture;
            auto admitted =
                AIPerceptionMemory::Create(99, fixture.recipient,
                                           {.fixedStep = std::chrono::seconds{1}, .decayPerSecond = 0.25, .forgetThreshold = 0.25});
            REQUIRE(admitted.HasValue());
            auto memory = std::move(admitted).Value();
            const auto liveness = PerceptionSceneLiveness(*fixture.scene);
            std::array records{fixture.Sound(), fixture.Sound()};
            records[1].delivery.simulationTick = 6;
            auto &later = std::get<HearingPerceptionEvent>(records[1].delivery.event);
            later.emittedTick = 6;
            later.location = Math::WorldCoordinate64::FromMillimeters(500, 0, 0);
            const auto source = fixture.Capture(records);

            REQUIRE(source.Deliver(0, memory).HasValue());
            const auto heard = memory.Snapshot(4, liveness);
            REQUIRE(heard.HasValue());
            REQUIRE(heard.Value().count == 1);
            CHECK(heard.Value().entries[0].isCurrentlySensed);

            const auto silent = memory.Snapshot(5, liveness);
            REQUIRE(silent.HasValue());
            REQUIRE(silent.Value().count == 1);
            const auto &last = silent.Value().entries[0];
            CHECK_FALSE(last.isCurrentlySensed);
            CHECK(last.confidence == 0.75);
            CHECK(last.lastKnownPosition == heard.Value().entries[0].lastKnownPosition);

            REQUIRE(source.Deliver(1, memory).HasValue());
            const auto refreshed = memory.Snapshot(6, liveness);
            REQUIRE(refreshed.HasValue());
            REQUIRE(refreshed.Value().count == 1);
            const auto &current = refreshed.Value().entries[0];
            CHECK(current.isCurrentlySensed);
            CHECK(current.firstSensedTick == 4);
            CHECK(current.confidence == 1.0);
            CHECK(current.lastKnownPosition == later.location);
            const auto forgotten = memory.Snapshot(9, liveness);
            REQUIRE(forgotten.HasValue());
            CHECK(forgotten.Value().count == 0);
        }

        TEST_CASE("A full Gameplay sensing window bounds noise and ages mixed stimuli deterministically",
                  "[unit][ai][perception][events][qualification]") {
            Fixture fixture;
            auto admitted = AIPerceptionMemory::Create(99, fixture.recipient,
                                                       {.listenerMaximumEntries = 1,
                                                        .profileMaximumEntries = 4,
                                                        .fixedStep = std::chrono::seconds{1},
                                                        .memoryDurationSeconds = 2});
            REQUIRE(admitted.HasValue());
            auto memory = std::move(admitted).Value();
            std::array<CommittedPerceptionDelivery, PerceptionEventSource::MaximumDeliveries + 1> records;
            records.fill(fixture.Sound());
            records[0] = {{fixture.recipient, MakeIdentity<PerceptionListenerTypeId>(10),
                           DamagePerceptionEvent{fixture.Source(2), Math::WorldCoordinate64::FromMillimeters(7, 0, 0), 2}, 4},
                          PerceptionFilterDecision::Accept};
            records[1] = {{fixture.recipient, MakeIdentity<PerceptionListenerTypeId>(11),
                           ProximityPerceptionEvent{fixture.Source(3), Math::WorldCoordinate64::FromMillimeters(9, 0, 0)}, 4},
                          PerceptionFilterDecision::Accept};
            records[2] = fixture.Team();
            records[2].delivery.simulationTick = 4;

            const auto capture = [&](std::span<const CommittedPerceptionDelivery> batch) {
                return PerceptionEventSource::Capture(*fixture.scene, fixture.ai, fixture.host, Network::NetworkModeWorldKind::Standalone,
                                                      fixture.registry, fixture.filtering, batch);
            };
            ExpectError(capture(records), AIErrors::PerceptionEventInvalid);
            const auto bounded = std::span{records}.first(PerceptionEventSource::MaximumDeliveries);
            const auto finalSound = Math::WorldCoordinate64::FromMillimeters(700, 0, 0);
            std::get<HearingPerceptionEvent>(bounded.back().delivery.event).location = finalSound;
            auto captured = capture(bounded);
            REQUIRE(captured.HasValue());
            auto window = std::move(captured).Value();
            for (std::size_t index = 0; index < bounded.size(); ++index) {
                REQUIRE(window.Deliver(index, memory).HasValue());
                CHECK(memory.StoredCount() <= memory.Capacity());
            }
            ExpectError(window.Deliver(bounded.size(), memory), AIErrors::PerceptionEventInvalid);
            const auto liveness = PerceptionSceneLiveness(*fixture.scene);
            const auto observed = memory.Snapshot(4, liveness);
            REQUIRE(observed.HasValue());
            REQUIRE(observed.Value().count == 4);
            const auto &entries = observed.Value().entries;
            CHECK(entries[0].key.sense == SenseTypeIds::Damage);
            CHECK(entries[1].key.sense == SenseTypeIds::Touch);
            CHECK(entries[2].key.sense == SenseTypeIds::Team);
            CHECK(entries[3].key.sense == SenseTypeIds::Hearing);
            CHECK(entries[3].lastKnownPosition == finalSound);

            auto explicitlyRetired = memory;
            REQUIRE(explicitlyRetired.ForgetSource(fixture.Source(3)).HasValue());
            const auto afterRetirement = explicitlyRetired.Snapshot(4, liveness);
            REQUIRE(afterRetirement.HasValue());
            CHECK(afterRetirement.Value().count == 2);

            Runtime::SceneCommandBuffer unload;
            unload.Destroy(fixture.Entity(3));
            REQUIRE(fixture.scene->Commit(unload).HasValue());
            ExpectError(window.Deliver(2, memory), AIErrors::PerceptionEventStale);
            const auto surviving = memory.Snapshot(5, liveness);
            REQUIRE(surviving.HasValue());
            REQUIRE(surviving.Value().count == 2);
            CHECK(surviving.Value().entries[0].key.sense == SenseTypeIds::Damage);
            CHECK(surviving.Value().entries[1].key.sense == SenseTypeIds::Hearing);
            const auto expired = memory.Snapshot(6, liveness);
            REQUIRE(expired.HasValue());
            CHECK(expired.Value().count == 0);
            window.Close();
            fixture.ai.BeginShutdown();
            ExpectError(window.Deliver(0, memory), AIErrors::PerceptionEventUnauthorized);
        }

        TEST_CASE("sound delivery rejects expired, inaudible and unauthorized events", "[unit][ai][perception][events][hearing]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            auto record = fixture.Sound();
            auto &sound = std::get<HearingPerceptionEvent>(record.delivery.event);
            const auto deliver = [&] {
                return fixture.Capture(std::span{&record, 1}).Deliver(0, memory);
            };
            SECTION("expired") {
                record.delivery.simulationTick = 5;
                ExpectError(deliver(), AIErrors::PerceptionEventStale);
            }
            SECTION("future") {
                record.delivery.simulationTick = 2;
                ExpectError(deliver(), AIErrors::PerceptionEventInvalid);
            }
            SECTION("outside radius") {
                sound.radiusMeters = 0.999;
                ExpectError(deliver(), AIErrors::PerceptionEventFiltered);
            }
            SECTION("producer denied") {
                record.filter = PerceptionFilterDecision::Reject;
                ExpectError(deliver(), AIErrors::PerceptionEventFiltered);
            }
            SECTION("source hidden") {
                fixture.sources[1].visibility = PerceptionGameplayVisibility::Hidden;
                REQUIRE(fixture.filtering.Publish(fixture.scene->View(), 2, fixture.listeners, fixture.sources).HasValue());
                ExpectError(deliver(), AIErrors::PerceptionEventFiltered);
            }
            CHECK(memory.StoredCount() == 0);
        }

        TEST_CASE("sound delivery rejects malformed acoustic metadata", "[unit][ai][perception][events][hearing]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            auto record = fixture.Sound();
            auto &sound = std::get<HearingPerceptionEvent>(record.delivery.event);
            SECTION("non-finite intensity") {
                sound.intensity = std::numeric_limits<double>::infinity();
            }
            SECTION("NaN intensity") {
                sound.intensity = std::numeric_limits<double>::quiet_NaN();
            }
            SECTION("non-positive intensity") {
                sound.intensity = 0;
            }
            SECTION("excessive intensity") {
                sound.intensity = 1.01;
            }
            SECTION("non-finite radius") {
                sound.radiusMeters = std::numeric_limits<double>::quiet_NaN();
            }
            SECTION("non-positive radius") {
                sound.radiusMeters = 0;
            }
            SECTION("empty lifetime") {
                sound.lifetimeTicks = 0;
            }
            ExpectError(fixture.Capture(std::span{&record, 1}).Deliver(0, memory), AIErrors::PerceptionEventInvalid);
            CHECK(memory.StoredCount() == 0);
        }

        TEST_CASE("committed damage and contact enter only the declared recipient memory", "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            auto otherMemory = fixture.Memory(fixture.other);
            std::array records{CommittedPerceptionDelivery{{fixture.recipient, MakeIdentity<PerceptionListenerTypeId>(10),
                                                            DamagePerceptionEvent{fixture.Source(2),
                                                                                  Math::WorldCoordinate64::FromMillimeters(7, 0, 0), 2},
                                                            1},
                                                           PerceptionFilterDecision::Accept},
                               CommittedPerceptionDelivery{{fixture.recipient, MakeIdentity<PerceptionListenerTypeId>(11),
                                                            ProximityPerceptionEvent{fixture.Source(3),
                                                                                     Math::WorldCoordinate64::FromMillimeters(9, 0, 0)},
                                                            1},
                                                           PerceptionFilterDecision::Accept}};
            auto source = fixture.Capture(records);
            REQUIRE(source.Deliver(0, memory).HasValue());
            REQUIRE(source.Deliver(1, memory).HasValue());
            CHECK(memory.StoredCount() == 2);
            CHECK(otherMemory.StoredCount() == 0);
            ExpectError(source.Deliver(0, otherMemory), AIErrors::PerceptionEventInvalid);
            CHECK(memory.SceneIncarnation() == 99);
            CHECK(memory.Agent().incarnation.Value() == 77);
            const auto snapshot = memory.Snapshot(1, PerceptionSceneLiveness(*fixture.scene)).Value();
            CHECK(snapshot.entries[0].lastKnownPosition.Millimeters()[0] == 7);
            CHECK(snapshot.entries[1].key.sense == SenseTypeIds::Touch);
            records[0].delivery.listener = MakeIdentity<PerceptionListenerTypeId>(11);
            auto wrongListener = fixture.Capture(records);
            ExpectError(wrongListener.Deliver(0, memory), AIErrors::PerceptionDependencyMissing);
        }

        TEST_CASE("Gameplay cannot publish perception events before the first sensing tick", "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            auto record = fixture.Team();
            SECTION("team message") {}
            SECTION("damage") {
                record.delivery.listener = MakeIdentity<PerceptionListenerTypeId>(10);
                record.delivery.event = DamagePerceptionEvent{fixture.Source(2), {}, 1};
            }
            SECTION("proximity contact") {
                record.delivery.listener = MakeIdentity<PerceptionListenerTypeId>(11);
                record.delivery.event = ProximityPerceptionEvent{fixture.Source(3), {}};
            }
            record.delivery.simulationTick = 0;
            auto beforeSensing = fixture.Capture(std::span{&record, 1});
            ExpectError(beforeSensing.Deliver(0, memory), AIErrors::PerceptionEventInvalid);
            CHECK(memory.StoredCount() == 0);

            record.delivery.simulationTick = 1;
            auto current = fixture.Capture(std::span{&record, 1});
            REQUIRE(current.Deliver(0, memory).HasValue());
            CHECK(memory.StoredCount() == 1);
        }

        TEST_CASE("team memory accepts only captured Gameplay deliveries and cannot forward itself", "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            auto teammateMemory = fixture.Memory(fixture.other);
            auto record = fixture.Team();
            auto source = fixture.Capture(std::span{&record, 1});
            record.delivery.recipient = fixture.other;
            std::get<TeamMessagePerceptionEvent>(record.delivery.event).lastKnownPosition = {};
            REQUIRE(source.Deliver(0, memory).HasValue());
            CHECK(teammateMemory.StoredCount() == 0);
            const auto snapshot = memory.Snapshot(1, PerceptionSceneLiveness(*fixture.scene)).Value();
            REQUIRE(snapshot.count == 1);
            const auto &perceived = snapshot.entries[0];
            CHECK(perceived.provenance == fixture.Source(3));
            CHECK(perceived.lastKnownPosition.Millimeters()[0] == 5);
            PerceptionObservation forwarded{.key = perceived.key,
                                            .position = perceived.lastKnownPosition,
                                            .provenance = perceived.provenance};
            ExpectError(teammateMemory.Observe(forwarded, 1), AIErrors::PerceptionEventUnauthorized);
            forwarded.key.sense = SenseTypeIds::Sight;
            ExpectError(teammateMemory.Observe(forwarded, 1), AIErrors::PerceptionEventUnauthorized);
            forwarded.key = perceived.key;
            forwarded.key.stimulus = StimulusTypeIds::Damage;
            ExpectError(teammateMemory.Observe(forwarded, 1), AIErrors::PerceptionEventUnauthorized);
            ExpectError(source.Deliver(0, teammateMemory), AIErrors::PerceptionEventInvalid);
            source.Close();
            ExpectError(source.Deliver(0, memory), AIErrors::PerceptionEventUnauthorized);
        }

        TEST_CASE("host roles and their revocation control team knowledge admission", "[unit][ai][perception][events]") {
            Fixture client(Network::NetworkProjectRole::Client);
            const auto record = client.Team();
            ExpectError(PerceptionEventSource::Capture(*client.scene, client.ai, client.host, Network::NetworkModeWorldKind::Client,
                                                       client.registry, client.filtering, std::span{&record, 1}),
                        AIErrors::PerceptionEventUnauthorized);
            ExpectError(PerceptionEventSource::Capture(*client.scene, client.ai, client.host,
                                                       Network::NetworkModeWorldKind::AuthorityServer, client.registry, client.filtering,
                                                       std::span{&record, 1}),
                        AIErrors::PerceptionEventUnauthorized);
            Fixture server(Network::NetworkProjectRole::DedicatedServer);
            auto memory = server.Memory(server.recipient);
            const auto delivered = server.Team();
            auto captured =
                PerceptionEventSource::Capture(*server.scene, server.ai, server.host, Network::NetworkModeWorldKind::AuthorityServer,
                                               server.registry, server.filtering, std::span{&delivered, 1});
            REQUIRE(captured.HasValue());
            REQUIRE(captured.Value().Deliver(0, memory).HasValue());
            server.host.Shutdown();
            ExpectError(captured.Value().Deliver(0, memory), AIErrors::PerceptionEventUnauthorized);
            CHECK(memory.StoredCount() == 1);
        }

        TEST_CASE("Gameplay delivery cannot bypass captured visibility or retain a revoked policy window",
                  "[unit][ai][perception][events][filter]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            const auto record = fixture.Team();
            auto old = fixture.Capture(std::span{&record, 1});
            SECTION("subject hidden") {
                fixture.sources[1].visibility = PerceptionGameplayVisibility::Hidden;
            }
            SECTION("sender hidden") {
                fixture.sources[2].visibility = PerceptionGameplayVisibility::Hidden;
            }
            SECTION("listener mask") {
                fixture.listeners[0].filtering.mask = 2;
            }
            SECTION("source mask") {
                fixture.sources[1].listenerMask = 2;
            }
            SECTION("affiliation denied") {
                fixture.listeners[0].admission.affiliations = 1;
            }
            REQUIRE(fixture.filtering.Publish(fixture.scene->View(), 2, fixture.listeners, fixture.sources).HasValue());
            ExpectError(old.Deliver(0, memory), AIErrors::PerceptionEventStale);
            auto current = fixture.Capture(std::span{&record, 1});
            ExpectError(current.Deliver(0, memory), AIErrors::PerceptionEventFiltered);
            CHECK(memory.StoredCount() == 0);
        }

        TEST_CASE("current filters, payloads and agent grants gate publication", "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            auto record = fixture.Team();
            record.filter = PerceptionFilterDecision::Reject;
            auto filtered = fixture.Capture(std::span{&record, 1});
            ExpectError(filtered.Deliver(0, memory), AIErrors::PerceptionEventFiltered);
            record.filter = PerceptionFilterDecision::Accept;
            std::get<TeamMessagePerceptionEvent>(record.delivery.event).deliveryId = 0;
            auto malformed = fixture.Capture(std::span{&record, 1});
            ExpectError(malformed.Deliver(0, memory), AIErrors::PerceptionEventInvalid);
            record = fixture.Team();
            auto revoked = fixture.Capture(std::span{&record, 1});
            REQUIRE(fixture.ai.DisableAtSafePoint(fixture.recipient).HasValue());
            ExpectError(revoked.Deliver(0, memory), AIErrors::PerceptionEventUnauthorized);
            CHECK(memory.StoredCount() == 0);
        }

        TEST_CASE("malformed damage, foreign provenance and stale recipient generations fail without publication",
                  "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            CommittedPerceptionDelivery record{{fixture.recipient, MakeIdentity<PerceptionListenerTypeId>(10),
                                                DamagePerceptionEvent{fixture.Source(2), {}, 0}, 1},
                                               PerceptionFilterDecision::Accept};
            for (const double amount :
                 std::array{0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
                std::get<DamagePerceptionEvent>(record.delivery.event).amount = amount;
                auto source = fixture.Capture(std::span{&record, 1});
                ExpectError(source.Deliver(0, memory), AIErrors::PerceptionEventInvalid);
            }
            record = fixture.Team();
            std::get<TeamMessagePerceptionEvent>(record.delivery.event).subject.sceneIncarnation = 77;
            auto foreign = fixture.Capture(std::span{&record, 1});
            ExpectError(foreign.Deliver(0, memory), AIErrors::PerceptionEventInvalid);
            record = fixture.Team();
            ++record.delivery.recipient.slot.generation;
            auto replacementMemory = fixture.Memory(record.delivery.recipient);
            auto stale = fixture.Capture(std::span{&record, 1});
            ExpectError(stale.Deliver(0, replacementMemory), AIErrors::PerceptionEventStale);
            CHECK(memory.StoredCount() == 0);
            CHECK(replacementMemory.StoredCount() == 0);
        }

        TEST_CASE("bounded sensing windows reject invalid indices and expired AI publications", "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            const auto record = fixture.Team();
            auto source = fixture.Capture(std::span{&record, 1});
            ExpectError(source.Deliver(1, memory), AIErrors::PerceptionEventInvalid);
            const std::vector oversized(PerceptionEventSource::MaximumDeliveries + 1, record);
            ExpectError(PerceptionEventSource::Capture(*fixture.scene, fixture.ai, fixture.host, Network::NetworkModeWorldKind::Standalone,
                                                       fixture.registry, fixture.filtering, oversized),
                        AIErrors::PerceptionEventInvalid);
            fixture.ai.BeginShutdown();
            ExpectError(source.Deliver(0, memory), AIErrors::PerceptionEventStale);
            CHECK(memory.StoredCount() == 0);
        }

        TEST_CASE("team sources and senders remain generation safe across destruction and slot reuse", "[unit][ai][perception][events]") {
            Fixture fixture;
            auto memory = fixture.Memory(fixture.recipient);
            const auto record = fixture.Team();
            auto source = fixture.Capture(std::span{&record, 1});
            REQUIRE(source.Deliver(0, memory).HasValue());
            const auto remembered = memory.Snapshot(1, PerceptionSceneLiveness(*fixture.scene)).Value().entries[0];
            Runtime::SceneCommandBuffer destroy;
            destroy.Destroy(fixture.Entity(3));
            REQUIRE(fixture.scene->Commit(destroy).HasValue());
            ExpectError(source.Deliver(0, memory), AIErrors::PerceptionEventStale);
            CHECK(remembered.provenance.generation == 1);
            Runtime::SceneCommandBuffer recycle;
            (void)recycle.Create({});
            const auto replaced = fixture.scene->Commit(recycle).Value().created[0].entity;
            CHECK(ProjectPerceptionSource(replaced).slot == remembered.provenance.slot);
            CHECK(ProjectPerceptionSource(replaced).generation != remembered.provenance.generation);
            ExpectError(source.Deliver(0, memory), AIErrors::PerceptionEventStale);
            Runtime::SceneCommandBuffer removeSubject;
            removeSubject.Destroy(fixture.Entity(2));
            REQUIRE(fixture.scene->Commit(removeSubject).HasValue());
            CHECK(memory.Snapshot(1, PerceptionSceneLiveness(*fixture.scene)).Value().count == 0);
            CHECK(remembered.key.source.generation == 1);
        }
    }  // namespace
}  // namespace Horo::AI
