#include "Horo/PCG/PCGErrors.h"
#include "Horo/PCGScene/SceneBake.h"
#include "Horo/Scene/SceneSource.h"
#include "PCGDocumentTestSupport.h"

#include <array>
#include <limits>
#include <optional>
#include <thread>
#include <vector>

namespace Horo::PCG {
    namespace {
        namespace Doc = Editor::PCGDocumentTestSupport;

        template <typename T> T Id(const std::uint64_t value) {
            return T::Create(value).Value();
        }

        Editor::PCGGraphDocument OpenGraph() {
            auto opened = Editor::PCGGraphDocument::Open(Doc::Asset(), Doc::Identity(), {Doc::Asset(9), 1}, Doc::Capture(), Doc::Catalog());
            REQUIRE(opened.HasValue());
            return std::move(opened).Value();
        }

        Editor::SceneTransactionContext Fence(const Editor::SceneTransactionSnapshot &v) {
            return {v.session, v.revision, v.state, true, {}};
        }

        std::string Bytes(const Editor::SceneTransactionSnapshot &v) {
            return SceneSource::EncodeSceneSource({v.objects, v.prefabInstances});
        }

        struct BakeFixture final {
            Editor::PCGGraphDocument graph{OpenGraph()};
            Editor::SceneDocumentTransactions target{
                std::move(Editor::SceneDocumentTransactions::Create({Doc::Asset(2), 1}, {{{1}, {}, "hand authored"}})).Value()};
            PCGSceneBakeBinding binding{Id<GenerationTargetOwnerId>(7),
                                        1,
                                        PCGCapabilitySet::Create(std::array{PCGCapability::SceneOutput, PCGCapability::OfflineBake})
                                            .Value(),
                                        Id<GenerationDependencyId>(99),
                                        {Id<GenerationLineageId>(1), Id<GeneratedSetId>(1), Id<GenerationCellId>(1)}};
            Editor::PCGDocumentSnapshot graphCapture{graph.Snapshot().Value()};
            std::optional<PCGSceneMeshReceipt> mesh;
            std::optional<PCGSceneMeshReceipt> secondMesh;

            PCGSceneBakeContext Context() const {
                const auto now = target.Snapshot();
                REQUIRE(now.HasValue());
                return {binding, Fence(now.Value()), {}, {}};
            }

            PCGGeneratedOutputProvenance Provenance(const ExecutionId execution, const std::uint64_t revision,
                                                    const std::uint64_t ownerGeneration) const {
                return {Id<GenerationLogicalOutputId>(1),
                        {execution, Id<NodeId>(1), Id<PinId>(2), Id<SourceSampleId>(1), 0},
                        binding.scope.lineage,
                        binding.scope.set,
                        revision,
                        ownerGeneration,
                        binding.owner,
                        binding.scope.cell};
            }

            /** @brief Add a second independent mesh command to the same graph and scene transaction. */
            PCGSceneOutputIntent AppendMesh(PCGGenerationPlanCandidate &candidate, const PCGSceneMeshReceipt &receipt) const {
                auto delta = candidate.outputs.front();
                REQUIRE(delta.kind == PCGOutputDeltaKind::Create);
                delta.provenance.logicalOutput = Id<GenerationLogicalOutputId>(2);
                delta.provenance.sourceOutput.sample = Id<SourceSampleId>(2);
                delta.dependencies = {binding.graphSource, receipt.dependency.id};
                PCGSceneOutputIntent intent{delta.provenance.logicalOutput, {.id = {11}, .name = "second mesh"}, receipt};
                intent.desired.meshAsset = receipt.asset;
                delta.desiredContent = FingerprintPCGSceneOutput(intent.desired, 1024 * 1024).Value();
                candidate.dependencies.push_back(receipt.dependency);
                candidate.outputs.push_back(std::move(delta));
                return intent;
            }

            PCGSceneOutputBatch Batch(const PCGOutputDeltaKind kind = PCGOutputDeltaKind::Create, std::string name = "generated",
                                      const std::uint64_t revision = 1, std::optional<std::uint64_t> seed = {}) const {
                const auto capture = CapturePCGSceneBakeTarget(target, binding);
                REQUIRE(capture.HasValue());
                const auto &view = capture.Value();
                const ExecutionId execution{graphCapture.source->Data().generation, Id<ExecutionValue>(revision)};
                const auto provenance = Provenance(execution, revision, view.receipt.ownerGeneration);
                const auto input = CapturePCGSceneGraphInput(graphCapture, binding.graphSource);
                REQUIRE(input.HasValue());
                PCGSceneOutputIntent intent{provenance.logicalOutput, {.id = {10}, .name = std::move(name)}, {}};
                PCGOutputDelta delta{kind,
                                     provenance,
                                     kind == PCGOutputDeltaKind::Create ? 0 : revision - 1,
                                     {},
                                     {},
                                     {input.Value().id},
                                     {1, 65536, 65536, 65536}};
                if (mesh) {
                    intent.mesh = mesh;
                    intent.desired.meshAsset = mesh->asset;
                    delta.dependencies.push_back(mesh->dependency.id);
                }
                if (kind != PCGOutputDeltaKind::Create) {
                    REQUIRE(view.generated.size() == 1);
                    delta.priorContent = view.generated[0].content;
                }
                if (kind != PCGOutputDeltaKind::Remove)
                    delta.desiredContent = FingerprintPCGSceneOutput(intent.desired, 1024 * 1024).Value();
                PCGGenerationPlanCandidate candidate{.plan = Id<GenerationPlanId>(revision),
                                                     .execution = execution,
                                                     .seed = seed.value_or(graphCapture.source->Data().deterministicSeed),
                                                     .lineage = binding.scope.lineage,
                                                     .set = binding.scope.set,
                                                     .setRevision = revision,
                                                     .cell = binding.scope.cell,
                                                     .targetOwner = binding.owner,
                                                     .requiredCapabilities = binding.capabilities,
                                                     .validation = view.receipt,
                                                     .dependencies = {input.Value()},
                                                     .outputs = {delta}};
                if (mesh)
                    candidate.dependencies.push_back(mesh->dependency);
                std::vector<PCGSceneOutputIntent> intents;
                if (kind != PCGOutputDeltaKind::Remove)
                    intents.push_back(std::move(intent));
                if (secondMesh)
                    intents.push_back(AppendMesh(candidate, *secondMesh));
                const PCGGenerationPlanContext planContext{PCGGenerationPlanAdmission::Accepting, view.receipt, view.generated, {}};
                const auto plan = CreatePCGGenerationPlan(std::move(candidate), planContext);
                REQUIRE(plan.HasValue());
                const auto translated = TranslatePCGSceneOutputs(plan.Value(), intents, {planContext, view.mappings, view.occupied});
                REQUIRE(translated.HasValue());
                return translated.Value();
            }

            Result<PCGSceneBakeResult> Bake(const PCGSceneOutputBatch &batch) {
                return BakePCGSceneOutputs(graph, graphCapture, target, batch, Context());
            }
        };
    }  // namespace

    TEST_CASE("Offline PCG bake commits real authored generation and one exact undo redo history entry", "[pcg][bake][history]") {
        BakeFixture f;
        REQUIRE(f.graph.Execute(Doc::Edit(f.graphCapture, 12)).HasValue());
        f.graphCapture = f.graph.Snapshot().Value();
        const auto graphBefore = f.graphCapture;
        const auto before = f.target.Snapshot().Value();
        const auto batch = f.Batch();
        const auto baked = f.Bake(batch);
        REQUIRE(baked.HasValue());
        CHECK(baked.Value().target.committed);
        CHECK(baked.Value().fromUnsaved);
        CHECK(baked.Value().graphRevision == graphBefore.revision);
        const auto after = f.target.Snapshot().Value();
        REQUIRE(after.objects.size() == 2);
        CHECK(after.objects[0].name == "hand authored");
        CHECK(after.objects[1].generated.has_value());
        CHECK(after.revision == before.revision + 1);
        CHECK(after.dirty);
        const auto persisted = SceneSource::DecodeSceneSource(Bytes(after));
        REQUIRE(persisted.HasValue());
        CHECK(persisted.Value().objects[1].generated == after.objects[1].generated);
        REQUIRE(f.target.Replay(Fence(after), false).HasValue());
        const auto undone = f.target.Snapshot().Value();
        CHECK(Bytes(undone) == Bytes(before));
        CHECK_FALSE(undone.dirty);
        CHECK(f.target.Replay(Fence(undone), false).HasError());
        REQUIRE(f.target.Replay(Fence(undone), true).HasValue());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(after));
        CHECK(f.graph.Snapshot().Value().state == graphBefore.state);
        CHECK(f.graph.Snapshot().Value().dirty);
    }

    TEST_CASE("Offline PCG exact repeated bake is idempotent and does not add history", "[pcg][bake][idempotent]") {
        BakeFixture f;
        const auto batch = f.Batch();
        REQUIRE(f.Bake(batch).HasValue());
        const auto before = f.target.Snapshot().Value();
        const auto repeated = f.Bake(batch);
        REQUIRE(repeated.HasValue());
        CHECK_FALSE(repeated.Value().target.committed);
        CHECK(f.target.Snapshot().Value().revision == before.revision);
        REQUIRE(f.target.Replay(Fence(before), false).HasValue());
        const auto undone = f.target.Snapshot().Value();
        CHECK(undone.objects.size() == 1);
        CHECK(f.target.Replay(Fence(undone), false).HasError());
    }

    TEST_CASE("Offline PCG bake rejects conflicting current receipts for a referenced mesh", "[pcg][bake][generation]") {
        BakeFixture f;
        const PCGSceneMeshReceipt expected{Doc::Asset(8), {Id<GenerationDependencyId>(100), 1, f.graphCapture.state}};
        f.mesh = expected;
        const auto batch = f.Batch();
        const auto bake = [&](std::span<const PCGSceneMeshReceipt> receipts) {
            auto context = f.Context();
            context.currentMeshAssets = receipts;
            return BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, batch, context);
        };
        std::array conflicting{expected, expected};
        SECTION("A replaced revision follows an exact match") {
            ++conflicting.back().dependency.revision;
        }
        SECTION("A different digest precedes an exact match") {
            conflicting.front().dependency.digest.bytes.front() ^= 1;
        }
        const auto before = f.target.Snapshot().Value();
        const auto rejected = bake(conflicting);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == PCGErrors::GenerationPlanStale.code.Value());
        const auto unchanged = f.target.Snapshot().Value();
        CHECK(unchanged.revision == before.revision);
        CHECK(Bytes(unchanged) == Bytes(before));
        CHECK(f.target.Replay(Fence(unchanged), false).HasError());

        const PCGSceneMeshReceipt other{Doc::Asset(7), {Id<GenerationDependencyId>(101), 2, f.graphCapture.state}};
        const std::array current{other, expected, expected};
        REQUIRE(bake(current).Value().target.committed);
        CHECK(f.target.Snapshot().Value().objects.back().meshAsset == expected.asset);
        CHECK(bake(conflicting).HasError());
        CHECK_FALSE(bake(current).Value().target.committed);
        REQUIRE(f.target.Replay(Fence(f.target.Snapshot().Value()), false).HasValue());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(before));
    }

    TEST_CASE("A stale final mesh prevents publication of every scene output until a coherent retry", "[pcg][bake][rollback]") {
        BakeFixture f;
        f.mesh = PCGSceneMeshReceipt{Doc::Asset(8), {Id<GenerationDependencyId>(100), 1, f.graphCapture.state}};
        f.secondMesh = PCGSceneMeshReceipt{Doc::Asset(7), {Id<GenerationDependencyId>(101), 2, f.graphCapture.state}};
        const auto batch = f.Batch();
        REQUIRE(batch.Commands().size() == 2);
        REQUIRE(batch.Commands().back().mesh.has_value());
        REQUIRE(batch.Commands().back().mesh->asset == f.secondMesh->asset);
        const auto before = f.target.Snapshot().Value();
        std::array receipts{*f.mesh, *f.secondMesh};
        auto context = f.Context();
        context.currentMeshAssets = receipts;
        const auto bake = [&] {
            return BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, batch, context);
        };
        ++receipts.back().dependency.revision;
        const auto rejected = bake();
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == PCGErrors::GenerationPlanStale.code.Value());
        const auto untouched = CapturePCGSceneBakeTarget(f.target, f.binding).Value();
        CHECK(untouched.generated.empty());
        CHECK(untouched.mappings.empty());
        CHECK(untouched.authored.revision == before.revision);
        CHECK(untouched.authored.dirty == before.dirty);
        CHECK(Bytes(untouched.authored) == Bytes(before));
        CHECK(f.target.Replay(Fence(untouched.authored), false).HasError());

        receipts.back() = *f.secondMesh;
        const auto retry = bake();
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value().target.committed);
        const auto committed = CapturePCGSceneBakeTarget(f.target, f.binding).Value();
        CHECK(committed.generated.size() == 2);
        CHECK(committed.mappings.size() == 2);
        REQUIRE(committed.authored.objects.size() == 3);
        CHECK(committed.authored.objects[1].meshAsset == f.mesh->asset);
        CHECK(committed.authored.objects[2].meshAsset == f.secondMesh->asset);
        REQUIRE(f.target.Replay(Fence(committed.authored), false).HasValue());
        const auto undone = f.target.Snapshot().Value();
        CHECK(Bytes(undone) == Bytes(before));
        CHECK(f.target.Replay(Fence(undone), false).HasError());
        REQUIRE(f.target.Replay(Fence(undone), true).HasValue());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(committed.authored));
    }

    TEST_CASE("Offline PCG rejects a previous graph seed even with current dependency stamps", "[pcg][bake][generation]") {
        BakeFixture f;
        const auto oldSeed = f.graphCapture.source->Data().deterministicSeed;
        const auto previous = f.graphCapture.source;
        REQUIRE(f.Bake(f.Batch()).HasValue());
        REQUIRE(f.graph.Execute(Doc::Edit(f.graphCapture, 0)).HasValue());
        f.graphCapture = f.graph.Snapshot().Value();
        const auto stale = f.Batch(PCGOutputDeltaKind::Update, "replacement", 2, oldSeed);
        const auto current = f.Batch(PCGOutputDeltaKind::Update, "replacement", 2);
        SECTION("replacement") {
            REQUIRE(current.Plan().Seed() == 0);
        }
        SECTION("previous source under the new revision") {
            f.graphCapture.source = previous;
            CHECK(f.Bake(current).HasError());
        }
        SECTION("otherwise identical retry") {
            REQUIRE(f.Bake(current).HasValue());
        }
        const auto before = f.target.Snapshot().Value();
        const auto rejected = f.Bake(stale);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == PCGErrors::GenerationPlanStale.code.Value());
        const auto after = f.target.Snapshot().Value();
        CHECK(Bytes(after) == Bytes(before));
        CHECK(after.revision == before.revision);
        CHECK(after.state == before.state);
    }

    TEST_CASE("Offline PCG replacement and removal replay exact prior generated values", "[pcg][bake][replacement]") {
        BakeFixture f;
        REQUIRE(f.Bake(f.Batch()).HasValue());
        const auto original = f.target.Snapshot().Value();
        REQUIRE(f.target.MarkSaved(Fence(original)).HasValue());
        REQUIRE(f.Bake(f.Batch(PCGOutputDeltaKind::Update, "replacement", 2)).HasValue());
        const auto replaced = f.target.Snapshot().Value();
        CHECK(replaced.objects[1].name == "replacement");
        REQUIRE(f.target.Replay(Fence(replaced), false).HasValue());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(original));
        CHECK_FALSE(f.target.Snapshot().Value().dirty);
        REQUIRE(f.target.Replay(Fence(f.target.Snapshot().Value()), true).HasValue());
        REQUIRE(f.Bake(f.Batch(PCGOutputDeltaKind::Remove, {}, 3)).HasValue());
        const auto removed = f.target.Snapshot().Value();
        CHECK(removed.objects.size() == 1);
        REQUIRE(f.target.Replay(Fence(removed), false).HasValue());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(replaced));
    }

    TEST_CASE("Offline PCG cleanup releases a withdrawn mesh and replays its exact ownership", "[pcg][bake][lifecycle]") {
        BakeFixture f;
        const auto authored = f.target.Snapshot().Value();
        const PCGSceneMeshReceipt mesh{Doc::Asset(8), {Id<GenerationDependencyId>(100), 1, f.graphCapture.state}};
        f.mesh = mesh;
        const auto create = f.Batch();
        auto context = f.Context();
        context.currentMeshAssets = std::span{&mesh, 1};
        REQUIRE(BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, create, context).HasValue());
        const auto generated = f.target.Snapshot().Value();
        REQUIRE(generated.objects.back().generated.has_value());
        REQUIRE(f.target.MarkSaved(Fence(generated)).HasValue());

        f.mesh.reset();
        const auto stale = f.Bake(create);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == PCGErrors::GenerationPlanStale.code.Value());
        const auto cleanup = f.Batch(PCGOutputDeltaKind::Remove, {}, 2);
        REQUIRE(f.Bake(cleanup).Value().target.committed);
        const auto removed = f.target.Snapshot().Value();
        CHECK(Bytes(removed) == Bytes(authored));
        CHECK_FALSE(f.Bake(cleanup).Value().target.committed);
        REQUIRE(f.target.Replay(Fence(removed), false).HasValue());
        const auto restored = f.target.Snapshot().Value();
        CHECK_FALSE(restored.dirty);
        CHECK(Bytes(restored) == Bytes(generated));
        CHECK(restored.objects.back().meshAsset == mesh.asset);
        CHECK(restored.objects.back().generated == generated.objects.back().generated);
        REQUIRE(f.target.Replay(Fence(restored), true).HasValue());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(authored));
    }

    TEST_CASE("Offline PCG stale cancelled unauthorized and over budget bakes publish nothing", "[pcg][bake][failure]") {
        BakeFixture f;
        const auto batch = f.Batch();
        const auto before = f.target.Snapshot().Value();
        auto context = f.Context();
        CancellationSource cancellation;
        SECTION("cancelled") {
            cancellation.RequestCancellation();
            context.target.cancellation = cancellation.Token();
        }
        SECTION("unauthorized") {
            context.target.canEdit = false;
        }
        SECTION("stale target") {
            ++context.target.revision;
        }
        SECTION("bounded reservation") {
            context.limits.maximumPreparedBytes = 1;
        }
        SECTION("graph edited after evaluation") {
            REQUIRE(f.graph.Execute(Doc::Edit(f.graphCapture, 99)).HasValue());
        }
        SECTION("graph closed") {
            REQUIRE(f.graph.Close().HasValue());
        }
        CHECK(BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, batch, context).HasError());
        const auto after = f.target.Snapshot().Value();
        CHECK(Bytes(after) == Bytes(before));
        CHECK(after.revision == before.revision);
        CHECK(after.state == before.state);
        CHECK_FALSE(after.dirty);
        CHECK(f.target.Replay(Fence(after), false).HasError());
    }

    TEST_CASE("Offline PCG late full hierarchy failure preserves generated and hand authored content", "[pcg][bake][rollback]") {
        BakeFixture f;
        REQUIRE(f.Bake(f.Batch()).HasValue());
        const auto owned = f.target.Snapshot().Value();
        const std::array addChild{Editor::SceneObjectReplacement{{2},
                                                                 {},
                                                                 {},
                                                                 SceneSource::SceneObjectSnapshot{.id = {2},
                                                                                                  .parent = SceneSource::SceneObjectId{10},
                                                                                                  .name = "authored child"},
                                                                 {}}};
        REQUIRE(f.target.Execute(Fence(owned), addChild).HasValue());
        const auto before = f.target.Snapshot().Value();
        const auto removal = f.Batch(PCGOutputDeltaKind::Remove, {}, 2);
        CHECK(f.Bake(removal).HasError());
        const auto after = f.target.Snapshot().Value();
        CHECK(Bytes(after) == Bytes(before));
        CHECK(after.revision == before.revision);
        CHECK(after.state == before.state);
        CHECK(after.dirty == before.dirty);
        REQUIRE(f.target.Replay(Fence(after), false).HasValue());
        CHECK(f.target.Snapshot().Value().objects.size() == 2);
    }

    TEST_CASE("Offline PCG refuses adoption or unrelated ownership instead of broad cleanup", "[pcg][bake][ownership]") {
        BakeFixture f;
        const auto original = f.Batch();
        REQUIRE(f.Bake(original).HasValue());
        const auto before = f.target.Snapshot().Value();
        auto adopted = before.objects[1];
        adopted.generated.reset();
        adopted.name = "adopted authored object";
        const std::array changes{Editor::SceneObjectReplacement{adopted.id,
                                                                FingerprintPCGSceneOutput(before.objects[1], 1024 * 1024).Value(),
                                                                before.objects[1].generated,
                                                                adopted,
                                                                {65536, 65536, 65536}}};
        REQUIRE(f.target.Execute(Fence(before), changes).HasValue());
        const auto after = f.target.Snapshot().Value();
        CHECK(f.Bake(original).HasError());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(after));
        CHECK(after.objects[1].name == "adopted authored object");
    }

    TEST_CASE("Scene aggregate malformed late values and stale replay fences retain exact state", "[scene][bake][boundary]") {
        BakeFixture f;
        const auto before = f.target.Snapshot().Value();
        SceneSource::SceneObjectSnapshot first{.id = {2}, .name = "valid"};
        SceneSource::SceneObjectSnapshot bad{.id = {3}, .name = "invalid"};
        bad.localTransform.translation.x = std::numeric_limits<float>::infinity();
        const std::array changes{Editor::SceneObjectReplacement{first.id, {}, {}, first, {}},
                                 Editor::SceneObjectReplacement{bad.id, {}, {}, bad, {}}};
        CHECK(f.target.Execute(Fence(before), changes).HasError());
        CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(before));
        CHECK_FALSE(f.target.Snapshot().Value().dirty);
        REQUIRE(f.Bake(f.Batch()).HasValue());
        CHECK(f.target.Replay(Fence(before), false).HasError());
        CHECK(f.target.Snapshot().Value().objects.size() == 2);
    }

    TEST_CASE("Scene generated ownership codec rejects malformed evidence and preserves legacy bytes", "[scene][bake][codec]") {
        BakeFixture f;
        const auto legacy = Bytes(f.target.Snapshot().Value());
        CHECK(legacy.find("generated") == std::string::npos);
        REQUIRE(f.Bake(f.Batch()).HasValue());
        auto source = f.target.Snapshot().Value();
        source.objects[1].generated->ownershipGeneration = 0;
        CHECK(SceneSource::DecodeSceneSource(Bytes(source)).HasError());
        source = f.target.Snapshot().Value();
        source.objects[1].generated->content = {};
        CHECK(SceneSource::DecodeSceneSource(Bytes(source)).HasError());
    }

    TEST_CASE("Offline PCG lifecycle closes admission while historical undo remains graph independent", "[pcg][bake][lifecycle]") {
        BakeFixture f;
        const auto batch = f.Batch();
        const auto context = f.Context();
        SECTION("target shutdown") {
            f.target.Shutdown();
            CHECK(BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, batch, context).HasError());
        }
        SECTION("capability generation changed") {
            auto stale = context;
            ++stale.binding.capabilityGeneration;
            CHECK(BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, batch, stale).HasError());
            CHECK_FALSE(f.target.Snapshot().Value().dirty);
        }
        SECTION("foreign owner thread") {
            std::optional<Result<PCGSceneBakeResult>> result;
            std::thread other([&] {
                result = BakePCGSceneOutputs(f.graph, f.graphCapture, f.target, batch, context);
            });
            other.join();
            REQUIRE(result.has_value());
            CHECK(result->HasError());
            CHECK_FALSE(f.target.Snapshot().Value().dirty);
        }
        SECTION("graph owner is closed after successful bake") {
            REQUIRE(f.Bake(batch).HasValue());
            const auto after = f.target.Snapshot().Value();
            REQUIRE(f.graph.Close().HasValue());
            REQUIRE(f.target.Replay(Fence(after), false).HasValue());
            REQUIRE(f.target.Replay(Fence(f.target.Snapshot().Value()), true).HasValue());
            CHECK(Bytes(f.target.Snapshot().Value()) == Bytes(after));
        }
    }

    TEST_CASE("Scene generation ownership rejects duplicate logical records before target publication", "[scene][bake][ownership]") {
        BakeFixture f;
        REQUIRE(f.Bake(f.Batch()).HasValue());
        auto snapshot = f.target.Snapshot().Value();
        auto duplicate = snapshot.objects[1];
        duplicate.id = {20};
        snapshot.objects.push_back(std::move(duplicate));
        CHECK(Editor::SceneDocumentTransactions::Create({Doc::Asset(3), 1}, snapshot.objects).HasError());
        CHECK(f.target.Snapshot().Value().objects.size() == 2);
    }

    TEST_CASE("Scene Transaction Rejects A Duplicate After A No Op", "[unit][pcg][scene][bake]") {
        BakeFixture fixture;
        const auto before = fixture.target.Snapshot().Value();
        const auto &object = before.objects.front();
        const auto content = Editor::FingerprintSceneObjectContent(object, 1024 * 1024).Value();
        auto desired = object;
        desired.name = "conflicting second submission";
        const std::array changes{Editor::SceneObjectReplacement{object.id, content, {}, object, {}},
                                 Editor::SceneObjectReplacement{object.id, content, {}, desired, {}}};
        const auto rejected = fixture.target.Execute(Fence(before), changes);
        REQUIRE(rejected.HasError());
        REQUIRE(rejected.ErrorValue().code.Value() == Editor::SceneTransactionError(Editor::SceneTransactionFailure::Invalid).code.Value());
        const auto after = fixture.target.Snapshot().Value();
        REQUIRE(Bytes(after) == Bytes(before));
        REQUIRE(after.revision == before.revision);
        REQUIRE(after.state == before.state);
        REQUIRE(after.dirty == before.dirty);
        REQUIRE(fixture.target.Replay(Fence(after), false).HasError());
    }

    TEST_CASE("Scene Mixed Replacements Preserve Authored Ordering Through Replay", "[unit][pcg][scene][bake]") {
        std::vector<SceneSource::SceneObjectSnapshot> baseline{{.id = {1}, .name = "A"},
                                                               {.id = {2}, .name = "B"},
                                                               {.id = {3}, .name = "C"}};
        auto opened = Editor::SceneDocumentTransactions::Create({Doc::Asset(2), 1}, baseline);
        REQUIRE(opened.HasValue());
        auto target = std::move(opened).Value();
        const auto before = target.Snapshot().Value();
        auto updated = baseline[1];
        updated.name = "updated B";
        const std::array
            changes{Editor::SceneObjectReplacement{{1}, Editor::FingerprintSceneObjectContent(baseline[0], 65536).Value(), {}, {}, {}},
                    Editor::SceneObjectReplacement{{2}, Editor::FingerprintSceneObjectContent(baseline[1], 65536).Value(), {}, updated, {}},
                    Editor::SceneObjectReplacement{{4}, {}, {}, SceneSource::SceneObjectSnapshot{.id = {4}, .name = "D"}, {}}};
        REQUIRE(target.Execute(Fence(before), changes).HasValue());
        const auto after = target.Snapshot().Value();
        REQUIRE(after.objects.size() == 3);
        REQUIRE(after.objects[0].id.value == 2);
        REQUIRE(after.objects[1].id.value == 3);
        REQUIRE(after.objects[2].id.value == 4);
        REQUIRE(target.Replay(Fence(after), false).HasValue());
        const auto undone = target.Snapshot().Value();
        REQUIRE(Bytes(undone) == Bytes(before));
        REQUIRE(target.Replay(Fence(undone), true).HasValue());
        REQUIRE(Bytes(target.Snapshot().Value()) == Bytes(after));
    }

    TEST_CASE("Offline PCG ownership survives unrelated authored revisions while receipts expire", "[pcg][bake][generation]") {
        BakeFixture f;
        REQUIRE(f.Bake(f.Batch()).HasValue());
        const auto before = f.target.Snapshot().Value();
        const auto priorReceipt = CapturePCGSceneBakeTarget(f.target, f.binding).Value().receipt;
        const auto staleUpdate = f.Batch(PCGOutputDeltaKind::Update, "replacement", 2);
        auto renamed = before.objects.front();
        renamed.name = "unrelated authored edit";
        const std::array changes{
            Editor::SceneObjectReplacement{renamed.id,
                                           Editor::FingerprintSceneObjectContent(before.objects.front(), 65536).Value(),
                                           {},
                                           renamed,
                                           {}}};
        REQUIRE(f.target.Execute(Fence(before), changes).HasValue());
        const auto edited = f.target.Snapshot().Value();
        const auto current = CapturePCGSceneBakeTarget(f.target, f.binding).Value();
        REQUIRE(current.receipt.ownerGeneration == priorReceipt.ownerGeneration);
        REQUIRE(current.receipt.ownerGeneration == edited.session.generation);
        REQUIRE(current.receipt.receipt != priorReceipt.receipt);
        REQUIRE(f.Bake(staleUpdate).HasError());
        REQUIRE(Bytes(f.target.Snapshot().Value()) == Bytes(edited));
        REQUIRE(f.Bake(f.Batch(PCGOutputDeltaKind::Update, "replacement", 2)).HasValue());
        REQUIRE(f.target.Snapshot().Value().objects.front().name == "unrelated authored edit");
        REQUIRE(f.Bake(f.Batch(PCGOutputDeltaKind::Remove, {}, 3)).HasValue());
        REQUIRE(f.target.Snapshot().Value().objects.size() == 1);
        REQUIRE(f.target.Snapshot().Value().objects.front().name == "unrelated authored edit");
    }

    TEST_CASE("Offline PCG rejects old opening work and issues a distinct replacement ownership generation", "[pcg][bake][generation]") {
        BakeFixture f;
        const auto stale = f.Batch();
        f.target = std::move(Editor::SceneDocumentTransactions::Create({Doc::Asset(2), 2}, {{{1}, {}, "replacement opening"}})).Value();
        f.binding.capabilityGeneration = 2;
        const auto before = f.target.Snapshot().Value();
        REQUIRE(CapturePCGSceneBakeTarget(f.target, f.binding).Value().receipt.ownerGeneration == 2);
        REQUIRE(f.Bake(stale).HasError());
        const auto unchanged = f.target.Snapshot().Value();
        REQUIRE(Bytes(unchanged) == Bytes(before));
        REQUIRE(unchanged.revision == before.revision);
        REQUIRE(unchanged.state == before.state);
        REQUIRE_FALSE(unchanged.dirty);
        REQUIRE(f.target.Replay(Fence(unchanged), false).HasError());
        REQUIRE(f.Bake(f.Batch()).HasValue());
        REQUIRE(f.target.Snapshot().Value().objects.back().generated->ownershipGeneration == 2);
    }
}  // namespace Horo::PCG
