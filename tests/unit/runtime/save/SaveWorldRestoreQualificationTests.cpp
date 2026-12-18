#include "Horo/Runtime/Save/SaveCanonicalCodec.h"
#include "Horo/Runtime/Save/SaveRestoreTransaction.h"
#include "Horo/Runtime/Save/SaveSceneCanonicalState.h"
#include "SaveArchiveReaderTestHelpers.h"
#include "SaveCaptureSnapshotTestUtils.h"
#include "SaveFilesystemTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/generators/catch_generators.hpp>
#include <memory>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using CaptureTestSupport::RequireError;
        using Test::Id;
        using Test::V;
        constexpr std::size_t Authored = 0;
        constexpr std::size_t Player = 1;
        constexpr std::size_t Spawn = 2;
        constexpr std::array Names{"project.authored", "project.player", "project.spawn"};

        struct Edge final {
            PersistentEntityId target;
            std::uint64_t incarnation{};
            bool operator==(const Edge &) const = default;
        };

        struct Record final {
            PersistentEntityId identity;
            std::uint64_t incarnation{};
            Edge reference;
            SaveAssetId definition;
            std::uint32_t value{};
            bool operator==(const Record &) const = default;
        };

        struct World final {
            std::array<Record, 3> records;
            std::array<Edge, 3> graph;  // Rebuilt from the reference context, never serialized as a second source of truth.
            bool operator==(const World &) const = default;
        };

        /** @brief The authored parent tracks its spawned child. The player equips that same child, which links to its parent. */
        World Golden() {
            const auto root = Id<PersistentEntityId>(11);
            const auto item = Id<PersistentEntityId>(12);
            const auto avatar = Id<PersistentEntityId>(13);
            const Edge equipped{item, 7};
            const Edge parent{root, 1};
            return {{Record{root, 1, equipped, Id<SaveAssetId>(21), 70}, Record{avatar, 2, equipped, Id<SaveAssetId>(22), 400},
                     Record{item, 7, parent, Id<SaveAssetId>(23), 3}},
                    {equipped, equipped, parent}};
        }

        CanonicalStateParticipantDescriptor Owner(std::size_t index) {
            auto owner = CaptureTestSupport::Descriptor(Names[index], {Id<SaveRecordId>(static_cast<std::uint8_t>(index + 1))}, true,
                                                        SaveParticipantRole::Capture | SaveParticipantRole::Restore);
            owner.limits.maximumPayloadBytes = 256;
            if (index == Player)
                owner.scope = SaveParticipantScope::SlotPlayer;
            if (index != Authored)
                owner.dependencies.emplace_back(CaptureTestSupport::Participant(Names[index == Player ? Spawn : Authored]));
            return owner;
        }

        /** @brief Capture the actual active roots on every pass, including after a successful or failed load. */
        class CaptureAdapter final : public ICanonicalStateAdapter {
        public:
            CaptureAdapter(const Record &row, SaveRecordId id) : row_(row), id_(id) {}

            Result<CanonicalCaptureDisposition> Capture(const CanonicalCaptureContext &, ICanonicalCaptureSink &sink) const override {
                using Outcome = Result<CanonicalCaptureDisposition>;
                CanonicalValueWriter writer;
                if (writer.WriteUtf8(row_.identity.ToString()).HasError() || writer.WriteUInt64(row_.incarnation).HasError() ||
                    writer.WriteUtf8(row_.reference.target.ToString()).HasError() ||
                    writer.WriteUInt64(row_.reference.incarnation).HasError() || writer.WriteUtf8(row_.definition.ToString()).HasError() ||
                    writer.WriteUInt32(row_.value).HasError())
                    return Outcome::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
                const auto encoded = std::move(writer).Finalize();
                if (encoded.HasError())
                    return Outcome::Failure(encoded.ErrorValue());
                if (const auto written = sink.WriteCopied(id_, encoded.Value().Bytes()); written.HasError())
                    return Outcome::Failure(written.ErrorValue());
                return Outcome::Success(CanonicalCaptureDisposition::Captured);
            }

        private:
            const Record &row_;
            SaveRecordId id_;
        };

        SaveParticipantRegistrySnapshot Registry(const World &world, bool futurePlayer = false) {
            CanonicalStateParticipantRegistry registry;
            for (const auto index : {Authored, Spawn, Player}) {
                auto owner = Owner(index);
                if (futurePlayer && index == Player)
                    owner.schemaVersion = V<ParticipantSchemaVersion>(2);
                auto adapter = std::make_shared<CaptureAdapter>(world.records[index], owner.ownedRecords.front());
                REQUIRE(registry.Register(owner, adapter).HasValue());
            }
            return registry.Snapshot().Value();
        }

        /** @brief Finalize the three captured records and the reserved schema-two layout with production codecs. */
        FinalizedSaveArchive Save(const World &world, bool futurePlayer = false) {
            const auto registry = Registry(world, futurePlayer);
            auto builder = RuntimeSaveCaptureBuilder::Create(CaptureTestSupport::Provenance(registry), registry).Value();
            REQUIRE(builder.CaptureParticipants().HasValue());
            const auto snapshot = builder.Seal().Value();
            REQUIRE(snapshot.Records().size() == 3);
            std::vector<SaveSceneCanonicalLayoutEntry> tags;
            for (const auto &record : snapshot.Records())
                tags.push_back({record.Record().record, SaveSceneCanonicalRepresentation::Known});
            tags.push_back({SaveSceneCanonicalLayoutRecord(), SaveSceneCanonicalRepresentation::Known});
            std::ranges::sort(tags, {}, &SaveSceneCanonicalLayoutEntry::record);
            const auto layout = EncodeSaveSceneCanonicalLayout(tags).Value();
            const auto header = ArchiveReaderTest::Header();
            std::array<SaveSceneCanonicalRecord, 4> records;
            std::vector<SaveSceneCanonicalParticipant> owners;
            std::vector<PreservedSaveChunk> chunks;
            SaveGameManifest manifest{V<SaveSchemaVersion>(2)};
            const auto append = [&](SaveParticipantId owner, SaveRecordId id, std::span<const std::byte> bytes,
                                    ParticipantSchemaVersion version) {
                auto &record = records.at(owners.size());
                record = {id, bytes};
                owners.push_back({owner, version, std::span{&record, 1}});
                manifest.participants.push_back({owner, version, true, {id}});
                chunks.push_back({{id, owner, 0, bytes.size(), bytes.size(), 1, SaveChunkCodec::Raw, ComputeSha256(bytes)},
                                  {bytes.begin(), bytes.end()}});
            };
            append(SaveSceneCanonicalLayoutParticipant(), SaveSceneCanonicalLayoutRecord(), layout.Bytes(), V<ParticipantSchemaVersion>(1));
            for (const auto &record : snapshot.Records())
                append(record.Record().participant, record.Record().record, record.Segment(0), record.Record().schemaVersion);
            std::ranges::sort(owners, {}, &SaveSceneCanonicalParticipant::participant);
            std::ranges::sort(manifest.participants, {}, &SaveManifestParticipant::participant);
            std::ranges::sort(chunks, {}, [](const auto &chunk) {
                return chunk.entry.record;
            });
            const auto canonical = EncodeSaveSceneCanonicalState(header, owners).Value();
            manifest.canonicalState = ComputeCanonicalStateHash(canonical.Bytes());
            auto archive = SaveArchiveContainerWriter::Write(header, manifest, chunks, V<ArchiveFormatVersion>(2));
            REQUIRE(archive.HasValue());
            return std::move(archive).Value();
        }

        enum class Fault {
            None,
            FutureSchema,
            MissingDefinition,
            StaleGraph,
            LateFixup,
            Cancel,
            ProfileSwitch,
            StaleScene
        };

        struct Projection final : ICanonicalRestorePreparedState {
            Record row;
            Edge resolved;
            bool applied{};
        };

        /** @brief Staging transfers only fixed-size rows. A single aggregate publication replaces all live roots. */
        class Bundle final : public IStagedRestoreAggregatePublication {
        public:
            Bundle(World &world, GameProfileId profile, Fault selected)
                : live(world), expected(profile), active(profile), fault(selected) {}

            Result<void> ValidateAndArm() override {
                if (active != expected)
                    return Result<void>::Failure(MakeError(SaveErrors::NamespaceStale));
                return Result<void>::Success();
            }

            void PublishPrepared() noexcept override {
                live = candidate;
                ++publications;
            }

            World &live;
            GameProfileId expected;
            GameProfileId active;
            Fault fault;
            std::array<Projection, 3> projections;
            World candidate{};
            std::array<unsigned, 3> rollbacks{};
            unsigned transfers{};
            unsigned publications{};
        };

        class Participant final : public IStagedRestoreParticipant {
        public:
            Participant(Bundle &bundle, std::size_t index, ParticipantSchemaVersion schema, std::vector<std::byte> bytes)
                : bundle_(bundle), index_(index), bytes_(std::move(bytes)), owner_(Owner(index)),
                  requirement_{owner_.participant, schema, owner_.scope} {}

            const StagedRestoreParticipantRequirement &Requirement() const noexcept override {
                return requirement_;
            }

            Result<void> Decode(const StagedRestoreContext &) override {
                auto source = CanonicalValueReader::Create(bytes_);
                if (source.HasError())
                    return Result<void>::Failure(source.ErrorValue());
                auto reader = std::move(source).Value();
                const auto id = reader.ReadUtf8();
                const auto generation = reader.ReadUInt64();
                const auto link = reader.ReadUtf8();
                const auto incarnation = reader.ReadUInt64();
                const auto asset = reader.ReadUtf8();
                const auto value = reader.ReadUInt32();
                if (!id.HasValue() || !generation.HasValue() || !link.HasValue() || !incarnation.HasValue() || !asset.HasValue() ||
                    !value.HasValue() || !reader.RequireFinished().HasValue())
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreParticipantInvalid));
                const auto entity = PersistentEntityId::Parse(id.Value());
                const auto target = PersistentEntityId::Parse(link.Value());
                const auto definition = SaveAssetId::Parse(asset.Value());
                if (!entity.HasValue() || !target.HasValue() || !definition.HasValue())
                    return Result<void>::Failure(MakeError(SaveErrors::IdentityInvalid));
                decoded_ = {entity.Value(), generation.Value(), {target.Value(), incarnation.Value()}, definition.Value(), value.Value()};
                return Result<void>::Success();
            }

            Result<void> Validate(const StagedRestoreContext &) override {
                if (!decoded_.incarnation || !decoded_.reference.incarnation)
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreParticipantInvalid));
                return Result<void>::Success();
            }

            Result<void> Instantiate(const StagedRestoreContext &) override {
                projection_ = &bundle_.projections[index_];
                return Result<void>::Success();
            }

            const ICanonicalRestorePreparedState *PreparedState() const noexcept override {
                return projection_;
            }

            Result<void> ApplyState(const ICanonicalRestoreDependencyLookup &dependencies) override {
                if (!owner_.dependencies.empty() && !dependencies.Find(owner_.dependencies.front().participant))
                    return Result<void>::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                projection_->row = decoded_;
                projection_->applied = true;
                return Result<void>::Success();
            }

            Result<void> FixupReferences(const ICanonicalRestoreDependencyLookup &) override {
                return Result<void>::Failure(MakeError(SaveErrors::ReferenceResolutionInvalid));
            }

            Result<void> FixupReferences(const ICanonicalRestoreDependencyLookup &, const SaveRestoreReferenceView &references) override {
                const auto *edge = references.Find({1});
                const auto *asset = references.Find({2});
                if (!edge || !asset || references.references.size() != 2 || edge->owner != requirement_.participant ||
                    asset->owner != requirement_.participant || (bundle_.fault == Fault::LateFixup && index_ == Player))
                    return Result<void>::Failure(MakeError(SaveErrors::ReferenceResolutionInvalid));
                const auto *entity = std::get_if<SaveRestoreEntityTarget>(&edge->target);
                const auto *definition = std::get_if<SaveRestoreAssetTarget>(&asset->target);
                if (!entity || !definition || definition->identity != decoded_.definition)
                    return Result<void>::Failure(MakeError(SaveErrors::ReferenceResolutionInvalid));
                projection_->resolved = {entity->identity, entity->incarnation};
                return Result<void>::Success();
            }

            void PublishPrepared() noexcept override {
                bundle_.candidate.records[index_] = projection_->row;
                bundle_.candidate.graph[index_] = projection_->resolved;
                ++bundle_.transfers;
            }

            void RollbackPrepared() noexcept override {
                projection_ = nullptr;
                ++bundle_.rollbacks[index_];
            }

        private:
            Bundle &bundle_;
            std::size_t index_;
            std::vector<std::byte> bytes_;
            CanonicalStateParticipantDescriptor owner_;
            StagedRestoreParticipantRequirement requirement_;
            Record decoded_;
            Projection *projection_{};
        };

        /** @brief Resolve only against this transaction's applied projections, independent of engine allocation order. */
        class Resolver final : public IStagedRestoreReferenceResolver {
        public:
            Resolver(Bundle &bundle, bool reverse) : bundle_(bundle), reverse_(reverse) {}

            Result<SaveRestoreReferenceContext> Resolve(const StagedRestoreContext &context,
                                                        std::span<const StagedRestorePreparedParticipant> participants) override {
                using Outcome = Result<SaveRestoreReferenceContext>;
                if (participants.size() != bundle_.projections.size())
                    return Outcome::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                std::vector<SaveRestoreReferenceResult> results;
                using enum SaveRestoreReferenceDisposition;
                for (std::size_t i = 0; i < participants.size(); ++i) {
                    const auto &owner = participants[i].requirement.participant;
                    const auto &projection = bundle_.projections[i];
                    if (participants[i].state != &projection || !projection.applied)
                        return Outcome::Failure(MakeError(SaveErrors::RestoreAdapterContractInvalid));
                    const auto &row = projection.row;
                    const auto matches = std::ranges::count_if(bundle_.projections, [&](const Projection &other) {
                        return other.row.identity == row.reference.target && other.row.incarnation == row.reference.incarnation;
                    });
                    if (matches != 1)
                        return Outcome::Failure(MakeError(SaveErrors::ReferenceResolutionInvalid));
                    const bool missing = bundle_.fault == Fault::MissingDefinition && i == Spawn;
                    results.push_back({owner, {2}, missing ? OptionalAbsent : Resolved, true, SaveRestoreAssetTarget{row.definition}});
                    results.push_back(
                        {owner, {1}, Resolved, true, SaveRestoreEntityTarget{row.reference.target, row.reference.incarnation}});
                }
                if (reverse_)
                    std::ranges::reverse(results);
                return SaveRestoreReferenceContext::Create({context.sessionGeneration, context.registryGeneration, 101}, results, 6);
            }

        private:
            Bundle &bundle_;
            bool reverse_;
        };

        auto BuildReceipts(Bundle &bundle, const ValidatedSaveArchive &archive, bool reverse) {
            std::vector<std::unique_ptr<IStagedRestoreParticipant>> candidates;
            for (std::size_t i = 0; i < Names.size(); ++i) {
                const auto owner = Owner(i);
                const auto &owners = archive.Manifest().participants;
                const auto found = std::ranges::find(owners, owner.participant, &SaveManifestParticipant::participant);
                REQUIRE(found != owners.end());
                REQUIRE(found->chunks == owner.ownedRecords);
                auto chunk = archive.SelectChunk(owner.ownedRecords.front());
                REQUIRE(chunk.HasValue());
                REQUIRE(chunk.Value());
                candidates.push_back(std::make_unique<Participant>(bundle, i, found->schemaVersion, *std::move(chunk).Value()));
            }
            if (reverse)
                std::ranges::reverse(candidates);
            return candidates;
        }

        void VerifyCommit(StagedRestoreTransaction &transaction, const StagedRestoreActivationEvidence &evidence, Bundle &bundle,
                          const SaveOperationHandle &handle) {
            CHECK(bundle.publications == 1);
            CHECK(bundle.transfers == 3);
            CHECK(bundle.rollbacks == std::array<unsigned, 3>{});
            REQUIRE(handle.Snapshot());
            CHECK(handle.Snapshot()->commit == SaveOperationCommitOutcome::Committed);
            CHECK(transaction.Activate(evidence, bundle).HasError());
            CHECK(bundle.publications == 1);
        }

        void VerifyActivation(StagedRestoreTransaction &transaction, Bundle &bundle, const SaveOperationHandle &handle,
                              const StagedRestoreContext &context) {
            const auto fault = bundle.fault;
            if (fault == Fault::Cancel)
                REQUIRE(handle.RequestCancellation() == SaveCancellationRequestResult::Requested);
            if (fault == Fault::ProfileSwitch)
                bundle.active = Id<GameProfileId>(99);
            StagedRestoreActivationEvidence evidence{context.registryGeneration, context.sessionGeneration, context.sceneIncarnation};
            if (fault == Fault::StaleScene)
                ++evidence.sceneIncarnation;
            const auto activated = transaction.Activate(evidence, bundle);
            if (fault == Fault::None) {
                REQUIRE(activated.HasValue());
                VerifyCommit(transaction, evidence, bundle, handle);
                return;
            }
            const auto &error = fault == Fault::Cancel          ? SaveErrors::OperationCancelled
                                : fault == Fault::ProfileSwitch ? SaveErrors::NamespaceStale
                                                                : SaveErrors::RestoreActivationStale;
            RequireError(activated, error);
        }

        /** @brief Every invocation reopens the bytes, binds a new registry and reconstructs its entire inactive bundle. */
        void Restore(World &live, std::span<const std::byte> source, Fault fault, bool reverse) {
            const auto prior = live;
            const auto archive = SaveArchiveReader{}.Read(source);
            REQUIRE(archive.HasValue());
            REQUIRE(ValidateSaveSceneCanonicalArchive(archive.Value()).HasValue());
            Bundle bundle{live, archive.Value().Header().profile, fault};
            const auto registry = Registry(live);
            auto candidates = BuildReceipts(bundle, archive.Value(), reverse);
            auto operation =
                CreateSaveOperation({.operation = 1447, .kind = SaveOperationKind::Load, .maximumCompletionCallbacks = 1}).Value();
            const auto handle = operation.Handle();
            const StagedRestoreContext context{1447, registry.Generation(), 2, 100, 3};
            auto staged = StagedRestoreTransaction::Create(context, std::move(operation), registry, std::move(candidates));
            if (fault == Fault::FutureSchema) {
                RequireError(staged, SaveErrors::RestoreParticipantInvalid);
                CHECK(bundle.rollbacks == std::array<unsigned, 3>{1, 1, 1});
                CHECK(bundle.transfers == 0);
                CHECK(bundle.publications == 0);
                CHECK(live == prior);
                return;
            }
            REQUIRE(staged.HasValue());
            auto transaction = std::move(staged).Value();
            REQUIRE(transaction.SetReferenceResolver(std::make_unique<Resolver>(bundle, reverse)).HasValue());
            const auto prepared = transaction.Prepare();
            CHECK(live == prior);
            CHECK(bundle.transfers == 0);
            if (fault == Fault::MissingDefinition || fault == Fault::StaleGraph || fault == Fault::LateFixup) {
                RequireError(prepared, SaveErrors::ReferenceResolutionInvalid);
            } else {
                REQUIRE(prepared.HasValue());
                VerifyActivation(transaction, bundle, handle, context);
                if (fault == Fault::None)
                    return;
            }
            CHECK(bundle.publications == 0);
            CHECK(bundle.transfers == 0);
            CHECK(bundle.rollbacks == std::array<unsigned, 3>{1, 1, 1});
            REQUIRE(handle.Snapshot());
            CHECK(handle.Snapshot()->commit == SaveOperationCommitOutcome::NotCommitted);
            CHECK(live == prior);
        }

        void PublishWorld(const ProductSaveRoot &root, const SaveNamespaceId &owner, const World &world) {
            const auto archive = Save(world);
            auto storage = SaveFilesystemStorage::Open(root, owner);
            REQUIRE(storage.HasValue());
            REQUIRE(storage.Value().Replace(ArchiveReaderTest::Header().slot, archive.Bytes()).HasValue());
        }

        void VerifyRestart(const ProductSaveRoot &root, const SaveNamespaceId &owner, const World &expected) {
            const auto archive = Save(expected);
            auto storage = SaveFilesystemStorage::Open(root, owner);
            REQUIRE(storage.HasValue());
            const auto bytes = storage.Value().Read(ArchiveReaderTest::Header().slot, archive.Bytes().size());
            REQUIRE(bytes.HasValue());
            auto live = Golden();
            ++live.records[Spawn].value;
            const auto before = live;
            Restore(live, bytes.Value(), Fault::Cancel, false);
            CHECK(live == before);
            Restore(live, bytes.Value(), Fault::None, true);
            CHECK(live == expected);
            const auto repeated = Save(live);
            CHECK(std::ranges::equal(repeated.Bytes(), archive.Bytes()));
        }

        TEST_CASE("Client and headless authority restore distinct gameplay graphs from the same slot after restart",
                  "[runtime][save][world-restore][qualification][headless][authority]") {
            using namespace SaveFilesystemTest;
            TemporaryDirectory temporary;
            FixedEnvironment environment;
            environment.localApplicationData = (temporary.Path() / "Windows State").string();
            environment.home = (temporary.Path() / "Home State").string();
            environment.xdgStateHome = (temporary.Path() / "Linux State").string();
            const auto header = ArchiveReaderTest::Header();
            const SaveNamespaceId client{header.product, header.environment, UserProfileOwner{header.user, header.profile}};
            const SaveNamespaceId server{header.product, header.environment, ServerWorldOwner{Id<ServerStorageOwnerId>(5)}};
            auto authoritative = Golden();
            authoritative.records[Spawn].value += 17;
            authoritative.records[Player].reference = authoritative.graph[Player] = authoritative.graph[Spawn];
            for (const auto platform : {SaveRootPlatform::Windows, SaveRootPlatform::MacOS, SaveRootPlatform::Linux}) {
                CAPTURE(platform);
                const auto root = Resolve({.product = header.product, .platform = platform}, environment);
                PublishWorld(root, client, Golden());
                PublishWorld(root, server, authoritative);
                const auto reopened = Resolve({.product = header.product, .platform = platform}, environment);
                VerifyRestart(reopened, server, authoritative);
                VerifyRestart(reopened, client, Golden());
            }
        }

        TEST_CASE("World restore reconstructs the canonical gameplay graph across independent loads and receipt orders",
                  "[runtime][save][world-restore][qualification]") {
            const auto expected = Golden();
            const auto archive = Save(expected);
            for (const bool reverse : {true, false}) {
                World live{};
                Restore(live, archive.Bytes(), Fault::None, reverse);
                CHECK(live.records == expected.records);
                CHECK(live.graph == expected.graph);
                const auto repeated = Save(live);
                CHECK(std::ranges::equal(repeated.Bytes(), archive.Bytes()));
            }
        }

        TEST_CASE("A rejected world restore preserves all live roots and the next valid activation still succeeds",
                  "[runtime][save][world-restore][qualification]") {
            const auto fault = GENERATE(Fault::FutureSchema, Fault::MissingDefinition, Fault::StaleGraph, Fault::LateFixup, Fault::Cancel,
                                        Fault::ProfileSwitch, Fault::StaleScene);
            CAPTURE(fault);
            auto live = Golden();
            for (auto &row : live.records)
                row.value += 1000;
            live.records[Player].reference = live.graph[Player] = live.graph[Spawn];
            const auto before = Save(live);
            auto requested = Golden();
            if (fault == Fault::StaleGraph)
                --requested.records[Player].reference.incarnation;
            const auto rejected = Save(requested, fault == Fault::FutureSchema);
            Restore(live, rejected.Bytes(), fault, true);
            const auto preserved = Save(live);
            CHECK(std::ranges::equal(before.Bytes(), preserved.Bytes()));
            const auto retry = Save(Golden());
            Restore(live, retry.Bytes(), Fault::None, false);
            CHECK(live == Golden());
        }
    }  // namespace
}  // namespace Horo::Runtime
