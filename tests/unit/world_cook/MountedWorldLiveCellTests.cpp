#include "../../integration/network/NetworkModeHostTestSupport.h"
#include "../runtime/ai/AITaskSchedulerTestSupport.h"
#include "../runtime/ai/AiSceneTestSupport.h"
#include "../runtime/physics/PhysicsSceneActivationTestSupport.h"
#include "CommittedSceneAssets.h"
#include "DecisionGraphCompilerTestSupport.h"
#include "HeadlessCookedDecisionAdmission.h"
#include "HeadlessSceneLoadBoundary.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/AIScenePerceptionSource.h"
#include "Horo/AI/AITaskScheduler.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/AI/PerceptionSenseProvider.h"
#include "Horo/Assets/AssetProvider.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Gameplay/GameModule.h"
#include "Horo/Gameplay/GameModuleHost.h"
#include "Horo/Navigation/NavigationDefinition.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsMaterialAsset.h"
#include "Horo/Platform/DynamicLibrary.h"
#include "Horo/Runtime/RuntimeHost.h"
#include "Horo/Runtime/Scene/RuntimeSceneCellPayload.h"
#include "Horo/WorldStreaming/WorldArtifactErrors.h"
#include "MountedWorldHost.h"
#include "ProjectSceneNavigationComposition.h"
#include "ProjectScenePerception.h"
#include "WorldCookPublicationTestSupport.h"
#include "navigation/NavigationContentPolicyFixture.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <thread>

namespace Horo::WorldCook {
    namespace {
        using namespace Application::Internal;
        using namespace PublicationTestSupport;
        using Stage = MountedWorldLiveCellState;

        /** @brief Observes the exact cell publication through the ordinary Scene owner protocol. */
        struct ObservedCellNavigation final : S::SceneGroupPublication {
            struct Candidate final : S::SceneStructuralCandidate {
                Candidate(std::size_t &published, std::size_t desired) : published_(published), desired_(desired) {}

                Result<void> ValidatePublication() const override {
                    return Result<void>::Success();
                }

                void Publish() noexcept override {
                    published_ = desired_;
                }

                Result<void> AfterPublication() override {
                    return Result<void>::Success();
                }

                std::size_t &published_;
                std::size_t desired_;
            };

            ObservedCellNavigation(std::size_t &published, std::size_t desired) : published_(published), desired_(desired) {}

            Result<std::unique_ptr<S::SceneStructuralCandidate>> Prepare(const S::RuntimeSceneView &, std::span<const S::EntityRef>,
                                                                         bool creating) const override {
                CHECK(creating == (desired_ != 0));
                return Result<std::unique_ptr<S::SceneStructuralCandidate>>::Success(std::make_unique<Candidate>(published_, desired_));
            }

            std::size_t &published_;
            std::size_t desired_;
        };

        /** @brief Runs the real mount and Scene cutoff in their ordinary owner order under scheduler-issued evidence. */
        class MountedCellDriver final : public S::RuntimeLifecycleParticipant {
        public:
            MountedCellDriver(MountedWorld &world, S::RuntimeSceneService &scene) : world_(world), scene_(scene) {}

            Result<void> Startup(const CancellationToken &) override {
                return Result<void>::Success();
            }

            void Shutdown() noexcept override {}

            Result<void> OnFixedUpdate(const S::FixedStepContext &context) override {
                return scene_.OnFixedUpdate(context);
            }

            Result<void> OnPhase(const S::RuntimePhase phase, const S::FrameContext &context) override {
                if (advanceMount && phase == S::RuntimePhase::CommitDeferredLifecycleChanges) {
                    last = world_.AdvanceLiveCell(context.dispatchEvidence);
                    if (probeDuplicate) {
                        probeDuplicate = false;
                        duplicate = world_.AdvanceLiveCell(context.dispatchEvidence);
                    }
                }
                return scene_.OnPhase(phase, context);
            }

            Result<Stage> last{Result<Stage>::Success(Stage::Idle)};
            std::optional<Result<Stage>> duplicate;
            bool probeDuplicate{};
            bool advanceMount{true};

        private:
            MountedWorld &world_;
            S::RuntimeSceneService &scene_;
        };

        /** @brief Owns the committed population asset and the exact captured controller for the mounted product fixture. */
        struct MountedReducedPopulation final {
            static constexpr S::SceneObjectId Anchor{11}, Agent{51}, DistantAgent{52};
            AI::DecisionGraphTestSupport::Fixture decisions;
            std::array<AI::AiControllerDescriptor, 1> controllers;
            std::unique_ptr<CommittedSceneAssets> assets;
            std::shared_ptr<const HeadlessCookedDecisionInput> input;
            T::TempDir storage;

            /** @brief Cooks a plan using the selected native descriptors without retaining the cook image. */
            std::shared_ptr<const AI::CookedDecisionPlan> CookPlan(const GameplayWorldSelection *native,
                                                                   std::vector<std::uint8_t> &cookedNativeGraph) {
                namespace D = AI::DecisionGraphTestSupport;
                auto source = native ? D::TaskTree(10, 101) : D::TaskTree(10);
                source.executionTask = D::MakeIdentity<AI::TaskId>(9000);
                if (!native)
                    return decisions.Compile(std::span{&source, 1}, 10);
                const auto image = Gameplay::GameModuleHost::PrepareImage(native->nativeArtifact,
                                                                          {native->moduleId, Gameplay::CurrentGameplayBuildFingerprint(),
                                                                           native->descriptorRevision});
                REQUIRE(image.HasValue());
                auto nodes = image.Value()->AcquireDecisionNodes();
                REQUIRE(nodes.HasValue());
                auto environment = decisions.Environment();
                environment.nodes = std::move(nodes).Value();
                auto compiled = AI::DecisionGraphCompiler::Compile(source.asset, std::span{&source, 1}, environment);
                REQUIRE(compiled.HasValue());
                REQUIRE(compiled.Value().plan);
                auto encoded = AI::DecisionPlanCodec::EncodeCooked(*compiled.Value().plan);
                REQUIRE(encoded.HasValue());
                cookedNativeGraph = std::move(encoded).Value();
                return std::move(compiled.Value().plan);
            }

            MountedReducedPopulation(A::AssetRegistry &registry, JobSystem &jobs, const GameplayWorldSelection *native,
                                     const bool twoNearbyCandidates, const S::SceneObjectId simulationAnchor) {
                namespace D = AI::DecisionGraphTestSupport;
                std::vector<std::uint8_t> cookedNativeGraph;
                const auto plan = CookPlan(native, cookedNativeGraph);
                const auto controller = D::MakeIdentity<AI::ControllerTypeId>(4);
                controllers.front() = {.controller = controller,
                                       .decisionAsset = plan->Root(),
                                       .blackboardSchema = decisions.schema,
                                       .decisionPlan = plan->Graphs().front().bindings,
                                       .cookedPlan = plan};
                const auto manifestId = Asset(90);
                S::SceneDefinitionBuilder builder{SceneCook::SceneDefinitionIdForAsset(manifestId), {1}};
                for (const auto member : {Agent, DistantAgent}) {
                    S::RuntimeEntityDefinition entity{.object = member};
                    entity.localTransform.translation.x = member == Agent || twoNearbyCandidates ? -2.0F : 20.0F;
                    entity.components.aiAgent = AI::AiAgentComponent{.agent = D::MakeIdentity<AI::AgentId>(member.value)};
                    entity.components.aiController = AI::AiControllerComponent{.controller = controller,
                                                                               .decisionAsset = plan->Root(),
                                                                               .blackboardSchema = decisions.schema->Identity(),
                                                                               .enabled = true};
                    builder.Add(std::move(entity));
                }
                const auto definition = std::move(builder).Build();
                REQUIRE(definition.HasValue());
                const auto payload = SceneCook::EncodeCookedSceneDefinition(definition.Value());
                REQUIRE(payload.HasValue());
                const auto target = T::Target("headless-null");
                std::vector<A::AssetCookManifestEntry> entries;
                std::vector<std::vector<std::uint8_t>> artifacts;
                std::vector<A::AssetRecord> records;
                const auto add = [&](A::AssetId id, std::string_view typeName, std::string_view path,
                                     const std::vector<std::uint8_t> &bytes) {
                    const auto type = A::AssetTypeId::Parse(typeName).Value();
                    auto envelope = A::EncodeCookedArtifact(
                        {.id = id, .type = type, .target = target, .payloadDigest = T::DigestOf(bytes), .payload = bytes});
                    REQUIRE(envelope.HasValue());
                    entries.push_back({id, type, id.ToString() + ".cooked", T::DigestOf(envelope.Value())});
                    records.push_back(
                        {id, type, ProjectPath::Parse(path).Value(), ProjectPath::Parse(std::string{path} + ".horo").Value()});
                    artifacts.push_back(std::move(envelope).Value());
                };
                add(manifestId, "core.scene", "Assets/population.horo", payload.Value());
                const auto graphId = Asset(91);
                if (native) {
                    add(graphId, AI::DecisionAssetType(AI::DecisionPlanKind::BehaviorTree), "Assets/population.horo_bt", cookedNativeGraph);
                    const auto schema = AI::BlackboardSchemaCodec::Encode(*decisions.schema);
                    REQUIRE(schema.HasValue());
                    add(Asset(92), AI::BlackboardSchemaAssetType, "Assets/population.horo_bb", schema.Value());
                }
                REQUIRE(T::PublishFixture(storage.path, target, entries, artifacts).HasValue());
                REQUIRE(registry.Publish(std::move(records)).status == A::AssetRegistryBuildStatus::Complete);
                auto committed = CommittedSceneAssets::Capture(NativeDurableFileSystem{}, {storage.path, target}, registry.Snapshot());
                REQUIRE(committed.HasValue());
                assets = std::move(committed).Value();
                auto population = assets->DecodeScene(manifestId);
                REQUIRE(population.HasValue());
                AI::AiSceneCookedDecisionExecution execution{jobs, {}, {}};
                execution.scheduler.mode = AI::AiSchedulingMode::BestEffort;
                execution.scheduler.simulationProfile = AI::AiDecisionSimulationProfile{200, 400, 600, 2, 1};
                input = std::make_shared<const HeadlessCookedDecisionInput>(
                    HeadlessCookedDecisionInput{.committed = *assets,
                                                .environment = native ? AI::DecisionCompilationEnvironment{} : decisions.Environment(),
                                                .bindings = native ? std::vector<HeadlessCookedDecisionBinding>{{controller, graphId}}
                                                                   : std::vector<HeadlessCookedDecisionBinding>{},
                                                .execution = execution,
                                                .provider = native ? HeadlessDecisionProvider::SelectedNativeGameplay
                                                                   : HeadlessDecisionProvider::Captured,
                                                .simulationAnchor = simulationAnchor,
                                                .reducedPopulation =
                                                    HeadlessReducedPopulationSelection{std::make_shared<const S::RuntimeSceneDefinition>(
                                                                                           std::move(population).Value()),
                                                                                       twoNearbyCandidates ? 2U : 1U}});
            }
        };

        /** @brief Records actual node callbacks from the selected native test image. */
        class NativeDecisionCounters final {
        public:
            explicit NativeDecisionCounters(const std::filesystem::path &module) {
                auto image = Platform::LoadDynamicLibraryAtPath(module);
                REQUIRE(image.HasValue());
                image_ = std::move(image).Value();
                const auto symbol = image_->GetSymbol("HoroTestObserveDecisionNodeLifecycle");
                REQUIRE(symbol);
                static_assert(sizeof(symbol) == sizeof(observe_));
                std::memcpy(&observe_, &symbol, sizeof(observe_));
                observe_(counts_.data());
            }

            ~NativeDecisionCounters() {
                observe_(nullptr);
            }

            std::uint32_t Starts() const noexcept {
                return counts_.front();
            }

        private:
            std::unique_ptr<Platform::DynamicLibrary> image_;
            void (*observe_)(std::uint32_t *) noexcept {};
            std::array<std::uint32_t, 3> counts_{};
        };

        /** @brief Keeps a committed decision whose only matching declaration is in the first cooked World cell. */
        class MountedCellDecision final {
        public:
            enum class Admission {
                Initial,
                Live,
                UnknownController,
                SiblingCell
            };

            explicit MountedCellDecision(const Admission selected) : selection(selected) {
                decisions.probe.succeedTick = std::numeric_limits<std::uint64_t>::max();
            }

            std::shared_ptr<const HeadlessCookedDecisionInput> Prepare(Fixture &fixture, A::AssetRegistry &registry, JobSystem &jobs) {
                namespace D = AI::DecisionGraphTestSupport;
                auto source = D::TaskTree(10);
                source.executionTask = D::MakeIdentity<AI::TaskId>(9000);
                const auto plan = decisions.Compile(std::span{&source, 1}, source.asset.Value());
                const auto graph = AI::DecisionPlanCodec::EncodeCooked(*plan);
                REQUIRE(graph.HasValue());
                const auto controller = D::MakeIdentity<AI::ControllerTypeId>(4);
                auto &entity = fixture.entities.front();
                entity.components.aiAgent = AI::AiAgentComponent{.agent = D::MakeIdentity<AI::AgentId>(11)};
                entity.components.aiController = AI::AiControllerComponent{.controller = controller,
                                                                           .decisionAsset = source.asset,
                                                                           .blackboardSchema = decisions.schema->Identity()};

                const auto graphId = Asset(91);
                const auto type = A::AssetTypeId::Parse(AI::DecisionAssetType(AI::DecisionPlanKind::BehaviorTree)).Value();
                const auto target = T::Target("headless-null");
                const auto envelope = A::EncodeCookedArtifact(
                    {.id = graphId, .type = type, .target = target, .payloadDigest = T::DigestOf(graph.Value()), .payload = graph.Value()});
                REQUIRE(envelope.HasValue());
                const A::AssetCookManifestEntry entry{graphId, type, graphId.ToString() + ".cooked", T::DigestOf(envelope.Value())};
                REQUIRE(T::PublishFixture(storage_.path, target, std::span{&entry, 1}, std::span{&envelope.Value(), 1}).HasValue());
                REQUIRE(registry
                            .Publish(std::vector<A::AssetRecord>{{graphId, type, ProjectPath::Parse("Assets/cell.horo_bt").Value(),
                                                                  ProjectPath::Parse("Assets/cell.horo_bt.horo").Value()}})
                            .status == A::AssetRegistryBuildStatus::Complete);
                auto committed = CommittedSceneAssets::Capture(NativeDurableFileSystem{}, {storage_.path, target}, registry.Snapshot());
                REQUIRE(committed.HasValue());
                assets_ = std::move(committed).Value();
                const auto requested = selection == Admission::UnknownController ? D::MakeIdentity<AI::ControllerTypeId>(5) : controller;
                return std::make_shared<const HeadlessCookedDecisionInput>(
                    HeadlessCookedDecisionInput{.committed = *assets_,
                                                .environment = decisions.Environment(),
                                                .bindings = {{requested, graphId}},
                                                .execution = AI::AiSceneCookedDecisionExecution{jobs, {}, {}}});
            }

            const Admission selection;
            AI::DecisionGraphTestSupport::Fixture decisions;

        private:
            T::TempDir storage_;
            std::unique_ptr<CommittedSceneAssets> assets_;
        };

        /** @brief Composes the ordinary standalone product over a durable cooked World and observes its exact Scene facade. */
        class MountedCellProduct final {
        public:
            explicit MountedCellProduct(MountedCellDecision &decision)
                : MountedCellProduct(decision.selection != MountedCellDecision::Admission::Initial, true, 1, false, std::nullopt, false,
                                     false, &decision) {}

            explicit MountedCellProduct(const bool enableLive, const bool firstDemand, const std::size_t maximumResidents = 1,
                                        const bool withReducedPopulation = false,
                                        const std::optional<GameplayWorldSelection> &gameplay = std::nullopt,
                                        const bool nativeDecisions = false, const bool limitCanonicalPopulation = false,
                                        MountedCellDecision *mountedDecision = nullptr,
                                        const std::optional<S::SceneObjectId> reducedAnchor = {}) {
                namespace N = Network;
                if (withReducedPopulation) {
                    REQUIRE((!nativeDecisions || gameplay.has_value()));
                    reduced_.emplace(registry_, jobs_, nativeDecisions ? &*gameplay : nullptr, limitCanonicalPopulation,
                                     reducedAnchor.value_or(MountedReducedPopulation::Anchor));
                    // These two mutually exclusive cells represent the same moving gameplay anchor.
                    fixture_.entities.front().localTransform.translation.x = -2;
                    fixture_.entities.back().localTransform.translation.x = -1;
                    fixture_.entities.back().object = MountedReducedPopulation::Anchor;
                    std::get<SpatialObjectBinding>(fixture_.objects.back()).entity = MountedReducedPopulation::Anchor;
                }
                const auto cellDecisions = mountedDecision ? mountedDecision->Prepare(fixture_, registry_, jobs_) : nullptr;
                const auto published = fixture_.Publish();
                REQUIRE(published.HasValue());
                REQUIRE(published.Value().publication);
                const auto release = fixture_.Release();
                identity_ = fixture_.inputs.front().expected;
                demand_ = {identity_.cell, {900}, identity_.scene, identity_.revision};
                siblingIdentity_ = fixture_.inputs.back().expected;
                sibling_ = {siblingIdentity_.cell, {901}, siblingIdentity_.scene, siblingIdentity_.revision};
                CommittedWorldSelection selection{release.targetRoot,
                                                  release.target,
                                                  published.Value().publication->manifestDigest,
                                                  release.indexArtifact,
                                                  release.dependencyArtifact,
                                                  Math::WorldCoordinate64::FromMillimeters(withReducedPopulation ? 1000 : 0, 0, 0)};
                if (enableLive) {
                    const MountedWorldLiveLimits limits{.maximumFrameNanoseconds = 20'000'000,
                                                        .maximumUnitNanoseconds = 1'000'000,
                                                        .maximumCellEntities = 4,
                                                        .maximumResidentCells = maximumResidents};
                    const auto &selected =
                        mountedDecision && mountedDecision->selection == MountedCellDecision::Admission::SiblingCell ? sibling_ : demand_;
                    selection.liveCell = CommittedWorldLiveSelection{limits, firstDemand ? std::optional{selected} : std::nullopt};
                } else if (mountedDecision)
                    selection.initialCell = demand_;
                S::SceneDefinitionBuilder root{{99}, {1}};
                S::RuntimeEntityDefinition parent{.object = parentObject_};
                if (gameplay && !nativeDecisions)
                    parent.components.behaviors.push_back(
                        {{1}, Gameplay::BehaviorTypeId::Parse("game.tests.replicated_presentation_motion").Value()});
                root.Add(std::move(parent));
                auto built = std::move(root).Build();
                REQUIRE(built.HasValue());
                HeadlessSceneActivationInput input{.mode = Physics::PhysicsRuntimeMode::Null,
                                                   .settings = Physics::Settings(),
                                                   .registry = registry_,
                                                   .loads = loads_,
                                                   .load = load_,
                                                   .aiControllers = reduced_ && !nativeDecisions
                                                                        ? std::span<const AI::AiControllerDescriptor>{reduced_->controllers}
                                                                        : std::span<const AI::AiControllerDescriptor>{},
                                                   .cookedDecisions = reduced_ ? reduced_->input : cellDecisions,
                                                   .mountedWorld = std::make_shared<const CommittedWorldSelection>(std::move(selection)),
                                                   .worldJobs = &jobs_};
                if (limitCanonicalPopulation)
                    input.aiSettings.maximumAgents = 1;
                auto composition =
                    ComposeHeadlessSceneNetworkServices(std::make_shared<const S::RuntimeSceneDefinition>(std::move(built).Value()),
                                                        std::move(input), {}, gameplay);
                REQUIRE(composition.HasValue());
                auto services = std::move(composition).Value();
                auto &scene = services.factories.services[static_cast<std::size_t>(N::NetworkModeServiceKind::Scene)];
                scene = [factory = std::move(scene), this](const N::NetworkModeServiceRequest &request) {
                    auto owned = factory(request);
                    if (owned.HasValue())
                        scene_ = owned.Value().get();
                    return owned;
                };

                auto settings = N::DefaultNetworkProjectSettings(N::Id<N::NetworkProjectSettingsId>(10));
                REQUIRE(settings.HasValue());
                auto project = N::NetworkProjectSettings::Create(settings.Value());
                REQUIRE(project.HasValue());
                constexpr auto role = N::NetworkProjectRole::Standalone;
                const auto facts = N::ProductFacts(project.Value(), role, false);
                const std::array worlds{N::World(N::NetworkModeWorldKind::Standalone, runtime_.value)};
                const auto inputs = NetworkProductHostInputs{.project = project.Value(),
                                                             .product = facts.product,
                                                             .inventory = facts.inventory,
                                                             .hostFacts = facts.host,
                                                             .requirements = facts.requirements,
                                                             .selection = facts.selection,
                                                             .hostGeneration = 5,
                                                             .worlds = worlds,
                                                             .fixedParticipant = std::move(services.fixedParticipant),
                                                             .pollRetirement = std::move(services.pollRetirement)};
                auto created = NetworkProductHost::Create(clock_, inputs, std::move(services.factories));
                REQUIRE(created.HasValue());
                host_ = std::move(created).Value();
                auto started = host_->Startup();
                if ((mountedDecision || reducedAnchor) && started.HasError()) {
                    startupError_ = std::move(started).ErrorValue();
                    return;
                }
                Check(started);
                REQUIRE(scene_);
                const auto origin = InspectHeadlessWorldOrigin(*scene_);
                REQUIRE(origin);
                const auto frame = origin->Get();
                REQUIRE(frame.HasValue());
                epoch_ = IdentityFrom<W::PartitionEpoch>(frame.Value().Binding().identity.Value());
            }

            const std::optional<Error> &StartupError() const noexcept {
                return startupError_;
            }

            void Request() {
                Check(RequestHeadlessWorldCell(*scene_, demand_));
            }

            void Withdraw() {
                Check(WithdrawHeadlessWorldCell(*scene_));
            }

            void RequestSibling() const {
                Check(RequestHeadlessWorldCell(*scene_, sibling_));
            }

            void WithdrawFirstOccurrence() const {
                Check(WithdrawHeadlessWorldCell(*scene_, demand_.occurrence));
            }

            void ForceEvictFirstOccurrence() const {
                Check(ForceEvictHeadlessWorldCell(*scene_, demand_.occurrence));
            }

            Result<void> ProbeRequest() const {
                return RequestHeadlessWorldCell(*scene_, demand_);
            }

            Result<MountedWorldCellReadiness> FirstReadiness() const {
                return InspectHeadlessWorldCell(*scene_, demand_.occurrence);
            }

            std::optional<S::EntityRef> Find(const S::SceneObjectId object) const {
                const auto scene = InspectHeadlessScene(*scene_);
                REQUIRE(scene);
                return scene->Find(object);
            }

            Result<Math::WorldCoordinate64> WorldPosition(const S::EntityRef entity) const {
                const auto scene = InspectHeadlessScene(*scene_);
                const auto lease = InspectHeadlessWorldOrigin(*scene_);
                REQUIRE(scene);
                REQUIRE(lease);
                const auto origin = lease->Get();
                REQUIRE(origin.HasValue());
                return CaptureProjectSceneWorldPosition(*scene, entity, origin.Value().Origin());
            }

            /** @brief Reads the vertical position driven by the native fixture's ordinary gameplay callback. */
            std::int64_t ParentHeight() const {
                const auto parent = Find(parentObject_);
                REQUIRE(parent);
                const auto position = WorldPosition(*parent);
                REQUIRE(position.HasValue());
                return position.Value().Millimeters()[1];
            }

            const AI::DecisionGraphTestSupport::Probe &ReducedDecisions() const {
                REQUIRE(reduced_);
                return reduced_->decisions.probe;
            }

            void CheckTravelRefusal() {
                const auto *original = scene_;
                const std::array replacements{Network::World(Network::NetworkModeWorldKind::Standalone, runtime_.value + 1)};
                Check(host_->RequestTravel(replacements));
                static_cast<void>(RunFrame());
                const auto rejected = host_->TakeTravelFailure();
                REQUIRE(rejected);
                INFO(rejected->message);
                CHECK(rejected->code.Value() == W::WorldArtifactErrors::Unsupported.code.Value());
                REQUIRE(scene_ == original);
                REQUIRE(host_->Role(Network::NetworkModeWorldKind::Standalone, runtime_).HasValue());
                REQUIRE(host_->Role(Network::NetworkModeWorldKind::Standalone, replacements.front().scene).HasError());
            }

            bool Attached(const bool sibling = false) const {
                const auto scene = InspectHeadlessScene(*scene_);
                REQUIRE(scene);
                REQUIRE(scene->RuntimeId() == runtime_);
                REQUIRE(scene->Find(parentObject_));
                const auto &selected = sibling ? sibling_ : demand_;
                return S::FindStreamedSceneInstance(*scene,
                                                    {runtime_, selected.occurrence, selected.definition, S::SceneInstanceMode::Streamed},
                                                    sibling ? siblingIdentity_ : identity_, epoch_)
                    .has_value();
            }

            std::int64_t RunFrame() {
                clock_.Advance(Duration::FromMilliseconds(17));
                const auto start = std::chrono::steady_clock::now();
                const auto advanced = host_->RunFrame();
                const auto elapsed = std::chrono::steady_clock::now() - start;
                Check(advanced);
                return std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
            }

            std::int64_t UntilAttached(const bool expected, const bool sibling = false) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
                do {
                    const auto sample = RunFrame();
                    if (Attached(sibling) == expected)
                        return sample;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                } while (std::chrono::steady_clock::now() < deadline);
                FAIL("Standalone mounted frame did not publish the expected residency before the fixture deadline");
                return 0;
            }

        private:
            static void Check(const Result<void> &result) {
                if (result.HasError())
                    UNSCOPED_INFO(result.ErrorValue().code.Value() + " - " + result.ErrorValue().message);
                REQUIRE(result.HasValue());
            }

            static constexpr S::SceneRuntimeId runtime_{71};
            static constexpr S::SceneObjectId parentObject_{42};
            Fixture fixture_{false, false};
            S::SceneCellPayloadIdentity identity_;
            S::SceneCellPayloadIdentity siblingIdentity_;
            W::PartitionEpoch epoch_;
            CommittedWorldInitialCell demand_;
            CommittedWorldInitialCell sibling_;
            DeterministicClock clock_;
            JobSystem jobs_{{1, 4}};
            A::MemoryAssetProvider provider_;
            A::AssetRegistry registry_;
            A::AssetLoadService loads_{jobs_, provider_};
            HeadlessSceneLoadBoundary load_{{}, std::chrono::steady_clock::now() + std::chrono::seconds(30)};
            std::optional<MountedReducedPopulation> reduced_;
            std::optional<Error> startupError_;
            const Network::INetworkModeService *scene_{};
            std::unique_ptr<NetworkProductHost> host_;
        };

        /** @brief Prints observed frame quantiles without filtering out outliers or imposing machine-specific thresholds. */
        void PrintFrameSamples(const std::string_view stage, std::span<std::int64_t> samples) {
            std::ranges::sort(samples);
            const auto percentile = [&](const std::size_t percent) {
                return samples[(percent * samples.size() + 99) / 100 - 1];
            };
            std::cout << stage << ",samples=" << samples.size() << ",p50_ns=" << percentile(50) << ",p95_ns=" << percentile(95)
                      << ",p99_ns=" << percentile(99) << ",max_ns=" << samples.back() << '\n';
        }

        /** @brief Gives the two cells independent native colliders backed by the same verified material envelope. */
        void PopulateCellMaterial(Fixture &fixture, const A::AssetDependency &material) {
            for (std::size_t index = 0; index < fixture.entities.size(); ++index) {
                auto &entity = fixture.entities[index];
                const auto body = 100 + index;
                entity.components.rigidBody = S::RigidBodyComponent{.id = {10 + index}, .body = {body}};
                entity.components.colliders = {
                    Physics::Collider(20 + index, 200 + index, entity.object.value, body, material.id,
                                      S::PhysicsColliderSource{S::PhysicsAnalyticCollider{S::PhysicsSphereCollider{0.5F}}})};
                fixture.inputs[index].source.dependencies = {&material, 1};
            }
            const auto descriptor = Physics::PhysicsMaterialAsset::Create(
                {.id = Physics::PhysicsMaterialAssetId::FromAssetId(material.id), .sourceRevision = 1});
            REQUIRE(descriptor.HasValue());
            const auto encoded = Physics::EncodePhysicsMaterialAsset(descriptor.Value());
            REQUIRE(encoded.HasValue());
            const auto digest = ComputeSha256(encoded.Value());
            const auto bytes = A::EncodeCookedArtifact(
                {material.id, material.expectedType, fixture.Release().target, digest, digest, digest,
                 std::vector<std::uint8_t>(reinterpret_cast<const std::uint8_t *>(encoded.Value().data()),
                                           reinterpret_cast<const std::uint8_t *>(encoded.Value().data() + encoded.Value().size()))});
            REQUIRE(bytes.HasValue());
            fixture.baseArtifacts.push_back(bytes.Value());
            fixture.dependencyArtifacts.push_back({.id = material.id, .content = T::DigestOf(bytes.Value()), .revision = 1});
            const std::array chunks{A::AssetChunkDefinition{A::AssetChunkId::Parse("base").Value(),
                                                            A::AssetChunkKind::Base,
                                                            {Asset(4), Asset(5), Asset(6), Asset(7), material.id}}};
            auto packages = A::AssetChunkPlan::Create(chunks);
            REQUIRE(packages.HasValue());
            fixture.packages = std::move(packages).Value();
        }
    }  // namespace

    TEST_CASE("Mounted World streams a verified cell through the real structural cutoff and detaches only its occurrence",
              "[world_cook][native][mounted_world][live_cell][perception]") {
        /** @brief Observes only the exact sources admitted by the mounted Scene's spatial publication. */
        class SpatialObserver final : public AI::IPerceptionSenseProvider {
        public:
            Result<std::size_t> Evaluate(const AI::PerceptionSenseInput &input, const std::span<AI::PerceptionSenseSample> output,
                                         AI::AiWorkBudget &budget) override {
                for (std::size_t index = 0; index < input.candidates.size(); ++index) {
                    if (!budget.Consume())
                        return Result<std::size_t>::Failure(MakeError(AI::AIErrors::SchedulerBudgetExhausted));
                    output[index] = {static_cast<std::uint32_t>(index), true};
                }
                return Result<std::size_t>::Success(input.candidates.size());
            }
        };

        enum class InitialDemand {
            Attach,
            CancelAndRetry,
            Shutdown
        };
        const auto initialDemand = GENERATE(InitialDemand::Attach, InitialDemand::CancelAndRetry, InitialDemand::Shutdown);
        CAPTURE(static_cast<int>(initialDemand));
        const auto parentPoint = Math::WorldCoordinate64::FromMillimeters(-1000, 0, 0);
        const W::WorldSpatialAssignmentCandidate parent{Endpoint(3).address,
                                                        Endpoint(3).revision,
                                                        {parentPoint, parentPoint},
                                                        W::TestSupport::Layer(),
                                                        0};
        Fixture fixture{false, false, parent};
        const auto controller = AI::TestSupport::MakeFixture(813, 812, 101, 0);
        auto agentEntity = fixture.entities.front();
        agentEntity.components.aiAgent = controller.agent.agent;
        agentEntity.components.aiController = controller.agent.controller;
        auto &required = agentEntity.components.aiController->requiredCapabilities;
        required = required.Union(AI::AiCapabilitySet::Of(AI::AiCapability::Perception));
        agentEntity.parent = S::SceneObjectId{10};
        agentEntity.localTransform.translation.x = 0.25F;
        const std::array cellEntities{S::RuntimeEntityDefinition{.object = {10}, .localTransform = {.translation = {-1.0F, 0, 0}}},
                                      agentEntity};
        fixture.inputs.front().source.entities = cellEntities;
        fixture.objects.emplace_back(SpatialObjectBinding{Endpoint(3), fixture.inputs.front().expected.cell, {10}});
        const auto published = fixture.Publish();
        REQUIRE(published.HasValue());
        for (const auto &finding : published.Value().validation->findings)
            UNSCOPED_INFO(finding.cause.message);
        REQUIRE(published.Value().publication);
        const auto release = fixture.Release();
        const auto identity = fixture.inputs.front().expected;
        const CommittedWorldInitialCell request{identity.cell, {900}, identity.scene, identity.revision};
        const auto siblingIdentity = fixture.inputs.back().expected;
        const CommittedWorldInitialCell sibling{siblingIdentity.cell, {901}, siblingIdentity.scene, siblingIdentity.revision};
        const CommittedWorldSelection selection{release.targetRoot,
                                                release.target,
                                                published.Value().publication->manifestDigest,
                                                release.indexArtifact,
                                                release.dependencyArtifact,
                                                Math::WorldCoordinate64::FromMillimeters(0, 0, 0)};

        JobSystem jobs{JobSystemConfig{1, 4}};
        A::MemoryAssetProvider provider;
        A::AssetLoadService loads{jobs, provider};
        A::AssetRegistry registry;
        using AI::TestSupport::MakeIdentity;
        const AI::PerceptionDescriptorOrigin origin{AI::PerceptionDescriptorSourceKind::Native, MakeIdentity<AI::PerceptionProviderId>(91),
                                                    1};
        const auto sense = MakeIdentity<AI::SenseTypeId>(91);
        const auto stimulus = MakeIdentity<AI::StimulusTypeId>(92);
        const auto listener = MakeIdentity<AI::PerceptionListenerTypeId>(93);
        const auto capabilities = AI::PerceptionCapabilitySet::Of(AI::PerceptionCapability::SpatialCandidateQuery);
        const std::array senses{AI::SenseTypeDescriptor{sense, origin, "Spatial observation", capabilities}};
        const std::array stimuli{AI::StimulusTypeDescriptor{stimulus, origin, "Observation"}};
        const std::array listeners{AI::PerceptionListenerDescriptor{.identity = listener,
                                                                    .origin = origin,
                                                                    .displayName = "Spatial observer",
                                                                    .sense = sense,
                                                                    .stimuli = {{stimulus}},
                                                                    .stimulusCount = 1}};
        auto descriptors = AI::PerceptionDescriptorRegistry::Capture({senses, stimuli, listeners}, capabilities);
        REQUIRE(descriptors.HasValue());
        auto resident = AI::TestSupport::MakeFixture(815, 814, 101, 0);
        resident.agent.controller->requiredCapabilities = required;
        const AI::PerceptionBlackboardProjection keys{MakeIdentity<AI::BlackboardKeyId>(94), MakeIdentity<AI::BlackboardKeyId>(95)};
        const auto collection = [](const AI::BlackboardKeyId key, const AI::BlackboardValueKind kind) {
            return AI::BlackboardKeyDescriptor{.key = key,
                                               .kind = kind,
                                               .cardinality = AI::BlackboardValueCardinality::Collection,
                                               .maximumCollectionElements = 1,
                                               .defaultValue = AI::BlackboardValue{AI::BlackboardCollectionValue{.elementKind = kind}}};
        };
        const auto unrelated = resident.schema->Keys().front().key;
        const std::array schemaKeys{resident.schema->Keys().front(), collection(keys.sources, AI::BlackboardValueKind::EntityReference),
                                    collection(keys.positions, AI::BlackboardValueKind::WorldCoordinate)};
        auto schema = AI::BlackboardSchema::Capture(
            {MakeIdentity<AI::BlackboardSchemaId>(816), 1, AI::BlackboardUnknownValuePolicy::Reject, schemaKeys});
        REQUIRE(schema.HasValue());
        resident.schema = std::make_shared<const AI::BlackboardSchema>(std::move(schema).Value());
        resident.plan = AI::TestSupport::MakePlan(resident.schema, 817);
        resident.descriptor.decisionAsset = resident.plan->Asset();
        resident.descriptor.blackboardSchema = resident.schema;
        resident.descriptor.decisionPlan = resident.plan;
        resident.agent.controller->decisionAsset = resident.plan->Asset();
        resident.agent.controller->blackboardSchema = resident.schema->Identity();
        const auto perception = std::make_shared<const ProjectScenePerceptionPolicy>(
            ProjectScenePerceptionPolicy{.definition = {99},
                                         .revision = {1},
                                         .controllers = {{.controller = controller.descriptor.controller,
                                                          .listeners = {listener},
                                                          .sources = {sense}},
                                                         {.controller = resident.descriptor.controller,
                                                          .listeners = {listener},
                                                          .blackboardProjection = keys}}});
        auto catalog =
            BindProjectPerceptionEndpoints(*perception,
                                           std::make_shared<const AI::PerceptionDescriptorRegistry>(std::move(descriptors).Value()),
                                           std::array{controller.descriptor, resident.descriptor});
        REQUIRE(catalog.HasValue());
        const AI::PerceptionSenseFactory factory{.create = [](void *) -> AI::IPerceptionSenseProvider * {
            return new SpatialObserver;
        }, .destroy = [](void *, AI::IPerceptionSenseProvider *provider) noexcept {
            delete provider;
        }};
        const AI::PerceptionSenseRegistration registration{{senses.front(), stimuli.front(), sizeof(SpatialObserver), 2, 1}, factory};
        const auto generation =
            AI::PerceptionSenseGeneration::Capture(std::span{&registration, 1}, std::make_shared<std::atomic_bool>(true));
        REQUIRE(generation.HasValue());
        const AI::AiScenePerceptionExecution execution{.generation = generation.Value(),
                                                       .capabilities = capabilities,
                                                       .radiusMillimeters = 2000,
                                                       .visibleLayers = 1,
                                                       .workUnitsPerTick = 32};
        const auto positions = MakeProjectPerceptionPositionSources(perception);
        AI::PerceptionSpatialBroadphase spatial;
        auto createdAi = AI::AiSceneRuntime::Create();
        REQUIRE(createdAi.HasValue());
        auto ai = std::move(createdAi).Value();
        S::RuntimeSceneService scene{registry, loads, S::RuntimeSceneAssetLimits{}, S::SceneRuntimeId{101}};
        const AI::AiScenePerceptionActivationInput perceptionInput{spatial, {}, positions.scene, execution};
        REQUIRE(scene.AddActivationParticipant(std::make_unique<AI::AiSceneActivationParticipant>(ai, catalog.Value(), perceptionInput))
                    .HasValue());
        REQUIRE(scene
                    .AddStructuralParticipant(
                        ai.MakeStructuralParticipant(catalog.Value(),
                                                     AI::AiScenePerceptionGroupInput{.spatial = spatial,
                                                                                     .positionsWithHierarchy = positions.group}))
                    .HasValue());
        S::SceneDefinitionBuilder startup{{99}, {1}};
        startup.Add({.object = {42}, .components = {.aiAgent = resident.agent.agent, .aiController = resident.agent.controller}});
        auto definition = std::move(startup).Build();
        REQUIRE(definition.HasValue());
        const HeadlessSceneLoadBoundary boundary{{}, std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        REQUIRE(PrepareHeadlessSceneAtLoadBoundary(scene, std::move(definition).Value(), boundary).HasValue());
        REQUIRE(scene.ActiveScene());
        const auto root = scene.ActiveScene()->RuntimeId();
        const S::SceneInstanceAddress address{root, request.occurrence, request.definition, S::SceneInstanceMode::Streamed};
        const auto epoch = IdentityFrom<W::PartitionEpoch>(5);
        const auto attached = [&] {
            REQUIRE(scene.ActiveScene());
            REQUIRE(scene.ActiveScene()->RuntimeId() == root);
            REQUIRE(scene.ActiveScene()->Find({42}));
            return S::FindStreamedSceneInstance(*scene.ActiveScene(), address, identity, epoch).has_value();
        };

        auto prepared = MountedWorld::Prepare(NativeDurableFileSystem{}, selection, 5, scene);
        REQUIRE(prepared.HasValue());
        auto mount = std::move(prepared).Value();
        DeterministicClock clock;
        auto created = S::RuntimeHost::Create(clock);
        REQUIRE(created.HasValue());
        auto host = std::move(created).Value();
        auto driver = std::make_unique<MountedCellDriver>(*mount, scene);
        auto &progress = *driver;
        REQUIRE(host->AddParticipant(std::move(driver)).HasValue());
        REQUIRE(mount
                    ->BindLiveCell(host->DispatchSource(), jobs,
                                   {.maximumFrameNanoseconds = 20'000'000,
                                    .maximumUnitNanoseconds = 1'000'000,
                                    .maximumCellEntities = 4,
                                    .maximumResidentCells = 2})
                    .HasValue());
        REQUIRE(host->Startup().HasValue());
        W::TestSupport::RequireError(mount->AdvanceLiveCell({}), W::WorldArtifactErrors::Stale);
        const auto frame = [&] {
            clock.Advance(Duration::FromMilliseconds(17));
            REQUIRE(host->RunFrame().HasValue());
        };
        const auto until = [&](auto done) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            do {
                frame();
                if (done(progress.last))
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL("Mounted cell failed to settle before the fixture deadline");
        };
        const auto stage = [&](const Stage expected) {
            REQUIRE(progress.last.HasValue());
            REQUIRE(progress.last.Value() == expected);
        };

        REQUIRE_FALSE(attached());
        REQUIRE(mount->RequestLiveCell(request).HasValue());
        progress.probeDuplicate = true;
        frame();
        stage(Stage::Loading);
        REQUIRE(progress.duplicate);
        W::TestSupport::RequireError(*progress.duplicate, W::WorldArtifactErrors::Stale);
        REQUIRE_FALSE(attached());

        if (initialDemand == InitialDemand::Shutdown) {
            host->Shutdown();
            mount.reset();
            REQUIRE_FALSE(attached());
            return;
        }

        if (initialDemand == InitialDemand::CancelAndRetry) {
            REQUIRE(mount->WithdrawLiveCell().HasValue());
            until([&](const Result<Stage> &last) {
                return last.HasError();
            });
            W::TestSupport::RequireError(progress.last, W::WorldArtifactErrors::Cancelled);
            REQUIRE_FALSE(attached());
            REQUIRE(mount->RequestLiveCell(request).HasValue());
            frame();
            stage(Stage::Loading);
        }

        until([](const Result<Stage> &last) {
            return last.HasError() || last.Value() != Stage::Loading;
        });
        stage(Stage::Prepared);
        REQUIRE_FALSE(attached());
        frame();
        stage(Stage::Attaching);
        REQUIRE(attached());
        frame();
        stage(Stage::Active);
        const auto capability = ai.CapabilityAtSafePoint();
        const auto authoredAgent = controller.agent.agent.agent;
        const auto original = capability.ResolveAgent(authoredAgent);
        REQUIRE(original.HasValue());
        const auto originalOwner = capability.ResolveAgentOwner(original.Value());
        REQUIRE(originalOwner.HasValue());
        const auto originalSpatial = spatial.Current();
        REQUIRE(originalSpatial);
        CHECK(originalSpatial->ListenerCount() == 2);
        CHECK(originalSpatial->SourceCount() == 1);
        const auto originalPosition = originalSpatial->ListenerPosition(originalOwner.Value());
        REQUIRE(originalPosition.HasValue());
        CHECK(originalPosition.Value() == Math::WorldCoordinate64::FromMillimeters(-750, 0, 0));
        const auto cellReadiness = mount->InspectLiveCell(request.occurrence);
        REQUIRE(cellReadiness.HasValue());
        CHECK(cellReadiness.Value().geometryVisible);
        CHECK(cellReadiness.Value().navigation == MountedWorldCellNavigationReadiness::NotDeclared);
        const auto originalScene = scene.ActiveScene();
        REQUIRE(originalScene);
        const auto observer = originalScene->Find({42});
        REQUIRE(observer);
        const auto observerAgent = capability.ResolveAgent(resident.agent.agent.agent);
        REQUIRE(observerAgent.HasValue());
        const auto trueValue = AI::BlackboardValue{AI::BlackboardScalarValue{true}};
        auto opened = capability.BeginBlackboardWrite(observerAgent.Value());
        REQUIRE(opened.HasValue());
        auto write = std::move(opened).Value();
        REQUIRE(write.Stage({unrelated, trueValue}).HasValue());
        REQUIRE(capability.CommitBlackboardWrite(observerAgent.Value(), std::move(write)).HasValue());
        const auto snapshot = [&]() {
            auto captured = ai.CaptureDecisionSnapshotAtSafePoint(observerAgent.Value());
            REQUIRE(captured.HasValue());
            return std::move(captured).Value();
        };
        const auto checkUnrelated = [&](const AI::BlackboardSnapshot &board) {
            const auto value = board.Read(unrelated);
            REQUIRE(value.HasValue());
            CHECK(value.Value() == trueValue);
        };
        const auto checkProjection = [&](const AI::BlackboardSnapshot &board, const std::optional<S::EntityRef> source) {
            const auto sources = board.Read(keys.sources);
            const auto positions = board.Read(keys.positions);
            REQUIRE(sources.HasValue());
            REQUIRE(positions.HasValue());
            REQUIRE(sources.Value());
            REQUIRE(positions.Value());
            const auto &sourceList = std::get<AI::BlackboardCollectionValue>(*sources.Value());
            const auto &positionList = std::get<AI::BlackboardCollectionValue>(*positions.Value());
            REQUIRE(sourceList.count == static_cast<std::size_t>(source.has_value()));
            REQUIRE(positionList.count == sourceList.count);
            if (source) {
                CHECK(std::get<AI::BlackboardStoredEntityReference>(sourceList.elements[0]) ==
                      AI::BlackboardStoredEntityReference{source->runtime.value, source->entity.index, source->entity.generation});
                CHECK(std::get<Math::WorldCoordinate64>(positionList.elements[0]) == originalPosition.Value());
            }
            checkUnrelated(board);
        };
        const auto initialBoard = snapshot();
        checkProjection(initialBoard, std::nullopt);
        const auto quantum = Duration::FromNanoseconds(execution.memory.fixedStep.count());
        REQUIRE(ai.PollPerceptionAtSensePoll(*originalScene, spatial, 1, quantum).HasValue());
        const auto observed = ai.ReadPerceptionAtSafePoint(*originalScene, *observer);
        REQUIRE(observed.HasValue());
        REQUIRE(observed.Value().count == 1);
        const auto originalSource = AI::ProjectPerceptionSource(originalOwner.Value());
        CHECK(observed.Value().entries[0].key.source == originalSource);
        CHECK(observed.Value().entries[0].firstSensedTick == 1);
        const auto stagedBoard = snapshot();
        CHECK(stagedBoard.CapturedRevision() == initialBoard.CapturedRevision());
        checkProjection(stagedBoard, std::nullopt);
        REQUIRE(ai.PublishPerceptionBlackboardsAtBlackboardSync(*originalScene, spatial, 1).HasValue());
        const auto firstBoard = snapshot();
        CHECK(firstBoard.CapturedRevision() == initialBoard.CapturedRevision() + 1);
        checkProjection(firstBoard, originalOwner.Value());
        const auto originalFence = cellReadiness.Value().fence;
        CHECK(mount->IsLiveRegionPublished(*originalScene, request.occurrence, originalFence));
        CHECK_FALSE(mount->IsLiveRegionPublished(*originalScene, sibling.occurrence, originalFence));
        const auto originalPolicy = originalSpatial->ReadPolicyAuthorization();
        REQUIRE(originalPolicy->IsCurrent());
        const auto originalLifetime = capability.CaptureAgentLifetime(original.Value());
        REQUIRE(originalLifetime.HasValue());
        const auto taskId = AI::TestSupport::MakeIdentity<AI::TaskId>(814);
        const auto originalTask = ai.StartTaskAtSafePoint(original.Value(), taskId);
        REQUIRE(originalTask.HasValue());
        REQUIRE(ai.Find(original.Value()).Value().hasRunningTask);
        CHECK_FALSE(originalLifetime.Value().IsCancellationRequested());

        const S::SceneInstanceAddress siblingAddress{root, sibling.occurrence, sibling.definition, S::SceneInstanceMode::Streamed};
        const auto siblingAttached = [&] {
            REQUIRE(scene.ActiveScene());
            return S::FindStreamedSceneInstance(*scene.ActiveScene(), siblingAddress, siblingIdentity, epoch).has_value();
        };
        REQUIRE(mount->RequestLiveCell(request).HasError());
        REQUIRE(mount->RequestLiveCell(sibling).HasValue());
        REQUIRE(mount->WithdrawLiveCell().HasError());
        until([](const Result<Stage> &last) {
            return last.HasError() || last.Value() == Stage::Active;
        });
        stage(Stage::Active);
        REQUIRE(attached());
        REQUIRE(siblingAttached());
        REQUIRE(scene.ActiveScene());
        REQUIRE(ai.PublishPerceptionBlackboardsAtBlackboardSync(*scene.ActiveScene(), spatial, 1).HasValue());
        const auto beforeWithdrawal = snapshot();
        checkProjection(beforeWithdrawal, originalOwner.Value());
        REQUIRE(ai.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
        const auto scheduler = ai.TaskSchedulerAtSafePoint();
        REQUIRE(scheduler.HasValue());
        const auto image = std::make_shared<int>(1);
        const auto oldDecision = std::make_shared<AI::SchedulerTestSupport::Probe>();
        REQUIRE(ai.RegisterDecisionAtSafePoint(original.Value(), {}, image, oldDecision).HasValue());
        REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
        REQUIRE(oldDecision->intents == 1);
        REQUIRE(mount->WithdrawLiveCell(request.occurrence).HasValue());
        frame();
        stage(Stage::Retiring);
        REQUIRE_FALSE(attached());
        REQUIRE(siblingAttached());
        REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());
        CHECK(oldDecision->cancelled == 1);
        CHECK(oldDecision->committed == 0);
        CHECK(originalLifetime.Value().IsCancellationRequested());
        CHECK_FALSE(originalPolicy->IsCurrent());
        REQUIRE(spatial.Current());
        CHECK(spatial.Current()->ListenerCount() == 1);
        CHECK(spatial.Current()->SourceCount() == 0);
        CHECK(spatial.Current()->ListenerPosition(originalOwner.Value()).HasError());
        CHECK(capability.ResolveAgent(authoredAgent).HasError());
        CHECK(capability.CompleteTask(original.Value(), originalTask.Value()).HasError());
        REQUIRE(scene.ActiveScene());
        CHECK(scene.ActiveScene()->Find({42}) == observer);
        const auto withdrawnMemory = ai.ReadPerceptionAtSafePoint(*scene.ActiveScene(), *observer);
        REQUIRE(withdrawnMemory.HasValue());
        CHECK(withdrawnMemory.Value().count == 0);
        CHECK(scene.ActiveScene()->Get(originalOwner.Value()).HasError());
        W::TestSupport::RequireError(beforeWithdrawal.Read(keys.sources), AI::AIErrors::BlackboardInstanceStale);
        W::TestSupport::RequireError(beforeWithdrawal.Read(keys.positions), AI::AIErrors::BlackboardInstanceStale);
        checkUnrelated(beforeWithdrawal);
        REQUIRE(ai.PollPerceptionAtSensePoll(*scene.ActiveScene(), spatial, 2, quantum).HasValue());
        REQUIRE(ai.PublishPerceptionBlackboardsAtBlackboardSync(*scene.ActiveScene(), spatial, 2).HasValue());
        const auto withdrawnBoard = snapshot();
        CHECK(withdrawnBoard.CapturedRevision() == beforeWithdrawal.CapturedRevision() + 1);
        checkProjection(withdrawnBoard, std::nullopt);
        CHECK_FALSE(mount->IsLiveRegionPublished(*scene.ActiveScene(), request.occurrence, originalFence));
        frame();
        stage(Stage::Active);
        REQUIRE(mount->WithdrawLiveCell(request.occurrence).HasError());
        REQUIRE(mount->WithdrawLiveCell().HasValue());
        frame();
        stage(Stage::Retiring);
        REQUIRE_FALSE(siblingAttached());
        frame();
        stage(Stage::Idle);
        REQUIRE_FALSE(attached());
        REQUIRE_FALSE(siblingAttached());

        REQUIRE(mount->RequestLiveCell(request).HasValue());
        until([](const Result<Stage> &last) {
            return last.HasError() || last.Value() == Stage::Active;
        });
        stage(Stage::Active);
        REQUIRE(attached());
        const auto freshRegion = mount->InspectLiveCell(request.occurrence);
        REQUIRE(freshRegion.HasValue());
        REQUIRE(scene.ActiveScene());
        CHECK(mount->IsLiveRegionPublished(*scene.ActiveScene(), request.occurrence, freshRegion.Value().fence));
        CHECK_FALSE(mount->IsLiveRegionPublished(*scene.ActiveScene(), request.occurrence, originalFence));
        CHECK_FALSE(mount->IsLiveRegionPublished(*originalScene, request.occurrence, freshRegion.Value().fence));
        const auto replacement = capability.ResolveAgent(authoredAgent);
        REQUIRE(replacement.HasValue());
        CHECK(replacement.Value() != original.Value());
        const auto replacementOwner = capability.ResolveAgentOwner(replacement.Value());
        REQUIRE(replacementOwner.HasValue());
        CHECK(replacementOwner.Value() != originalOwner.Value());
        REQUIRE(spatial.Current());
        CHECK(spatial.Current()->ListenerCount() == 2);
        CHECK(spatial.Current()->SourceCount() == 1);
        CHECK(spatial.Current()->ListenerPosition(originalOwner.Value()).HasError());
        const auto replacementPosition = spatial.Current()->ListenerPosition(replacementOwner.Value());
        REQUIRE(replacementPosition.HasValue());
        CHECK(replacementPosition.Value() == originalPosition.Value());
        CHECK(scene.ActiveScene()->Find({42}) == observer);
        const auto beforeReacquisition = ai.ReadPerceptionAtSafePoint(*scene.ActiveScene(), *observer);
        REQUIRE(beforeReacquisition.HasValue());
        CHECK(beforeReacquisition.Value().count == 0);
        REQUIRE(scene.ActiveScene()->Find(agentEntity.object) == replacementOwner.Value());
        REQUIRE(ai.PollPerceptionAtSensePoll(*scene.ActiveScene(), spatial, 3, quantum).HasValue());
        const auto reacquired = ai.ReadPerceptionAtSafePoint(*scene.ActiveScene(), *observer);
        REQUIRE(reacquired.HasValue());
        REQUIRE(reacquired.Value().count == 1);
        const auto &currentStimulus = reacquired.Value().entries[0];
        CHECK(currentStimulus.key.source == AI::ProjectPerceptionSource(replacementOwner.Value()));
        CHECK(currentStimulus.key.source != originalSource);
        CHECK(currentStimulus.firstSensedTick == 3);
        CHECK(snapshot().CapturedRevision() == withdrawnBoard.CapturedRevision());
        REQUIRE(ai.PublishPerceptionBlackboardsAtBlackboardSync(*scene.ActiveScene(), spatial, 3).HasValue());
        const auto replacementBoard = snapshot();
        CHECK(replacementBoard.CapturedRevision() == withdrawnBoard.CapturedRevision() + 1);
        checkProjection(replacementBoard, replacementOwner.Value());
        W::TestSupport::RequireError(beforeWithdrawal.Read(keys.sources), AI::AIErrors::BlackboardInstanceStale);
        W::TestSupport::RequireError(beforeWithdrawal.Read(keys.positions), AI::AIErrors::BlackboardInstanceStale);
        CHECK_FALSE(ai.Find(replacement.Value()).Value().hasRunningTask);
        CHECK(capability.CompleteTask(replacement.Value(), originalTask.Value()).HasError());
        CHECK(capability.CompleteTask(original.Value(), originalTask.Value()).HasError());
        CHECK(originalLifetime.Value().IsCancellationRequested());
        const auto newDecision = std::make_shared<AI::SchedulerTestSupport::Probe>();
        REQUIRE(ai.RegisterDecisionAtSafePoint(replacement.Value(), {}, image, newDecision).HasValue());
        REQUIRE(scheduler.Value()->EvaluateAtDecision(2).HasValue());
        REQUIRE(scheduler.Value()->CommitAtIntentDispatch(2).HasValue());
        CHECK(newDecision->committed == 1);
        CHECK(oldDecision->cancelled == 1);
    }

    TEST_CASE("Mounted headless World transfers reduced agents as the streamed anchor moves",
              "[world_cook][native][mounted_world][live_cell][product][reduced-population]") {
        using Population = MountedReducedPopulation;
        std::optional<GameplayWorldSelection> gameplay;
        std::optional<NativeDecisionCounters> native;
        bool limitCanonicalPopulation = false;
        SECTION("with only Scene and AI owners") {}
        SECTION("one canonical slot bounds two nearby promotion candidates") {
            limitCanonicalPopulation = true;
        }
        SECTION("with a selected native Gameplay owner") {
            gameplay.emplace();
            gameplay->moduleId = "game.tests";
            gameplay->nativeArtifact = HORO_TEST_GAME_MODULE_PATH;
            gameplay->moduleRetirements = std::make_shared<Gameplay::GameModuleRetirementQueue>();
            std::ifstream revision{HORO_TEST_GAME_MODULE_REVISION_PATH};
            REQUIRE((revision >> gameplay->descriptorRevision));
        }
        SECTION("with controllers declared only in the reduced population and compiled from the selected native image") {
            gameplay.emplace();
            gameplay->moduleId = "game.ai.tests";
            gameplay->nativeArtifact = HORO_TEST_AI_MODULE_PATH;
            gameplay->moduleRetirements = std::make_shared<Gameplay::GameModuleRetirementQueue>();
            std::ifstream revision{HORO_TEST_AI_MODULE_REVISION_PATH};
            REQUIRE((revision >> gameplay->descriptorRevision));
            native.emplace(gameplay->nativeArtifact);
        }
        MountedCellProduct product{true, false, 1, true, gameplay, native.has_value(), limitCanonicalPopulation};
        const auto starts = [&] {
            return native ? native->Starts() : product.ReducedDecisions().starts;
        };
        const auto initialHeight = product.ParentHeight();
        REQUIRE_FALSE(product.Find(Population::Anchor));
        REQUIRE_FALSE(product.Find(Population::Agent));
        product.Request();
        static_cast<void>(product.UntilAttached(true));
        for (int frame = 0; frame < 3; ++frame)
            static_cast<void>(product.RunFrame());
        const auto leftAnchor = product.Find(Population::Anchor);
        REQUIRE(leftAnchor);
        const auto leftPosition = product.WorldPosition(*leftAnchor);
        REQUIRE(leftPosition.HasValue());
        CHECK(leftPosition.Value() == Math::WorldCoordinate64::FromMillimeters(-1000, 0, 0));
        const auto first = product.Find(Population::Agent);
        REQUIRE(first);
        REQUIRE_FALSE(product.Find(Population::DistantAgent));
        REQUIRE(starts() == 1);
        CHECK(product.WorldPosition(*first).Value() == Math::WorldCoordinate64::FromMillimeters(-1000, 0, 0));
        if (gameplay && !native)
            CHECK(product.ParentHeight() < initialHeight);
        if (limitCanonicalPopulation) {
            for (int frame = 0; frame < 4; ++frame)
                static_cast<void>(product.RunFrame());
            CHECK(product.Find(Population::Agent) == first);
            CHECK_FALSE(product.Find(Population::DistantAgent));
            CHECK(starts() == 1);
            return;
        }

        product.Withdraw();
        static_cast<void>(product.UntilAttached(false));
        static_cast<void>(product.RunFrame());
        CHECK_FALSE(product.Find(Population::Anchor));
        CHECK(product.Find(Population::Agent) == first);
        product.RequestSibling();
        static_cast<void>(product.UntilAttached(true, true));
        for (int frame = 0; frame < 3; ++frame)
            static_cast<void>(product.RunFrame());
        REQUIRE(product.Find(Population::Anchor));
        CHECK_FALSE(product.Find(Population::Agent));

        product.Withdraw();
        static_cast<void>(product.UntilAttached(false, true));
        static_cast<void>(product.RunFrame());
        product.Request();
        static_cast<void>(product.UntilAttached(true));
        for (int frame = 0; frame < 3; ++frame)
            static_cast<void>(product.RunFrame());
        const auto replacement = product.Find(Population::Agent);
        REQUIRE(replacement);
        CHECK(replacement != first);
        CHECK(product.WorldPosition(*replacement).Value() == Math::WorldCoordinate64::FromMillimeters(-1000, 0, 0));
        CHECK(starts() == 2);
        CHECK_FALSE(product.Find(Population::DistantAgent));
    }

    TEST_CASE("Mounted headless World rejects its own reduced template as the simulation anchor",
              "[world_cook][native][mounted_world][live_cell][product][reduced-population]") {
        MountedCellProduct product{true, false, 1, true, std::nullopt, false, false, nullptr, MountedReducedPopulation::Agent};
        CHECK(product.ReducedDecisions().starts == 0);
        REQUIRE(product.StartupError());
        CHECK(product.StartupError()->domain.Value() == AI::AIErrors::SceneActivationInvalid.domain.Value());
        CHECK(product.StartupError()->code.Value() == AI::AIErrors::SceneActivationInvalid.code.Value());
    }

    TEST_CASE("Standalone cooked AI admits the exact controller authored only in the selected World cell",
              "[world_cook][native][mounted_world][product][cell-decision]") {
        using Admission = MountedCellDecision::Admission;
        const auto mode = GENERATE(Admission::Initial, Admission::Live, Admission::UnknownController, Admission::SiblingCell);
        CAPTURE(static_cast<int>(mode));
        MountedCellDecision fixture{mode};
        MountedCellProduct product{fixture};
        if (mode == Admission::UnknownController || mode == Admission::SiblingCell) {
            REQUIRE(product.StartupError());
            CHECK(product.StartupError()->code.Value() == AI::AIErrors::ControllerDescriptorMissing.code.Value());
            CHECK(fixture.decisions.probe.starts == 0);
            return;
        }
        if (product.StartupError())
            UNSCOPED_INFO(product.StartupError()->message);
        REQUIRE_FALSE(product.StartupError());
        const auto root = product.Find({42});
        REQUIRE(root);
        static_cast<void>(product.UntilAttached(true));
        static_cast<void>(product.RunFrame());
        const auto member = product.Find({11});
        REQUIRE(member);
        REQUIRE(fixture.decisions.probe.starts == 1);
        const auto retired = fixture.decisions.probe.continuation;
        REQUIRE(retired.IsCurrent());
        if (mode == Admission::Initial)
            return;

        product.Withdraw();
        static_cast<void>(product.UntilAttached(false));
        CHECK_FALSE(retired.IsCurrent());
        CHECK(fixture.decisions.probe.aborts == 1);
        CHECK(fixture.decisions.probe.cleanups == 1);
        CHECK(product.Find({42}) == root);
        {
            INFO("Releasing the old mount reservation after structural detachment");
            static_cast<void>(product.RunFrame());
        }
        {
            INFO("Admitting the same authored cell through a fresh mount reservation");
            product.Request();
            static_cast<void>(product.UntilAttached(true));
        }
        static_cast<void>(product.RunFrame());
        const auto replacement = product.Find({11});
        REQUIRE(replacement);
        CHECK(replacement != member);
        CHECK(product.Find({42}) == root);
        CHECK(fixture.decisions.probe.starts == 2);
        CHECK(fixture.decisions.probe.continuation.IsCurrent());
        CHECK_FALSE(retired.IsCurrent());
    }

    TEST_CASE("Standalone mounted CoreEcs demand starts in the product frame and withdraws through the same Scene owner",
              "[world_cook][native][mounted_world][live_cell][product]") {
        SECTION("Legacy mounted worlds stay idle and refuse live demand") {
            MountedCellProduct product{false, false};
            W::TestSupport::RequireError(product.ProbeRequest(), W::WorldArtifactErrors::Stale);
            static_cast<void>(product.RunFrame());
            REQUIRE_FALSE(product.Attached());
        }
        SECTION("An explicitly selected first demand is deferred until real frames, with retirement and fresh demand") {
            MountedCellProduct product{true, true};
            REQUIRE_FALSE(product.Attached());
            static_cast<void>(product.UntilAttached(true));
            static_cast<void>(product.RunFrame());  // Reconcile the exact positive Scene receipt.
            const auto before = product.FirstReadiness();
            REQUIRE(before.HasValue());
            CHECK(before.Value().geometryVisible);
            CHECK(before.Value().navigation == MountedWorldCellNavigationReadiness::NotDeclared);
            product.Withdraw();
            static_cast<void>(product.UntilAttached(false));
            static_cast<void>(product.RunFrame());  // Acknowledge retirement before issuing a fresh generation.
            W::TestSupport::RequireError(product.FirstReadiness(), W::WorldArtifactErrors::Stale);
            product.Request();
            static_cast<void>(product.UntilAttached(true));
            const auto after = product.FirstReadiness();
            REQUIRE(after.HasValue());
            CHECK(after.Value().geometryVisible);
            CHECK(after.Value().fence.generation > before.Value().fence.generation);
        }
        SECTION("An in-frame replacement cannot drain a live mounted worker or revoke its parent") {
            MountedCellProduct product{true, true};
            REQUIRE_FALSE(product.Attached());
            product.CheckTravelRefusal();
            static_cast<void>(product.UntilAttached(true));
        }
        SECTION("Configured standalone hosts can withdraw an exact occurrence while its sibling stays published") {
            MountedCellProduct product{true, true, 2};
            static_cast<void>(product.UntilAttached(true));
            static_cast<void>(product.RunFrame());  // Reconcile the first positive Scene receipt.
            product.RequestSibling();
            static_cast<void>(product.UntilAttached(true, true));
            static_cast<void>(product.RunFrame());
            product.WithdrawFirstOccurrence();
            static_cast<void>(product.UntilAttached(false));
            REQUIRE(product.Attached(true));
        }
        SECTION("The authoritative standalone facade can force retirement of an exact resident occurrence") {
            MountedCellProduct product{true, true};
            static_cast<void>(product.UntilAttached(true));
            static_cast<void>(product.RunFrame());
            product.ForceEvictFirstOccurrence();
            static_cast<void>(product.UntilAttached(false));
        }
    }

    TEST_CASE("Mounted prepared asset charges drain when the parent unloads before attachment",
              "[world_cook][native][mounted_world][live_cell][assets]") {
        Fixture fixture{false, false};
        const A::AssetDependency mesh{Asset(8), T::Type("core.mesh")};
        fixture.inputs.front().source.dependencies = {&mesh, 1};
        fixture.baseArtifacts.push_back(T::MakePayload(mesh.id, 16));
        fixture.dependencyArtifacts.push_back({mesh.id, T::DigestOf(fixture.baseArtifacts.front()), 1, {}});
        fixture.packages = Fixture::Packages(true);
        const auto published = fixture.Publish();
        REQUIRE(published.HasValue());
        REQUIRE(published.Value().publication);
        const auto release = fixture.Release();
        const auto identity = fixture.inputs.front().expected;
        const CommittedWorldInitialCell request{identity.cell, {900}, identity.scene, identity.revision};
        const auto bytes = fixture.baseArtifacts.front().size();
        const MountedWorldLiveLimits limits{20'000'000, 1'000'000, 4, 1, bytes, 1};
        const CommittedWorldSelection selection{release.targetRoot,
                                                release.target,
                                                published.Value().publication->manifestDigest,
                                                release.indexArtifact,
                                                release.dependencyArtifact,
                                                Math::WorldCoordinate64::FromMillimeters(0, 0, 0),
                                                {},
                                                CommittedWorldLiveSelection{limits, std::nullopt}};
        JobSystem jobs{JobSystemConfig{1, 4}};
        A::MemoryAssetProvider provider;
        A::AssetLoadService loads{jobs, provider};
        A::AssetRegistry registry;
        const A::AssetRecord record{mesh.id, mesh.expectedType, ProjectPath::Parse("assets/cell.obj").Value(),
                                    ProjectPath::Parse("assets/cell.obj.horo").Value()};
        REQUIRE(registry.Publish({record}).status == A::AssetRegistryBuildStatus::Complete);
        S::RuntimeSceneService scene{registry, loads, S::RuntimeSceneAssetLimits{}, S::SceneRuntimeId{101}};
        const auto definition = S::SceneDefinitionBuilder{{99}, {1}}.Build().Value();
        const HeadlessSceneLoadBoundary boundary{{}, std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        REQUIRE(PrepareHeadlessSceneAtLoadBoundary(scene, definition, boundary).HasValue());
        auto mount = MountedWorld::Prepare(NativeDurableFileSystem{}, selection, 5, scene).Value();
        DeterministicClock clock;
        auto host = S::RuntimeHost::Create(clock).Value();
        auto driver = std::make_unique<MountedCellDriver>(*mount, scene);
        auto &progress = *driver;
        REQUIRE(host->AddParticipant(std::move(driver)).HasValue());
        REQUIRE(mount->BindLiveCell(host->DispatchSource(), jobs, limits, registry.Snapshot()).HasValue());
        REQUIRE(host->Startup().HasValue());
        const auto frame = [&] {
            clock.Advance(Duration::FromMilliseconds(17));
            REQUIRE(host->RunFrame().HasValue());
        };
        REQUIRE(mount->RequestLiveCell(request).HasValue());
        frame();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (progress.last.HasValue() && progress.last.Value() == Stage::Loading && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            frame();
        }
        REQUIRE(progress.last.HasValue());
        REQUIRE(progress.last.Value() == Stage::Prepared);
        REQUIRE(mount->InspectLiveAssetBytes().Value() == bytes);

        progress.advanceMount = false;
        REQUIRE(scene.QueueUnload().HasValue());
        frame();
        REQUIRE_FALSE(scene.ActiveScene());
        const bool withdraw = GENERATE(false, true);
        if (withdraw)
            REQUIRE(mount->WithdrawLiveCell(request.occurrence).HasValue());
        progress.advanceMount = true;
        frame();
        W::TestSupport::RequireError(progress.last, withdraw ? W::WorldArtifactErrors::Cancelled : W::WorldArtifactErrors::Stale);
        CHECK(mount->InspectLiveAssetBytes().Value() == 0);
        frame();
        REQUIRE(progress.last.HasValue());
        CHECK(progress.last.Value() == Stage::Idle);
    }

    TEST_CASE("Mounted live cells charge one committed allocation and retire it after the last native detach",
              "[world_cook][native][mounted_world][live_cell]") {
        auto runtime = Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Canonical);
        if (runtime.HasError() && runtime.ErrorValue().code.Value() == Physics::PhysicsErrors::CapabilityUnavailable.code.Value())
            SKIP("The native Physics provider is omitted from this test build.");
        REQUIRE(runtime.HasValue());
        const A::AssetDependency material{Asset(9), Physics::AssetType()};
        Fixture fixture{false, false};
        PopulateCellMaterial(fixture, material);
        const auto published = fixture.Publish();
        if (published.HasError())
            UNSCOPED_INFO(published.ErrorValue().code.Value() << ": " << published.ErrorValue().message);
        REQUIRE(published.HasValue());
        REQUIRE(published.Value().publication);
        const auto release = fixture.Release();
        const auto identity = fixture.inputs.front().expected;
        const CommittedWorldInitialCell request{identity.cell, {900}, identity.scene, identity.revision};
        const auto siblingIdentity = fixture.inputs.back().expected;
        const CommittedWorldInitialCell sibling{siblingIdentity.cell, {901}, siblingIdentity.scene, siblingIdentity.revision};
        const auto bytes = fixture.baseArtifacts.front().size();
        MountedWorldLiveLimits limits{20'000'000, 1'000'000, 4, 1, bytes, 2};
        bool expectCapacity{};
        bool retainReader{};
        bool replaceRegistry{};
        SECTION("One byte less than the exact envelope never publishes resources or native bodies") {
            --limits.maximumCellAssetBytes;
            expectCapacity = true;
        }
        SECTION("Both live cells share the complete envelope through exact native detach receipts") {
            // The configured budget and reader lifetime are used as-is for the normal detach sequence.
        }
        SECTION("A remaining payload pin delays budget credit after the last native detach") {
            retainReader = true;
        }
        SECTION("Registry replacement cannot block retirement of the previously admitted allocation") {
            replaceRegistry = true;
        }
        const CommittedWorldSelection selection{release.targetRoot,
                                                release.target,
                                                published.Value().publication->manifestDigest,
                                                release.indexArtifact,
                                                release.dependencyArtifact,
                                                Math::WorldCoordinate64::FromMillimeters(0, 0, 0),
                                                {},
                                                CommittedWorldLiveSelection{limits, std::nullopt}};
        JobSystem jobs{JobSystemConfig{1, 4}};
        A::MemoryAssetProvider provider;
        A::AssetLoadService loads{jobs, provider};
        A::AssetRegistry registry;
        REQUIRE(registry.Publish({Physics::Record(material.id, material.expectedType)}).status == A::AssetRegistryBuildStatus::Complete);
        Physics::PhysicsSceneActivationAuthority authority;
        ScenePhysicsHost native;
        S::RuntimeSceneService scene{registry, loads, S::RuntimeSceneAssetLimits{}, S::SceneRuntimeId{101}};
        auto activation = native.MakeParticipant(*runtime.Value(), authority, Physics::Settings());
        REQUIRE(activation.HasValue());
        REQUIRE(scene.AddActivationParticipant(std::move(activation).Value()).HasValue());
        auto structural = native.MakeStructuralParticipant();
        REQUIRE(structural.HasValue());
        REQUIRE(scene.AddStructuralParticipant(std::move(structural).Value()).HasValue());
        S::SceneDefinitionBuilder startup{{99}, {1}};
        startup.Add({.object = {42}});
        auto definition = std::move(startup).Build();
        REQUIRE(definition.HasValue());
        const HeadlessSceneLoadBoundary boundary{{}, std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        REQUIRE(PrepareHeadlessSceneAtLoadBoundary(scene, std::move(definition).Value(), boundary).HasValue());
        REQUIRE(scene.ActiveScene());
        const auto root = scene.ActiveScene()->RuntimeId();
        const S::SceneInstanceAddress address{root, request.occurrence, request.definition, S::SceneInstanceMode::Streamed};
        const S::SceneInstanceAddress siblingAddress{root, sibling.occurrence, sibling.definition, S::SceneInstanceMode::Streamed};
        const auto epoch = IdentityFrom<W::PartitionEpoch>(5);
        const auto attached = [&] {
            REQUIRE(scene.ActiveScene());
            REQUIRE(scene.ActiveScene()->Find({42}));
            return S::FindStreamedSceneInstance(*scene.ActiveScene(), address, identity, epoch);
        };
        const auto bodyCount = [&] {
            const auto scope = native.Borrow();
            REQUIRE(scope.HasValue());
            const auto observed = scope.Value().physics.ReadSceneActivation();
            REQUIRE(observed.HasValue());
            return observed.Value().staticBodies;
        };
        const auto siblingAttached = [&] {
            REQUIRE(scene.ActiveScene());
            return S::FindStreamedSceneInstance(*scene.ActiveScene(), siblingAddress, siblingIdentity, epoch);
        };
        auto prepared = MountedWorld::Prepare(NativeDurableFileSystem{}, selection, 5, scene);
        REQUIRE(prepared.HasValue());
        auto mount = std::move(prepared).Value();
        DeterministicClock clock;
        auto created = S::RuntimeHost::Create(clock);
        REQUIRE(created.HasValue());
        auto host = std::move(created).Value();
        auto driver = std::make_unique<MountedCellDriver>(*mount, scene);
        const auto &progress = *driver;
        REQUIRE(host->AddParticipant(std::move(driver)).HasValue());
        REQUIRE(mount->BindLiveCell(host->DispatchSource(), jobs, limits, registry.Snapshot()).HasValue());
        REQUIRE(host->Startup().HasValue());
        REQUIRE(bodyCount() == 0);
        REQUIRE(mount->RequestLiveCell(request).HasValue());
        const auto frame = [&] {
            clock.Advance(Duration::FromMilliseconds(17));
            REQUIRE(host->RunFrame().HasValue());
        };
        const auto load = [&] {
            frame();
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (progress.last.HasValue() && progress.last.Value() == Stage::Loading && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                frame();
            }
        };
        const auto chargedBytes = [&] {
            const auto charged = mount->InspectLiveAssetBytes();
            REQUIRE(charged.HasValue());
            return charged.Value();
        };
        load();
        if (expectCapacity) {
            W::TestSupport::RequireError(progress.last, S::SceneCellPayloadErrors::CapacityExceeded);
            CHECK_FALSE(attached());
            CHECK(bodyCount() == 0);
            CHECK(chargedBytes() == 0);
            return;
        }
        REQUIRE(progress.last.HasValue());
        REQUIRE(progress.last.Value() == Stage::Prepared);
        CHECK(bodyCount() == 0);
        CHECK(chargedBytes() == bytes);
        frame();
        const auto baseline = attached();
        REQUIRE(baseline);
        REQUIRE(baseline->resources.size() == 1);
        CHECK(baseline->resources.front().metadata == material);
        CHECK(baseline->resources.front().artifact.Digest() == T::DigestOf(fixture.baseArtifacts.front()));
        CHECK(bodyCount() == 1);
        frame();
        REQUIRE(progress.last.HasValue());
        REQUIRE(progress.last.Value() == Stage::Active);
        REQUIRE(mount->RequestLiveCell(sibling).HasValue());
        load();
        REQUIRE(progress.last.HasValue());
        REQUIRE(progress.last.Value() == Stage::Prepared);
        CHECK(chargedBytes() == bytes);
        frame();
        A::AssetPayloadLease reader;
        {
            const auto first = attached();
            const auto second = siblingAttached();
            REQUIRE(first);
            REQUIRE(second);
            REQUIRE(second->resources.size() == 1);
            CHECK(first->resources.front().artifact.SharesAllocationWith(second->resources.front().artifact));
            CHECK(bodyCount() == 2);
            if (retainReader)
                reader = second->resources.front().artifact;
        }
        frame();
        if (replaceRegistry) {
            REQUIRE(registry.Publish(std::vector<A::AssetRecord>{}).status == A::AssetRegistryBuildStatus::Complete);
            REQUIRE(registry.Snapshot().Revision() != scene.ActiveScene()->AssetRegistryRevision());
        }
        REQUIRE(mount->WithdrawLiveCell(request.occurrence).HasValue());
        frame();
        CHECK_FALSE(attached());
        REQUIRE(siblingAttached());
        CHECK(bodyCount() == 1);
        frame();
        REQUIRE(progress.last.HasValue());
        CHECK(progress.last.Value() == Stage::Active);
        CHECK(chargedBytes() == bytes);
        REQUIRE(mount->WithdrawLiveCell(sibling.occurrence).HasValue());
        frame();
        CHECK_FALSE(siblingAttached());
        CHECK(bodyCount() == 0);
        CHECK(chargedBytes() == bytes);
        frame();
        REQUIRE(progress.last.HasValue());
        CHECK(progress.last.Value() == Stage::Idle);
        if (retainReader) {
            CHECK(chargedBytes() == bytes);
            reader = {};
            CHECK(chargedBytes() == bytes);
            frame();
        }
        CHECK(chargedBytes() == 0);
    }

    TEST_CASE("Measure mounted CoreEcs frame impact through the standalone product", "[.mounted_world_benchmark]") {
        constexpr std::size_t warmup = 16;
        constexpr std::size_t sampleCount = 128;
        MountedCellProduct product{true, false};
        std::array<std::int64_t, sampleCount> idle{};
        std::array<std::int64_t, sampleCount> attach{};
        std::array<std::int64_t, sampleCount> detach{};
        for (std::size_t index = 0; index < warmup + sampleCount; ++index) {
            const auto idleFrame = product.RunFrame();
            product.Request();
            const auto attachFrame = product.UntilAttached(true);
            static_cast<void>(product.RunFrame());
            product.Withdraw();
            const auto detachFrame = product.UntilAttached(false);
            static_cast<void>(product.RunFrame());
            if (index >= warmup) {
                idle[index - warmup] = idleFrame;
                attach[index - warmup] = attachFrame;
                detach[index - warmup] = detachFrame;
            }
        }
        std::cout << "mounted_coreecs,entities_per_cell=1,worker_threads=1,physics=null,provider=memory,clock=steady_clock\n";
        PrintFrameSamples("idle_frame", idle);
        PrintFrameSamples("attach_frame", attach);
        PrintFrameSamples("detach_frame", detach);
    }

    TEST_CASE("Mounted live cell submits verified Navigation membership with its Scene transaction",
              "[world_cook][mounted_world][navigation]") {
        Fixture fixture{true, false};
        const auto tiles = CaptureNavigationCell(fixture);
        const auto identity = fixture.inputs.front().expected;
        fixture.navigationCells.push_back({identity.cell, tiles});
        auto limits = Limits();
        limits.cell.maximumPayloads = 2;
        const auto published = fixture.Publish(limits);
        REQUIRE(published.HasValue());
        REQUIRE(published.Value().publication);
        const CommittedWorldSelection selection{.targetRoot = fixture.directory.path,
                                                .target = fixture.Release().target,
                                                .manifest = published.Value().publication->manifestDigest,
                                                .index = Asset(6),
                                                .dependencies = Asset(7)};
        S::RuntimeSceneService scene;
        S::SceneDefinitionBuilder startup{{99}, {1}};
        startup.Add({.object = {42}});
        const HeadlessSceneLoadBoundary boundary{{}, std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        REQUIRE(PrepareHeadlessSceneAtLoadBoundary(scene, std::move(startup).Build().Value(), boundary).HasValue());
        JobSystem jobs{JobSystemConfig{1, 4}};
        const auto prepared = MountedWorld::Prepare(NativeDurableFileSystem{}, selection, 5, scene);
        REQUIRE(prepared.HasValue());
        auto &mount = *prepared.Value();
        DeterministicClock clock;
        auto host = S::RuntimeHost::Create(clock).Value();
        auto driver = std::make_unique<MountedCellDriver>(mount, scene);
        const auto &progress = *driver;
        REQUIRE(host->AddParticipant(std::move(driver)).HasValue());
        REQUIRE(mount.BindLiveCell(host->DispatchSource(), jobs, {20'000'000, 1'000'000, 4}).HasValue());
        const CommittedWorldInitialCell request{identity.cell, {101}, identity.scene, identity.revision};
        W::TestSupport::RequireError(mount.RequestLiveCell(request), W::WorldArtifactErrors::Unsupported);
        std::size_t residentTiles{};
        REQUIRE(mount
                    .BindLiveNavigation([&](const S::RuntimeSceneView &view, std::span<const MountedWorldNavigationCell> desired,
                                            MountedWorldNavigationChange change) {
            CHECK(view.Find({42}));
            CHECK(change == (desired.empty() ? MountedWorldNavigationChange::Retire : MountedWorldNavigationChange::Attach));
            if (!desired.empty()) {
                REQUIRE(desired.size() == 1);
                CHECK(desired.front().cell == identity.cell);
                CHECK(desired.front().selection.tiles == tiles.tiles);
                CHECK(ComputeSha256(std::as_bytes(desired.front().envelope)) == tiles.cookedEnvelope);
            }
            return Result<MountedWorldNavigationPreparation>::Success(
                {std::make_shared<ObservedCellNavigation>(residentTiles, desired.size()), false});
        }).HasValue());
        REQUIRE(host->Startup().HasValue());
        const auto until = [&](Stage expected) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            do {
                clock.Advance(Duration::FromMilliseconds(17));
                REQUIRE(host->RunFrame().HasValue());
                REQUIRE(progress.last.HasValue());
                if (progress.last.Value() == expected)
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL("Live navigation cell did not settle");
        };
        REQUIRE(mount.RequestLiveCell(request).HasValue());
        until(Stage::Active);
        CHECK(residentTiles == 1);
        CHECK(scene.ActiveScene()->Find({11}));
        const auto visible = mount.InspectLiveCell(request.occurrence);
        REQUIRE(visible.HasValue());
        CHECK(visible.Value().geometryVisible);
        CHECK(visible.Value().fence.cell == identity.cell);
        CHECK(visible.Value().navigation == MountedWorldCellNavigationReadiness::Unavailable);
        REQUIRE(mount.WithdrawLiveCell(request.occurrence).HasValue());
        until(Stage::Idle);
        CHECK(residentTiles == 0);
        CHECK_FALSE(scene.ActiveScene()->Find({11}));
        host->Shutdown();
    }
#if HORO_TEST_NAVIGATION_NATIVE
    TEST_CASE("Mounted Detour exposes coverage only while its verified cell is resident",
              "[world_cook][mounted_world][navigation][native]") {
        namespace N = Navigation;
        Fixture fixture{true, false};
        const auto profile = IdentityFrom<N::NavigationAgentProfileId>(7);
        const auto surface = IdentityFrom<N::SurfaceId>(9);
        const auto area = IdentityFrom<N::NavigationAreaId>(11);
        const auto filter = IdentityFrom<N::NavigationFilterId>(13);
        const auto scope = N::NavigationBakeScopeId::ForScene(Asset(42).Bytes()).Value();
        const auto digest = W::CandidateTestSupport::Hash();
        const N::NavigationAgentBuildGeometry geometry{.cellSizeMeters = 0.5F};
        auto definition =
            N::NavigationDefinition::Create({.profiles = {{profile, "Grounded", geometry}},
                                             .areas = {{area, {.id = IdentityFrom<N::NavigationDescriptorSourceId>(1)}, 1.0F, {.bits = 1}}},
                                             .filters = {{filter, {.id = IdentityFrom<N::NavigationDescriptorSourceId>(1)}, {.bits = 1}}}});
        REQUIRE(definition.HasValue());
        N::NavigationProjectProfileInput policyInput{.id = IdentityFrom<N::NavigationProjectProfileId>(5),
                                                     .revision = IdentityFrom<N::NavigationProjectProfileRevision>(3),
                                                     .capacities = {8, 1, 4, 2, 65536, 16U * 1024U * 1024U, 8192},
                                                     .maximumQuery = {N::NavigationQueryKind::Path,
                                                                      N::NavigationQualityLevel::Balanced,
                                                                      {64, 16, 100}}};
        policyInput.capabilities.fill(N::NavigationCapabilityRequirement::Optional);
        policyInput.capabilities[static_cast<std::size_t>(N::NavigationCapability::GroundedQueries)] =
            N::NavigationCapabilityRequirement::Required;
        const auto policy = N::NavigationProjectProfile::Create(policyInput).Value();
        const N::NavigationPreparedTile input{.tile = {.key = {profile, surface, {}, scope},
                                                       .bounds = {{0, -1, 0}, {8, 1, 8}},
                                                       .tileSizeMeters = 8},
                                              .geometry = geometry,
                                              .borderSizeCells = 4,
                                              .dependencyKey = digest};
        auto tile =
            N::NavigationCookedTile::Create(input, {.state = N::NavigationTileBuildState::Built,
                                                    .bounds = input.tile.bounds,
                                                    .vertices = {{0, 0, 0}, {8, 0, 0}, {0, 0, 8}},
                                                    .polygons = {{{0, 3}, {0, 3}, area}},
                                                    .polygonVertexIndices = {0, 1, 2},
                                                    .polygonAdjacencies = {N::NavMeshBoundaryAdjacency, N::NavMeshBoundaryAdjacency,
                                                                           N::NavMeshBoundaryAdjacency},
                                                    .provenance = {{.producer = IdentityFrom<N::NavigationSourceProducerId>(1),
                                                                    .contribution = IdentityFrom<N::NavigationSourceContributionId>(1),
                                                                    .revision = IdentityFrom<N::NavigationSourceRevision>(1),
                                                                    .sourceDigest = digest,
                                                                    .polygons = {0, 1}}}});
        REQUIRE(tile.HasValue());
        auto emptyInput = input;
        emptyInput.tile.key.tile.x = 1;
        emptyInput.tile.bounds = {{8, -1, 0}, {16, 1, 8}};
        const auto empty = N::NavigationCookedTile::Create(emptyInput, {.key = emptyInput.tile.key.tile, .bounds = emptyInput.tile.bounds});
        REQUIRE(empty.HasValue());
        const N::NavigationCookedTileSet closure{digest,
                                                 {tile.Value(), empty.Value()},
                                                 N::NavigationCookedContentProvenance{{digest, digest, digest}, policy}};
        auto &base = fixture.baseArtifacts.front();
        base = N::TestSupport::ContentEnvelope(closure, Asset(8), fixture.Release().target);
        const auto rootDigest = T::DigestOf(base);
        std::get<BaseObjectBinding>(fixture.objects.back()).artifactHash = rootDigest;
        const auto identity = fixture.inputs.front().expected;
        const auto sibling = fixture.inputs.back().expected;
        fixture.navigationCells.push_back({identity.cell, {Asset(8), rootDigest, {tile.Value()->Key()}}});
        fixture.navigationCells.push_back({sibling.cell, {Asset(8), rootDigest, {empty.Value()->Key()}}});
        auto limits = Limits();
        limits.cell.maximumPayloads = 2;
        const auto published = fixture.Publish(limits);
        REQUIRE(published.HasValue());
        REQUIRE(published.Value().publication);

        JobSystem jobs{JobSystemConfig{1, 4}};
        auto selected = std::make_shared<const ProjectSceneNavigationSelection>(
            ProjectSceneNavigationSelection{{surface, scope},
                                            Asset(8),
                                            profile,
                                            fixture.Release().target,
                                            policy,
                                            std::make_shared<const N::NavigationDefinition>(std::move(definition).Value()),
                                            jobs,
                                            1});
        auto navigation = CreateProjectSceneNavigationWorld(*selected).Value();
        A::MemoryAssetProvider provider;
        provider.Insert(Asset(8), base);
        A::AssetLoadService loads{jobs, provider};
        A::AssetRegistry registry;
        REQUIRE(registry.Publish({Physics::Record(Asset(8), T::Type("core.navmesh"))}).status == A::AssetRegistryBuildStatus::Complete);
        S::RuntimeSceneService scene{registry, loads, {}, {101}};
        const CommittedWorldSelection world{.targetRoot = fixture.directory.path,
                                            .target = fixture.Release().target,
                                            .manifest = published.Value().publication->manifestDigest,
                                            .index = Asset(6),
                                            .dependencies = Asset(7)};
        auto mount = MountedWorld::Prepare(NativeDurableFileSystem{}, world, 5, scene).Value();
        REQUIRE(mount->HasLiveNavigationContent());
        REQUIRE(RegisterProjectSceneNavigation(scene, *navigation, selected, true).HasValue());
        S::SceneDefinitionBuilder startup{{99}, {1}};
        startup.Add(
            {.object = {42},
             .components = {
                 .navigationSurface =
                     S::NavigationSurfaceComponent{.id = surface, .definition = Asset(8), .generation = 1, .profiles = {profile}}}});
        REQUIRE(startup.RequireAsset({Asset(8), T::Type("core.navmesh")}).HasValue());
        const HeadlessSceneLoadBoundary boundary{{}, std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        const auto definitionForStartup = std::move(startup).Build().Value();
        REQUIRE(PrepareHeadlessSceneAtLoadBoundary(scene, definitionForStartup, boundary).HasValue());
        W::TestSupport::RequireError(navigation->assets->Acquire(), N::NavigationErrors::NoNavigationData);
        CHECK(navigation->cache->Snapshot().retainedPayloadBytes == 0);

        DeterministicClock clock;
        auto host = S::RuntimeHost::Create(clock).Value();
        auto driver = std::make_unique<MountedCellDriver>(*mount, scene);
        auto &progress = *driver;
        REQUIRE(host->AddParticipant(std::move(driver)).HasValue());
        REQUIRE(mount->BindLiveCell(host->DispatchSource(), jobs, {20'000'000, 1'000'000, 4, 0, 0, 2}).HasValue());
        REQUIRE(BindMountedWorldNavigation(*mount, *navigation, selected).HasValue());
        REQUIRE(host->Startup().HasValue());
        const auto frame = [&] {
            clock.Advance(Duration::FromMilliseconds(17));
            REQUIRE(host->RunFrame().HasValue());
        };
        const auto until = [&](Stage expected) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            do {
                frame();
                REQUIRE(progress.last.HasValue());
                if (progress.last.Value() == expected)
                    return;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } while (std::chrono::steady_clock::now() < deadline);
            FAIL("Native navigation cell did not settle");
        };
        REQUIRE(mount->RequestLiveCell({identity.cell, {101}, identity.scene, identity.revision}).HasValue());
        until(Stage::Active);
        const auto liveReadiness = mount->InspectLiveCell({101});
        REQUIRE(liveReadiness.HasValue());
        CHECK(liveReadiness.Value().geometryVisible);
        CHECK(liveReadiness.Value().navigation == MountedWorldCellNavigationReadiness::Ready);
        REQUIRE(mount->RequestLiveCell({sibling.cell, {102}, sibling.scene, sibling.revision}).HasValue());
        until(Stage::Active);
        const auto siblingReadiness = mount->InspectLiveCell({102});
        REQUIRE(siblingReadiness.HasValue());
        CHECK(siblingReadiness.Value().geometryVisible);
        CHECK(siblingReadiness.Value().fence.cell == sibling.cell);
        CHECK(siblingReadiness.Value().navigation == MountedWorldCellNavigationReadiness::Unavailable);
        auto old = navigation->assets->Acquire();
        REQUIRE(old.HasValue());
        auto retained = std::move(old).Value();
        const auto active = retained.Descriptor();
        const N::NavigationPathRequest request{.world = active.world,
                                               .topology = active.topology,
                                               .start = {1, 0, 1},
                                               .destination = {2, 0, 2},
                                               .filter = filter,
                                               .requirement = policy.MaximumQuery()};
        const auto path = retained.Backend().FindPath(request, {});
        REQUIRE(path.HasValue());
        CHECK(path.Value().status == N::NavigationPathStatus::Reachable);
        const auto lifecycle = navigation->assets->ActiveWorld();
        const std::array callers{
            N::NavigationPathCaller{IdentityFrom<N::NavigationDynamicOwnerId>(1), IdentityFrom<N::NavigationDynamicOwnerGeneration>(1)}};
        const auto epoch = active.topology.Value();
        const N::NavigationOutcomeProvenance source{IdentityFrom<N::NavigationSnapshotToken>(epoch),
                                                    active.world,
                                                    active.topology,
                                                    epoch,
                                                    epoch,
                                                    policy.Revision().Value(),
                                                    epoch};
        const auto queued = navigation->coordinator.Submit(*lifecycle,
                                                           {.caller = callers.front(),
                                                            .request = request,
                                                            .source = source,
                                                            .capabilityRevision = policy.Revision().Value(),
                                                            .targetTick = 1,
                                                            .deadlineTick = 8},
                                                           1);
        REQUIRE(queued.HasValue());
        W::TestSupport::RequireError(mount->ForceEvictLiveCell({999}), W::WorldArtifactErrors::Stale);
        REQUIRE(mount->ForceEvictLiveCell({101}).HasValue());
        until(Stage::Retiring);
        const auto retiringReadiness = mount->InspectLiveCell({101});
        REQUIRE(retiringReadiness.HasValue());
        CHECK_FALSE(retiringReadiness.Value().geometryVisible);
        CHECK(retiringReadiness.Value().fence == liveReadiness.Value().fence);
        CHECK(retiringReadiness.Value().navigation == MountedWorldCellNavigationReadiness::Unavailable);
        W::TestSupport::RequireError(navigation->assets->Acquire(), N::NavigationErrors::NoNavigationData);
        CHECK(retained.Revocation() == N::NavigationWorldRevocation::TileEvicted);
        CHECK(retained.Cancellation().IsCancellationRequested());
        CHECK(navigation->assets->Snapshot().reservedProviderBytes > 0);
        until(Stage::Retiring);
        CHECK_FALSE(scene.ActiveScene()->Find({11}));
        const auto publishedTopology = lifecycle->ActiveDescriptor().Value();
        CHECK(publishedTopology.world == active.world);
        auto currentSource = source;
        currentSource.topology = publishedTopology.topology;
        currentSource.snapshot = IdentityFrom<N::NavigationSnapshotToken>(publishedTopology.topology.Value());
        REQUIRE(navigation->coordinator.Commit({publishedTopology, currentSource, callers, 2}) == 1);
        const auto completion = navigation->coordinator.Take(queued.Value());
        REQUIRE(completion);
        W::TestSupport::RequireError(completion->result, N::NavigationErrors::TileEvicted);
        CHECK(completion->activation == active);
        CHECK(completion->source.snapshot == source.snapshot);
        CHECK(completion->source.topology == source.topology);
        retained = {};
        until(Stage::Active);
        CHECK(navigation->assets->Snapshot().reservedProviderBytes == 0);
        CHECK(mount->InspectLiveCell({102}).Value().geometryVisible);
        REQUIRE(mount->WithdrawLiveCell({102}).HasValue());
        until(Stage::Idle);

        const auto sourceScene = scene.ActiveScene();
        REQUIRE(sourceScene);
        const CommittedWorldInitialCell demand{identity.cell, {101}, identity.scene, identity.revision};
        REQUIRE(mount->RequestLiveCell(demand).HasValue());
        until(Stage::Prepared);
        // Hold the decoded result across a committed root replacement, then resume its ordinary owner cutoff.
        progress.advanceMount = false;
        REQUIRE(scene.QueuePreparation(definitionForStartup).HasValue());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            frame();
            REQUIRE_FALSE(scene.TakeOperationError());
            if (const auto activeScene = scene.ActiveScene(); activeScene && !sourceScene->SameIncarnation(*activeScene))
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } while (std::chrono::steady_clock::now() < deadline);
        const auto replacement = scene.ActiveScene();
        REQUIRE(replacement);
        REQUIRE_FALSE(sourceScene->SameIncarnation(*replacement));
        progress.advanceMount = true;
        frame();
        W::TestSupport::RequireError(progress.last, S::SceneCellPayloadErrors::Stale);
        W::TestSupport::RequireError(mount->InspectLiveCell(demand.occurrence), W::WorldArtifactErrors::Stale);
        W::TestSupport::RequireError(navigation->assets->Acquire(), N::NavigationErrors::NoNavigationData);

        REQUIRE(mount->RequestLiveCell(demand).HasValue());
        until(Stage::Active);
        const auto replacementCell = mount->InspectLiveCell(demand.occurrence);
        REQUIRE(replacementCell.HasValue());
        CHECK(replacementCell.Value().geometryVisible);
        CHECK(replacementCell.Value().navigation == MountedWorldCellNavigationReadiness::Ready);
        CHECK(replacementCell.Value().fence.generation > liveReadiness.Value().fence.generation);
        host->Shutdown();
    }
#endif
}  // namespace Horo::WorldCook
