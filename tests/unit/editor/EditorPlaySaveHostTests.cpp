#include "../runtime/ai/AiSceneTestSupport.h"
#include "EditorPlaySaveAi.h"
#include "EditorPlaySaveHost.h"
#include "Horo/AI/PerceptionSenseProvider.h"
#include "Horo/AI/PerceptionSpatialBroadphase.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Platform/SecureRandom.h"
#include "Horo/Runtime/Save/SaveDiagnostics.h"
#include "SaveFilesystemTestSupport.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;
    using namespace Horo::Application::Internal;
    using namespace Horo::Runtime::SaveFilesystemTest;

    /** @brief Preserves original production diagnostics when actual Scene/storage/session setup fails. */
    template <class T> T Value(Result<T> value) {
        INFO((value.HasError() ? value.ErrorValue().message : "Accepted actual operation."));
        REQUIRE(value.HasValue());
        return std::move(value).Value();
    }

    /** @brief Builds real camera state, not a synthetic archive or a fixture-only production serializer. */
    RuntimeSceneDefinition Definition(const AI::TestSupport::ActivationFixture *ai = nullptr, const bool perception = false) {
        SceneDefinitionBuilder builder({41}, {3});
        RuntimeEntityDefinition camera{.object = {1}};
        camera.components.camera = CameraComponent{};
        if (ai) {
            camera.components.aiAgent = ai->agent.agent;
            camera.components.aiController = ai->agent.controller;
        }
        builder.Add(std::move(camera));
        if (ai) {
            RuntimeEntityDefinition target{.object = {2}};
            if (perception) {
                target.localTransform.translation.x = 1.25F;
                target.components.aiAgent = AI::AiAgentComponent{.agent = AI::TestSupport::MakeIdentity<AI::AgentId>(2)};
                target.components.aiController = ai->agent.controller;
            }
            builder.Add(std::move(target));
        }
        return Value(std::move(builder).Build());
    }

    /** @brief Stores the current runtime projection for one Scene entity. */
    AI::BlackboardStoredEntityReference BlackboardEntity(EntityRef entity) {
        return {entity.runtime.value, entity.entity.index, entity.entity.generation};
    }

    /** @brief Builds an ordinary homogeneous, bounded entity collection. */
    AI::BlackboardCollectionValue BlackboardEntities(EntityRef entity) {
        AI::BlackboardCollectionValue collection{.elementKind = AI::BlackboardValueKind::EntityReference, .count = 1};
        collection.elements[0] = BlackboardEntity(entity);
        return collection;
    }

    /** @brief Supplies actual isolated Test root capability; production host selection is tested separately. */
    PlaySaveStorageConfig Storage(const std::filesystem::path &path) {
        const NullProcessService environment;
        const auto product = Value(ProductStorageId::Parse("25302693-3fac-4b5c-b421-8be71f1f5738"));
        return {Value(ResolveProductSaveRoot({product, SaveRootPlatform::Test, path}, environment)),
                {product, Value(EnvironmentStorageId::Parse("693beca1-fb45-4a42-a9e0-c74692cce349")),
                 UserProfileOwner{Value(LocalUserStorageId::Parse("12c47eec-ce81-4525-a484-392302a7e905")),
                                  Value(GameProfileId::Parse("da3a7593-99f8-420c-9280-d285a907a19d"))}},
                Value(SaveProjectId::Parse("164d8cc0-5ef5-4b30-be21-8b435790e393")),
                Value(SaveWorldId::Parse("28b26764-6874-4479-b1a0-07184276013a")),
                Value(SaveBaseSceneId::Parse("9baa4860-f12a-478a-897f-56202aa4f88d")),
                Platform::CreateNativeSecureRandomSource(),
                "test-actual-runtime",
                "test-actual-runtime"};
    }

    /** @brief Captures the actual initial Scene using the production core adapter and canonical snapshot builder. */
    RuntimeSaveSnapshot CaptureForPolicy(RuntimeSceneService &scenes, const PlaySaveStorageSchema &schema,
                                         const AI::AiSaveCaptureParticipant *ai = nullptr) {
        CanonicalStateParticipantRegistry registry;
        auto adapter = std::make_shared<PlaySaveSceneCapture>(scenes, schema.baseline, schema.identities,
                                                              std::weak_ptr<const std::vector<Editor::PlaySaveGameplayBinding>>{}, nullptr,
                                                              nullptr, ai != nullptr);
        REQUIRE(registry.Register(PlaySaveSceneDescriptor(), std::move(adapter)).HasValue());
        if (ai)
            REQUIRE(registry.Register(ai->descriptor, ai->adapter).HasValue());
        const auto participants = Value(registry.Snapshot());
        const auto scene = *scenes.ActiveScene();
        auto builder = Value(RuntimeSaveCaptureBuilder::Create({Test::Id<CapturedStateId>(51),
                                                                {1},
                                                                scene.RuntimeId().value,
                                                                scene.StructuralRevision(),
                                                                participants.Generation()},
                                                               participants));
        REQUIRE(builder.CaptureParticipants().HasValue());
        return Value(builder.Seal());
    }

    /** @brief Supplies valid fixture publication metadata while preserving the real isolated product/scope identities. */
    SaveArchiveHeader PolicyHeader(const PlaySaveStorageConfig &config, WallClock &clock) {
        const auto &owner = std::get<UserProfileOwner>(config.sandbox.owner);
        const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(clock.UtcNow().time_since_epoch()).count();
        REQUIRE(now > 0);
        return {.slot = Test::Id<SaveGameSlotId>(52),
                .slotGeneration = Test::Id<SlotGenerationId>(53),
                .productCompatibility = Value(ProductSaveCompatibilityVersion::Create(1)),
                .product = config.sandbox.product,
                .environment = config.sandbox.environment,
                .user = owner.user,
                .profile = owner.profile,
                .project = config.project,
                .world = config.world,
                .baseScene = config.baseScene,
                .capturedAtUnixMilliseconds = static_cast<std::uint64_t>(now),
                .engineVersion = config.engineVersion,
                .projectBuildId = config.projectBuildId};
    }

    class SupplementalCapture final : public ICanonicalStateAdapter {
    public:
        explicit SupplementalCapture(SaveRecordId record) noexcept : record_(record) {}

        Result<CanonicalCaptureDisposition> Capture(const CanonicalCaptureContext &, ICanonicalCaptureSink &sink) const override {
            constexpr std::array data{std::byte{0x47}};
            const auto written = sink.WriteCopied(record_, data);
            return written.HasError() ? Result<CanonicalCaptureDisposition>::Failure(written.ErrorValue())
                                      : Result<CanonicalCaptureDisposition>::Success(CanonicalCaptureDisposition::Captured);
        }

    private:
        SaveRecordId record_;
    };

    class SupplementalRestore final : public IStagedRestoreParticipant,
                                      public ICanonicalRestorePreparedState,
                                      public IStagedRestoreFinalPublicationCheck {
    public:
        SupplementalRestore(const CanonicalStateParticipantDescriptor &descriptor, bool &live, bool reject, std::size_t *vetoes = nullptr)
            : requirement_{descriptor.participant, descriptor.schemaVersion, descriptor.scope}, live_(live), reject_(reject),
              vetoes_(vetoes) {}

        const StagedRestoreParticipantRequirement &Requirement() const noexcept override {
            return requirement_;
        }

        Result<void> Decode(const StagedRestoreContext &) override {
            return Result<void>::Success();
        }

        Result<void> Validate(const StagedRestoreContext &) override {
            return Result<void>::Success();
        }

        Result<void> Instantiate(const StagedRestoreContext &) override {
            return Result<void>::Success();
        }

        const ICanonicalRestorePreparedState *PreparedState() const noexcept override {
            return this;
        }

        Result<void> ApplyState(const ICanonicalRestoreDependencyLookup &) override {
            return Result<void>::Success();
        }

        Result<void> FixupReferences(const ICanonicalRestoreDependencyLookup &) override {
            return Result<void>::Success();
        }

        Result<void> ValidateAndArm() override {
            if (reject_) {
                if (vetoes_)
                    ++*vetoes_;
                return Result<void>::Failure(MakeError(SaveErrors::RestoreActivationStale));
            }
            armed_ = true;
            return Result<void>::Success();
        }

        void PublishPrepared() noexcept override {
            live_ = armed_;
        }

        void RollbackPrepared() noexcept override {
            armed_ = false;
        }

    private:
        StagedRestoreParticipantRequirement requirement_;
        bool &live_;
        bool reject_;
        std::size_t *vetoes_{};
        bool armed_{};
    };

    /** @brief Allows a fixture to seed an older archive before the live host claims its namespace. */
    enum class HostStartup {
        Immediate,
        Deferred
    };

    /** @brief Uses the real native sensing path to expose the sole neighboring actor in the Save fixture. */
    class SavePerceptionSense final : public AI::IPerceptionSenseProvider {
    public:
        Result<std::size_t> Evaluate(const AI::PerceptionSenseInput &input, const std::span<AI::PerceptionSenseSample> output,
                                     AI::AiWorkBudget &budget) override {
            if (input.candidates.empty())
                return Result<std::size_t>::Success(0);
            if (!budget.Consume())
                return Result<std::size_t>::Failure(MakeError(AI::AIErrors::SchedulerBudgetExhausted));
            output.front() = {.candidate = 0, .sensed = true};
            return Result<std::size_t>::Success(1);
        }
    };

    /** @brief Keeps the complete two-actor Perception authority across real Scene replacement. */
    struct SavePerception final {
        AI::PerceptionSpatialBroadphase spatial;
        const AI::PerceptionBlackboardProjection keys;
        static constexpr auto quantum = std::chrono::nanoseconds{16'666'667};

        explicit SavePerception(const AI::BlackboardSchemaId schema)
            : keys{AI::TestSupport::MakeIdentity<AI::BlackboardKeyId>(schema.Value() + 4),
                   AI::TestSupport::MakeIdentity<AI::BlackboardKeyId>(schema.Value() + 5)} {}

        [[nodiscard]] static Math::WorldCoordinate64 TargetPosition() noexcept {
            return Math::WorldCoordinate64::FromMillimeters(1250, 0, 0);
        }

        [[nodiscard]] AI::AiScenePerceptionActivationInput Bind(AI::AiControllerDescriptor &controller) {
            using namespace AI;
            using AI::TestSupport::MakeIdentity;
            const auto capabilities = PerceptionCapabilitySet::Of(PerceptionCapability::SpatialCandidateQuery);
            const PerceptionDescriptorOrigin origin{PerceptionDescriptorSourceKind::Native, MakeIdentity<PerceptionProviderId>(91), 1};
            const SenseTypeDescriptor sense{MakeIdentity<SenseTypeId>(91), origin, "Save observation", capabilities};
            const StimulusTypeDescriptor stimulus{MakeIdentity<StimulusTypeId>(92), origin, "Observed actor"};
            const PerceptionListenerDescriptor listener{.identity = MakeIdentity<PerceptionListenerTypeId>(93),
                                                        .origin = origin,
                                                        .displayName = "Save listener",
                                                        .sense = sense.identity,
                                                        .stimuli = {{stimulus.identity}},
                                                        .stimulusCount = 1};
            auto registry =
                Value(PerceptionDescriptorRegistry::Capture({std::span{&sense, 1}, std::span{&stimulus, 1}, std::span{&listener, 1}},
                                                            capabilities));
            controller.perceptionEndpoints = std::make_shared<const AiControllerPerceptionEndpoints>(
                AiControllerPerceptionEndpoints{.registry = std::make_shared<const PerceptionDescriptorRegistry>(std::move(registry)),
                                                .listeners = {listener.identity},
                                                .sources = {sense.identity},
                                                .blackboardProjection = keys});
            const PerceptionSenseFactory factory{.create = [](void *) -> IPerceptionSenseProvider * {
                return new SavePerceptionSense;
            }, .destroy = [](void *, IPerceptionSenseProvider *provider) noexcept {
                delete provider;
            }};
            const PerceptionSenseRegistration registration{{sense, stimulus, sizeof(SavePerceptionSense), 2, 1}, factory};
            auto generation =
                Value(PerceptionSenseGeneration::Capture(std::span{&registration, 1}, std::make_shared<std::atomic_bool>(true)));
            return {spatial,
                    {},
                    [](const RuntimeSceneView &scene) {
                using Positions = Result<std::vector<AiScenePerceptionPosition>>;
                const auto listenerEntity = scene.Find({1});
                const auto sourceEntity = scene.Find({2});
                if (!listenerEntity || !sourceEntity)
                    return Positions::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
                std::vector<AiScenePerceptionPosition> positions{{*listenerEntity, {}}, {*sourceEntity, TargetPosition()}};
                std::ranges::sort(positions, {}, &AiScenePerceptionPosition::entity);
                return Positions::Success(std::move(positions));
            },
                    AiScenePerceptionExecution{.generation = std::move(generation),
                                               .capabilities = capabilities,
                                               .memory = {.fixedStep = quantum},
                                               .radiusMillimeters = 2000,
                                               .visibleLayers = 1,
                                               .workUnitsPerTick = 32}};
        }
    };

    /** @brief Owns a genuine scheduler, Scene, canonical participants and ordinary filesystem sandbox. */
    struct Fixture final {
        TemporaryDirectory directory;
        // Functional consent/publication checks do not measure capture throughput.
        DeterministicClock clock;
        SystemWallClock wall;
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 16}};
        OperationStore operations{8, 16};
        CancellationSource lifetime;
        CancellationToken frameToken{lifetime.Token()};
        Gameplay::BehaviorRegistry behaviors;
        std::shared_ptr<AI::AiSceneRuntime> aiRuntime;
        std::optional<AI::TestSupport::ActivationFixture> aiFixture;
        std::optional<SavePerception> perception;
        RuntimeSceneService scenes{SceneRuntimeId{701}};
        std::shared_ptr<PlaySaveAiServices> ai;
        std::shared_ptr<Gameplay::BehaviorRuntimeSceneOwner> behaviorOwner;
        std::shared_ptr<PlaySaveStorageSchema> schema{std::make_shared<PlaySaveStorageSchema>(PlaySaveStorageSchema{Definition(), {}, {}})};
        std::filesystem::path blockedRoot;
        std::unique_ptr<EditorPlaySaveHost> host;
        std::uint64_t frame{};
        bool acceptAiRestore{true};

        explicit Fixture(bool failOpen = false, bool sceneOwnedGameplay = false, bool sceneOwnedAi = false,
                         HostStartup startup = HostStartup::Immediate, bool sceneOwnedPerception = false) {
            schema->identities = {{Value(PersistentEntityId::Parse("7d00b1e9-ec8b-407b-a132-d349f5ccaf76")),
                                   {1},
                                   AuthoredPersistentEntityProvenance{{41}, {1}},
                                   PersistentEntityDisposition::Live}};
            if (sceneOwnedGameplay) {
                REQUIRE(behaviors.Freeze().HasValue());
                behaviorOwner = Value(Gameplay::BehaviorRuntimeSceneOwner::Create(scenes, behaviors));
                REQUIRE(scenes.AddActivationParticipant(behaviorOwner->MakeActivationParticipant()).HasValue());
                schema->lifecycle = Gameplay::BehaviorLifecycleParticipant();
            }
            if (sceneOwnedAi)
                BindAi(sceneOwnedPerception);
            REQUIRE(scenes.Startup(frameToken).HasValue());
            REQUIRE(scenes.QueuePreparation(schema->baseline).HasValue());
            REQUIRE(scenes.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, {.frameNumber = ++frame, .cancellation = frameToken})
                        .HasValue());
            REQUIRE(scenes.ActiveScene());
            if (behaviorOwner)
                REQUIRE(behaviorOwner->ActivatePublished().HasValue());
            if (startup == HostStartup::Immediate)
                OpenHost(failOpen);
        }

        /** @brief Opens the product's exclusive slot namespace after any fixture seeding is complete. */
        void OpenHost(bool failOpen = false, std::optional<EditorPlaySaveSupplement> supplement = {}) {
            auto config = Storage(directory.Path());
            if (failOpen) {
                blockedRoot = config.root.CanonicalPath();
                REQUIRE(std::filesystem::remove(blockedRoot));
                std::ofstream blocker(blockedRoot);
                REQUIRE(blocker.good());
                blocker << "Fixture-owned file blocks the real namespace root.";
            }
            host = Value(EditorPlaySaveHost::Create(scenes, {jobs, operations, clock, wall, std::move(config), ai, std::move(supplement)},
                                                    schema, {}, behaviorOwner));
            if (!failOpen)
                Ready();
        }

        /** @brief Composes actual AI lifecycle and the same product capture/restore handoff. */
        void BindAi(const bool withPerception) {
            aiFixture = AI::TestSupport::MakeFixture(1, 701, 701, 0, 2);
            if (withPerception)
                perception.emplace(aiFixture->schema->Identity());
            BindAiReferenceKeys();
            std::optional<AI::AiScenePerceptionActivationInput> sensing;
            if (perception) {
                auto &required = aiFixture->agent.controller->requiredCapabilities;
                required = required.Union(AI::AiCapabilitySet::Of(AI::AiCapability::Perception));
                sensing.emplace(perception->Bind(aiFixture->descriptor));
            }
            schema->baseline = Definition(&*aiFixture, withPerception);
            schema->identities.push_back({Value(PersistentEntityId::Parse("42b1c909-1766-4e56-a49d-9248992aa2e7")),
                                          {3},
                                          AuthoredPersistentEntityProvenance{{41}, {2}},
                                          PersistentEntityDisposition::Live});
            aiRuntime = std::make_shared<AI::AiSceneRuntime>(Value(AI::AiSceneRuntime::Create()));
            ai = std::make_shared<PlaySaveAiServices>(scenes, aiRuntime);
            schema->ai = ai->Descriptor();
            auto restore = [this, weak = std::weak_ptr{ai}](const RuntimeSceneView &scene) {
                const auto owner = weak.lock();
                return owner && acceptAiRestore ? owner->Take(scene) : Result<AI::AiSceneRestoredPopulation>::Success({});
            };
            REQUIRE(scenes
                        .AddActivationParticipant(
                            std::make_unique<AI::AiSceneActivationParticipant>(*aiRuntime, std::span{&aiFixture->descriptor, 1},
                                                                               std::move(sensing), std::move(restore)))
                        .HasValue());
        }

        /** @brief Adds optional scalar and collection keys to the fixture's actual compiled Blackboard. */
        void BindAiReferenceKeys() {
            using namespace AI;
            const auto identity = aiFixture->schema->Identity();
            std::vector<BlackboardKeyDescriptor> keys{aiFixture->schema->Keys().front(),
                                                      BlackboardKeyDescriptor{.key = AI::TestSupport::MakeIdentity<BlackboardKeyId>(
                                                                                  identity.Value() + 2),
                                                                              .kind = BlackboardValueKind::EntityReference,
                                                                              .presence = BlackboardKeyPresence::Optional},
                                                      BlackboardKeyDescriptor{.key = AI::TestSupport::MakeIdentity<BlackboardKeyId>(
                                                                                  identity.Value() + 3),
                                                                              .kind = BlackboardValueKind::EntityReference,
                                                                              .cardinality = BlackboardValueCardinality::Collection,
                                                                              .maximumCollectionElements = 2,
                                                                              .presence = BlackboardKeyPresence::Optional}};
            if (perception) {
                const auto add = [&](const BlackboardKeyId key, const BlackboardValueKind kind) {
                    keys.push_back({.key = key,
                                    .kind = kind,
                                    .cardinality = BlackboardValueCardinality::Collection,
                                    .maximumCollectionElements = 1,
                                    .defaultValue = BlackboardValue{BlackboardCollectionValue{.elementKind = kind}}});
                };
                add(perception->keys.sources, BlackboardValueKind::EntityReference);
                add(perception->keys.positions, BlackboardValueKind::WorldCoordinate);
            }
            aiFixture->schema = std::make_shared<const BlackboardSchema>(
                Value(BlackboardSchema::Capture({.identity = identity, .version = aiFixture->schema->Version(), .keys = keys})));
            aiFixture->plan = AI::TestSupport::MakePlan(aiFixture->schema, aiFixture->descriptor.decisionAsset.Value());
            aiFixture->descriptor.blackboardSchema = aiFixture->schema;
            aiFixture->descriptor.decisionPlan = aiFixture->plan;
        }

        /** @brief Mutates one Blackboard through the existing Play capture barrier and owner capability. */
        void SetAiValue(AI::AgentHandle agent, bool value) {
            REQUIRE(host->BeginMutation().HasValue());
            const auto owner = aiRuntime->CapabilityAtSafePoint();
            auto batch = Value(owner.BeginBlackboardWrite(agent));
            const auto key = aiFixture->schema->Keys().front().key;
            REQUIRE(batch.Stage({key, AI::BlackboardValue{AI::BlackboardScalarValue{value}}}).HasValue());
            REQUIRE(owner.CommitBlackboardWrite(agent, std::move(batch)).HasValue());
            REQUIRE(host->EndMutation().HasValue());
        }

        /** @brief Writes both reference shapes under the actual Play Save barrier. */
        void SetAiReferences(AI::AgentHandle agent, EntityRef target) {
            REQUIRE(host->BeginMutation().HasValue());
            const auto owner = aiRuntime->CapabilityAtSafePoint();
            auto batch = Value(owner.BeginBlackboardWrite(agent));
            const auto keys = aiFixture->schema->Keys();
            REQUIRE(batch.Stage({keys[1].key, AI::BlackboardValue{AI::BlackboardScalarValue{BlackboardEntity(target)}}}).HasValue());
            REQUIRE(batch.Stage({keys[2].key, AI::BlackboardValue{BlackboardEntities(target)}}).HasValue());
            REQUIRE(owner.CommitBlackboardWrite(agent, std::move(batch)).HasValue());
            REQUIRE(host->EndMutation().HasValue());
        }

        ~Fixture() {
            if (host)
                host->BeginRetirement();
            jobs.StopAccepting();
            jobs.Shutdown(ShutdownPolicy::Cancel);
            if (host) {
                for (std::size_t phase = 0; phase < MaximumSaveParticipantCount + 8 && !host->IsSettled(); ++phase)
                    Pump();
                REQUIRE(host->IsSettled());
                host.reset();
            }
            scenes.Shutdown();
        }

        /** @brief Advances only actual owner Scene/session phases; never invents operation completion. */
        void Pump() {
            const FrameContext context{.frameNumber = ++frame, .cancellation = frameToken};
            const auto scene = scenes.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, context);
            INFO((scene.HasError() ? scene.ErrorValue().message : "Scene phase accepted."));
            REQUIRE(host->CommitAtSafePoint(context).HasValue());
        }

        /** @brief Uses a bounded explicit fixture wait over the actual immutable owner projection. */
        void Ready() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (std::chrono::steady_clock::now() < deadline) {
                Pump();
                const auto snapshot = host->Snapshot();
                if (snapshot && !snapshot->operationPending && snapshot->availability == Editor::PlaySaveAvailability::Ready)
                    return;
                if (snapshot && snapshot->error) {
                    INFO(snapshot->error->domain.Value());
                    INFO(snapshot->error->code.Value());
                    FAIL(snapshot->error->message);
                }
                std::this_thread::yield();
            }
            FAIL("Actual Play save owner did not settle before fixture deadline");
        }

        /** @brief Waits for the actual rejected operation, then returns its redacted owner projection. */
        std::shared_ptr<const Editor::PlaySaveSnapshot> Rejected() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (std::chrono::steady_clock::now() < deadline) {
                Pump();
                const auto snapshot = host->Snapshot();
                if (snapshot && !snapshot->operationPending && snapshot->error)
                    return snapshot;
                std::this_thread::yield();
            }
            FAIL("The rejected Play operation did not settle before the fixture deadline.");
            return {};
        }

        /** @brief Mutates the real Scene under the same actual capture barrier used by Play callbacks. */
        void Move(float x) {
            REQUIRE(host->BeginMutation().HasValue());
            SceneCommandBuffer commands;
            Math::Transform transform;
            transform.translation.x = x;
            commands.SetLocalTransform(*scenes.ActiveScene()->Find({1}), transform);
            REQUIRE(scenes.QueueStructuralCommands(std::move(commands)).HasValue());
            REQUIRE(scenes.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, {.frameNumber = ++frame, .cancellation = frameToken})
                        .HasValue());
            REQUIRE(host->EndMutation().HasValue());
        }

        /** @brief Retrieves only the real current lifecycle projection; no directory scan or synthetic slot row is used. */
        SaveManagerPage Page() const {
            return Value(host->Snapshot()->manager->Page({.maximumRows = 16}));
        }
    };
}  // namespace

TEST_CASE("Play sandbox saves current real Scene and loads it through the sole "
          "runtime Scene bundle",
          "[editor][play][save][host]") {
    Fixture f;
    const auto authoringBytes = Value(SceneCook::EncodeCookedSceneDefinition(f.schema->baseline));
    f.Move(7);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew, .displayName = "Actual camera"}).HasValue());
    f.Ready();
    const auto page = f.Page();
    REQUIRE(page.rows.size() == 1);
    CHECK(page.rows[0].displayName == "Actual camera");
    const auto command = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, page.rows[0].slot));
    const auto originalRuntime = f.scenes.ActiveScene()->RuntimeId();
    f.Move(21);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = command}).HasValue());
    f.Ready();
    CHECK(f.scenes.ActiveScene()->RuntimeId() != originalRuntime);
    const auto entity = Value(f.scenes.ActiveScene()->Get(*f.scenes.ActiveScene()->Find({1})));
    REQUIRE(entity.localTransform);
    CHECK(entity.localTransform->translation.x == 7);
    CHECK(Value(SceneCook::EncodeCookedSceneDefinition(f.schema->baseline)) == authoringBytes);
    CHECK(f.schema->baseline.Revision() == SceneDefinitionRevision{3});
}

TEST_CASE("Play Save captures an optional subsystem and gates its publication with the restored Scene", "[editor][play][save][host]") {
    Fixture f{false, false, false, HostStartup::Deferred};
    const auto record = Test::Id<SaveRecordId>(90);
    const CanonicalStateParticipantDescriptor descriptor{Value(SaveParticipantId::Parse("horo.test.supplement")),
                                                         Value(ParticipantSchemaVersion::Create(1)),
                                                         SaveParticipantScope::PersistentWorld,
                                                         SaveParticipantRole::Capture | SaveParticipantRole::Restore,
                                                         false,
                                                         {1, 1, 1},
                                                         {},
                                                         {record}};
    OperationId prepared{};
    std::size_t settlements{};
    bool live = false;
    bool postCommit = false;
    bool reject = false;
    f.OpenHost(false,
               EditorPlaySaveSupplement{descriptor,
                                        [&](SaveWorldId world, Security::SecureRandomSource &, const SaveOperationHandle &operation) {
        REQUIRE(operation.IsValid());
        REQUIRE(world.IsValid());
        prepared = operation.Id();
        return Result<std::shared_ptr<const ICanonicalStateAdapter>>::Success(std::make_shared<SupplementalCapture>(record));
    }, [&](SaveWorldId world, std::span<const std::byte> bytes) {
        REQUIRE(world.IsValid());
        REQUIRE(bytes.size() == 1);
        CHECK(bytes.front() == std::byte{0x47});
        auto receipt = std::make_unique<SupplementalRestore>(descriptor, live, reject);
        auto *check = receipt.get();
        return Result<EditorPlaySupplementRestore>::Success({std::move(receipt), check});
    }, [&] {
        postCommit = live;
    }, [&](const SaveOperationSnapshot &snapshot) {
        CHECK(snapshot.IsTerminal());
        CHECK(snapshot.operation == prepared);
        CHECK(snapshot.commit == SaveOperationCommitOutcome::Committed);
        ++settlements;
        return Result<void>::Success();
    }});
    CHECK_FALSE(prepared);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    REQUIRE(prepared);
    CHECK(settlements == 1);
    auto page = f.Page();
    REQUIRE(page.rows.size() == 1);
    const auto command = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, page.rows.front().slot));
    const auto original = f.scenes.ActiveScene()->RuntimeId();
    SECTION("accepted publication transfers the supplement before notifying its owner") {
        REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = command}).HasValue());
        f.Ready();
        CHECK(f.scenes.ActiveScene()->RuntimeId() != original);
        CHECK(live);
        CHECK(postCommit);
    }
    SECTION("rejected publication keeps both former owners") {
        reject = true;
        REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = command}).HasValue());
        REQUIRE(f.Rejected()->error);
        CHECK(f.scenes.ActiveScene()->RuntimeId() == original);
        CHECK_FALSE(live);
        CHECK_FALSE(postCommit);
    }
}

TEST_CASE("Play sandbox rejects stale slot consent and does not replace "
          "authoring or publish an extra slot",
          "[editor][play][save][host]") {
    Fixture f;
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    const auto page = f.Page();
    REQUIRE(page.rows.size() == 1);
    const auto old = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, page.rows[0].slot));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Refresh}).HasValue());
    f.Ready();
    CHECK(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = old}).HasError());
    CHECK(f.Page().rows.size() == 1);
    CHECK(f.scenes.ActiveScene()->RuntimeId() == SceneRuntimeId{701});
}

TEST_CASE("Play slot Save and Load replace the AI Scene owner with its saved Blackboard", "[editor][play][save][host][ai]") {
    Fixture f{false, false, true};
    const auto original = f.scenes.ActiveScene();
    REQUIRE(original);
    const auto agent = Value(f.aiRuntime->Snapshot()).Agents().front().handle;
    f.SetAiValue(agent, true);
    const auto savedTarget = original->Find({2});
    REQUIRE(savedTarget);
    f.SetAiReferences(agent, *savedTarget);
    const auto saved = Value(f.aiRuntime->CaptureCanonicalState(*original));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew, .displayName = "AI checkpoint"}).HasValue());
    f.Ready();
    const auto page = f.Page();
    REQUIRE(page.rows.size() == 1);
    const auto command = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, page.rows.front().slot));
    f.SetAiValue(agent, false);
    f.SetAiReferences(agent, *original->Find({1}));
    const auto live = Value(f.aiRuntime->CaptureCanonicalState(*original));
    CHECK(live != saved);
    REQUIRE(f.aiRuntime->StartTaskAtSafePoint(agent, AI::TestSupport::MakeIdentity<AI::TaskId>(71)).HasValue());
    SECTION("a fully consumed AI record publishes alongside its reconstructed Scene") {
        REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = command}).HasValue());
        f.Ready();
        const auto restored = f.scenes.ActiveScene();
        REQUIRE(restored);
        CHECK_FALSE(restored->SameIncarnation(*original));
        CHECK(f.aiRuntime->Find(agent).HasError());
        CHECK(restored->Find({2}) != savedTarget);
        auto expected = saved;
        auto &entries = AI::TestSupport::RestoreHarness::Blackboard(expected).entries;
        REQUIRE(restored->Find({2}));
        entries[1].value = AI::BlackboardValue{AI::BlackboardScalarValue{BlackboardEntity(*restored->Find({2}))}};
        entries[2].value = AI::BlackboardValue{BlackboardEntities(*restored->Find({2}))};
        CHECK(Value(f.aiRuntime->CaptureCanonicalState(*restored)) == expected);
        CHECK_FALSE(Value(f.aiRuntime->Snapshot()).Agents().front().hasRunningTask);
    }
    SECTION("a participant which omits AI restore cannot publish its Scene") {
        f.acceptAiRestore = false;
        REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = command}).HasValue());
        REQUIRE(f.Rejected());
        CHECK(f.scenes.ActiveScene()->SameIncarnation(*original));
        CHECK(Value(f.aiRuntime->CaptureCanonicalState(*original)) == live);
        CHECK(Value(f.aiRuntime->Find(agent)).hasRunningTask);
    }
}

TEST_CASE("Play slot saves durable AI values while fresh sensing rebuilds derived Blackboard projections",
          "[editor][play][save][host][ai][perception]") {
    using namespace AI;
    const auto record = Test::Id<SaveRecordId>(91);
    const CanonicalStateParticipantDescriptor descriptor{Value(SaveParticipantId::Parse("horo.test.ai.rollback")),
                                                         Value(ParticipantSchemaVersion::Create(1)),
                                                         SaveParticipantScope::PersistentWorld,
                                                         SaveParticipantRole::Capture | SaveParticipantRole::Restore,
                                                         false,
                                                         {1, 1, 1},
                                                         {},
                                                         {record}};
    bool supplementPublished{};
    bool rejectRestore{true};
    std::size_t vetoes{};
    Fixture f{false, false, true, HostStartup::Deferred, true};
    f.OpenHost(false, EditorPlaySaveSupplement{.descriptor = descriptor,
                                               .prepareCapture =
                                                   [&](SaveWorldId, Security::SecureRandomSource &, const SaveOperationHandle &) {
        return Result<std::shared_ptr<const ICanonicalStateAdapter>>::Success(std::make_shared<SupplementalCapture>(record));
    },
                                               .stageRestore = [&](SaveWorldId, std::span<const std::byte>) {
        auto candidate = std::make_unique<SupplementalRestore>(descriptor, supplementPublished, rejectRestore, &vetoes);
        auto *check = candidate.get();
        return Result<EditorPlaySupplementRestore>::Success({std::move(candidate), check});
    }});
    REQUIRE(f.perception);
    const auto original = f.scenes.ActiveScene();
    REQUIRE(original);
    const auto oldListener = original->Find({1});
    const auto oldTarget = original->Find({2});
    REQUIRE(oldListener);
    REQUIRE(oldTarget);
    const auto authored = f.aiFixture->agent.agent.agent;
    const auto oldCapability = f.aiRuntime->CapabilityAtSafePoint();
    const auto oldAgent = Value(oldCapability.ResolveAgent(authored));
    const auto oldLifetime = Value(oldCapability.CaptureAgentLifetime(oldAgent));
    const auto durable = f.aiFixture->schema->Keys().first(3);
    const auto &sensing = *f.perception;
    const auto checkDurable = [&](const AgentHandle agent, const EntityRef target, const bool flag) {
        const auto snapshot = Value(f.aiRuntime->CaptureDecisionSnapshotAtSafePoint(agent));
        CHECK(Value(snapshot.Read(durable[0].key)) == BlackboardValue{BlackboardScalarValue{flag}});
        CHECK(Value(snapshot.Read(durable[1].key)) == BlackboardValue{BlackboardScalarValue{BlackboardEntity(target)}});
        CHECK(Value(snapshot.Read(durable[2].key)) == BlackboardValue{BlackboardEntities(target)});
    };
    const auto checkProjection = [&](const AgentHandle agent, const std::optional<EntityRef> target) {
        const auto snapshot = Value(f.aiRuntime->CaptureDecisionSnapshotAtSafePoint(agent));
        const auto sources = Value(snapshot.Read(sensing.keys.sources));
        const auto positions = Value(snapshot.Read(sensing.keys.positions));
        REQUIRE(sources);
        REQUIRE(positions);
        const auto &sourceList = std::get<BlackboardCollectionValue>(*sources);
        const auto &positionList = std::get<BlackboardCollectionValue>(*positions);
        REQUIRE(sourceList.count == static_cast<std::size_t>(target.has_value()));
        REQUIRE(positionList.count == sourceList.count);
        if (target) {
            CHECK(std::get<BlackboardStoredEntityReference>(sourceList.elements[0]) == BlackboardEntity(*target));
            CHECK(std::get<Math::WorldCoordinate64>(positionList.elements[0]) == SavePerception::TargetPosition());
        }
    };
    const auto sense = [&](const RuntimeSceneView &scene) {
        REQUIRE(f.host->BeginMutation().HasValue());
        REQUIRE(f.aiRuntime->PollPerceptionAtSensePoll(scene, sensing.spatial, 1, Duration::FromNanoseconds(sensing.quantum.count()))
                    .HasValue());
        REQUIRE(f.aiRuntime->PublishPerceptionBlackboardsAtBlackboardSync(scene, sensing.spatial, 1).HasValue());
        REQUIRE(f.host->EndMutation().HasValue());
    };

    f.SetAiValue(oldAgent, true);
    f.SetAiReferences(oldAgent, *oldTarget);
    sense(*original);
    CHECK(Value(f.aiRuntime->ReadPerceptionAtSafePoint(*original, *oldListener)).count == 1);
    checkProjection(oldAgent, *oldTarget);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew, .displayName = "AI observation checkpoint"}).HasValue());
    f.Ready();
    checkProjection(oldAgent, *oldTarget);
    const auto saved = f.Page();
    REQUIRE(saved.rows.size() == 1);
    const auto load = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, saved.rows.front().slot));

    f.SetAiValue(oldAgent, false);
    f.SetAiReferences(oldAgent, *oldListener);
    const auto task = Value(f.aiRuntime->StartTaskAtSafePoint(oldAgent, AI::TestSupport::MakeIdentity<TaskId>(71)));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = load}).HasValue());
    const auto failed = f.Rejected();
    REQUIRE(failed->error);
    CHECK(failed->error->code.Value() == SaveErrors::DiagnosticUnsupported.code.Value());
    CHECK(vetoes == 1);
    CHECK_FALSE(supplementPublished);
    const auto stillLive = f.scenes.ActiveScene();
    REQUIRE(stillLive);
    CHECK(stillLive->SameIncarnation(*original));
    CHECK(original->IsCurrent());
    CHECK(Value(oldCapability.ResolveAgent(authored)) == oldAgent);
    CHECK_FALSE(oldLifetime.IsCancellationRequested());
    CHECK(Value(oldCapability.InspectTask(oldAgent, task)).state == AiTaskState::Running);
    checkDurable(oldAgent, *oldListener, false);
    checkProjection(oldAgent, *oldTarget);
    CHECK(Value(f.aiRuntime->ReadPerceptionAtSafePoint(*original, *oldListener)).count == 1);

    rejectRestore = false;
    const auto retry = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, saved.rows.front().slot));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = retry}).HasValue());
    f.Ready();
    CHECK(supplementPublished);
    CHECK(vetoes == 1);
    const auto restored = f.scenes.ActiveScene();
    REQUIRE(restored);
    CHECK_FALSE(restored->SameIncarnation(*original));
    CHECK(oldLifetime.IsCancellationRequested());
    CHECK(f.aiRuntime->Find(oldAgent).HasError());
    const auto listener = restored->Find({1});
    const auto target = restored->Find({2});
    REQUIRE(listener);
    REQUIRE(target);
    CHECK(target != oldTarget);
    const auto agent = Value(f.aiRuntime->CapabilityAtSafePoint().ResolveAgent(authored));
    CHECK_FALSE(Value(f.aiRuntime->Find(agent)).hasRunningTask);
    CHECK(Value(f.aiRuntime->ReadPerceptionAtSafePoint(*restored, *listener)).count == 0);
    checkProjection(agent, std::nullopt);
    checkDurable(agent, *target, true);

    sense(*restored);
    CHECK(Value(f.aiRuntime->ReadPerceptionAtSafePoint(*restored, *listener)).count == 1);
    checkProjection(agent, *target);
}

TEST_CASE("Play retirement retains actual accepted worker until scheduler "
          "cancellation has genuinely joined",
          "[editor][play][save][host]") {
    Fixture f;
    const auto release = std::make_shared<std::atomic_bool>(false);
    auto blocker = Value(f.jobs.SubmitResult({}, [release](const CancellationToken &token) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!release->load() && !token.IsCancellationRequested() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        return Result<void>::Success();
    }));
    const auto started = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (blocker.Snapshot()->state == JobState::Queued && std::chrono::steady_clock::now() < started)
        std::this_thread::yield();
    REQUIRE(blocker.Snapshot()->state == JobState::Running);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Pump();  // Actual capture submits the save worker behind the running genuine
               // blocker.
    f.host->BeginRetirement();
    CHECK(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasError());
    CHECK_FALSE(f.host->IsSettled());  // Cleanup has not been attempted, not a
                                       // claim about worker scheduling speed.
    release->store(true);
    f.jobs.StopAccepting();
    f.jobs.Shutdown(ShutdownPolicy::Cancel);
    f.Pump();
    CHECK(f.host->IsSettled());
    const auto operation = f.operations.SnapshotIfChanged(0);
    REQUIRE(operation);
    REQUIRE_FALSE(operation->operations.empty());
    CHECK(operation->operations.back().state == OperationState::Cancelled);
}

TEST_CASE("Play Save reads an earlier reference-free AI slot under the current policy", "[editor][play][save][host][ai]") {
    Fixture f{false, false, true, HostStartup::Deferred};
    const auto original = f.scenes.ActiveScene();
    REQUIRE(original);
    const auto agent = Value(f.aiRuntime->Snapshot()).Agents().front().handle;
    const auto saved = Value(f.aiRuntime->CaptureCanonicalState(*original));
    const auto &descriptor = *f.schema->ai;
    const auto old = Value(AI::BindAiSaveCapture(descriptor.participant, descriptor.ownedRecords.front(),
                                                 DefaultRuntimeSaveCopiedRecordBytes, f.aiRuntime, [&f] {
        return f.scenes.ActiveScene();
    }));
    REQUIRE(old.descriptor.schemaVersion.Value() == AI::AiCanonicalRecordVersion);
    const auto captured = CaptureForPolicy(f.scenes, *f.schema, &old);
    auto storage = Value(PlaySaveStorage::Open(Storage(f.directory.Path()), f.schema));
    const auto slot = Value(storage->NewSlot());
    const auto header = Value(storage->Header(slot, 1, 0));
    const auto archive = Value(BuildPlaySaveArchive(captured, header));
    (void)Value(storage->Commit(slot, archive, {.displayName = "Legacy AI checkpoint"}));
    storage.reset();

    f.OpenHost();
    const auto page = f.Page();
    REQUIRE(page.rows.size() == 1);
    const auto command = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, page.rows.front().slot));
    f.SetAiValue(agent, true);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = command}).HasValue());
    f.Ready();
    const auto restored = f.scenes.ActiveScene();
    REQUIRE(restored);
    CHECK_FALSE(restored->SameIncarnation(*original));
    CHECK(Value(f.aiRuntime->CaptureCanonicalState(*restored)) == saved);
}

TEST_CASE("Play archive policy admits real writer output and counts header "
          "manifest separately from record chunks",
          "[editor][play][save][policy]") {
    Fixture f;
    const auto captured = CaptureForPolicy(f.scenes, *f.schema);
    const auto header = PolicyHeader(Storage(f.directory.Path()), f.wall);
    const auto written = Value(BuildPlaySaveArchive(captured, header));
    const auto admitted = Value(SaveArchiveReader{PlaySaveArchiveLimits()}.Read(written.Archive().bytes));
    REQUIRE(admitted.Directory().Entries().size() == 1);
    const auto bytes = Value(admitted.SelectChunk(PlaySaveSceneRecord()));
    REQUIRE(bytes);
    const auto decoded = Value(DecodePlaySaveScene(*bytes, f.schema->baseline, f.schema->identities));
    CHECK(decoded.definition.Entities().size() == f.schema->baseline.Entities().size());
    CHECK(admitted.Header().world == header.world);
    const auto policy = PlaySaveArchiveLimits();
    CHECK(policy.maximumStoredPayloadBytes <= policy.maximumArchiveBytes);
    CHECK(policy.metadata.maximumNestingDepth <= policy.maximumNestingDepth);
    CHECK(policy.metadata.maximumChunksPerParticipant <= policy.metadata.maximumTotalChunks);
    CHECK(policy.metadata.maximumTotalChunks + 2 <= policy.maximumEntries);
    CHECK(policy.chunks.maximumEntries == policy.maximumEntries);
    CHECK(policy.chunks.maximumPayloadBytes <= policy.maximumStoredPayloadBytes);
    CHECK(policy.chunks.maximumStoredChunkBytes <= policy.maximumStoredPayloadBytes);
    CHECK(policy.chunks.maximumDecodedChunkBytes <= policy.maximumDecodedBytes);
    CHECK(policy.chunks.maximumExpansionRatio <= policy.maximumExpansionRatio);
    auto exact = PlaySaveArchiveLimits();
    exact.maximumEntries = 3;
    exact.metadata.maximumTotalChunks = 1;
    exact.metadata.maximumChunksPerParticipant = 1;
    exact.chunks.maximumEntries = 3;
    CHECK(SaveArchiveReader{exact}.Read(written.Archive().bytes).HasValue());
    exact.maximumEntries = 2;
    exact.chunks.maximumEntries = 2;
    CHECK(SaveArchiveReader{exact}.Read(written.Archive().bytes).HasError());
}

TEST_CASE("Play binding suspension preserves the same sandbox and real slots "
          "across an exact inventory rebind",
          "[editor][play][save][rebind]") {
    Fixture f;
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    const auto before = f.Page();
    REQUIRE(before.rows.size() == 1);
    const auto consent = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, before.rows[0].slot));
    CHECK(f.host->RebindGameplay({}).HasError());
    CHECK(f.Page().rows[0].slot == before.rows[0].slot);
    CHECK(f.host->SuspendForModuleReload());
    CHECK_FALSE(f.host->HasRuntimeBinding());
    CHECK(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasError());
    CHECK(f.Page().rows[0].slot == before.rows[0].slot);
    REQUIRE(f.host->RebindGameplay({}).HasValue());
    REQUIRE(f.host->HasRuntimeBinding());
    CHECK(f.Page().rows[0].slot == before.rows[0].slot);
    const auto stale = f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = consent});
    REQUIRE(stale.HasError());
    CHECK(stale.ErrorValue().domain.Value() == SaveErrors::ManagerProjectionStale.domain.Value());
    CHECK(stale.ErrorValue().code.Value() == SaveErrors::ManagerProjectionStale.code.Value());
    const auto currentConsent = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, before.rows[0].slot));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = currentConsent}).HasValue());
    f.Ready();
    CHECK(f.Page().rows[0].slot == before.rows[0].slot);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    CHECK(f.Page().rows.size() == 2);
}

TEST_CASE("Explicit Play Refresh retries the same real root after asynchronous "
          "Open failed",
          "[editor][play][save][recovery]") {
    Fixture f{true};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (f.host->Snapshot()->operationPending && std::chrono::steady_clock::now() < deadline) {
        f.Pump();
        std::this_thread::yield();
    }
    const auto failed = f.host->Snapshot();
    REQUIRE_FALSE(failed->operationPending);
    REQUIRE(failed->error);
    const auto descriptors = SaveDiagnosticErrorDescriptors();
    const auto observed = std::ranges::find_if(descriptors, [&](const auto *descriptor) {
        return failed->error->code.Value() == descriptor->code.Value();
    });
    REQUIRE(observed != descriptors.end());
    CHECK(failed->error->message == (*observed)->summary);
    CHECK(failed->error->diagnostics.empty());
    CHECK(failed->availability == Editor::PlaySaveAvailability::Failed);
    CHECK_FALSE(failed->manager);
    CHECK(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasError());
    REQUIRE(std::filesystem::remove(f.blockedRoot));
    REQUIRE(std::filesystem::create_directory(f.blockedRoot));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Refresh}).HasValue());
    f.Ready();
    CHECK_FALSE(f.host->Snapshot()->error);
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    CHECK(f.Page().rows.size() == 1);
}

TEST_CASE("Core capture metadata does not independently retain executable live "
          "bindings",
          "[editor][play][save][leases]") {
    Fixture f;
    auto live = std::make_shared<const std::vector<Editor::PlaySaveGameplayBinding>>();
    const std::weak_ptr<const std::vector<Editor::PlaySaveGameplayBinding>> witness = live;
    auto capture = std::make_shared<PlaySaveSceneCapture>(f.scenes, f.schema->baseline, f.schema->identities, live);
    live.reset();
    CHECK(witness.expired());
    CanonicalStateParticipantRegistry registry;
    REQUIRE(registry.Register(PlaySaveSceneDescriptor(), capture).HasValue());
    const auto participants = Value(registry.Snapshot());
    CHECK(participants.Find(PlaySaveSceneParticipant()));
    CHECK(witness.expired());
}

TEST_CASE("Play host lifecycle adapter restores the actual Scene-owned runtime before repeated durable capture",
          "[editor][play][save][lifecycle]") {
    Fixture f{false, true};
    const auto before = f.scenes.ActiveScene()->RuntimeId();
    REQUIRE(f.behaviorOwner->Active());
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    const auto rows = f.Page();
    REQUIRE(rows.rows.size() == 1);
    const auto load = Value(f.host->Snapshot()->manager->Command(SaveManagerCommandKind::Load, rows.rows[0].slot));
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = load}).HasValue());
    f.Ready();
    CHECK(f.scenes.ActiveScene()->RuntimeId() != before);
    REQUIRE(f.behaviorOwner->Active());
    REQUIRE(f.host->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}).HasValue());
    f.Ready();
    CHECK(f.Page().rows.size() == 2);
}
