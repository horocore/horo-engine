#include "../../support/NativePublicationFiles.h"
#include "../../support/SourceReviewTestWorkspace.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Platform.h"
#include "editor/source_editor/SourceReviewHistory.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <thread>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Proposals;
    using Horo::TestSupport::SourceReviewTestWorkspace;

    TEST_CASE("An incremental acceptance cannot silently retain an obsolete reviewed file", "[editor][source][review]") {
        SourceReviewTestWorkspace workspace;
        const auto before = workspace.Snapshots();
        const auto proposal =
            ChangeSet::Capture(workspace.policy, {"incremental",
                                                  1,
                                                  {"provider", "model", "request"},
                                                  {EditFile{FileBase::Capture(before[0]).Value(), {{0, "base", "first"}}},
                                                   EditFile{FileBase::Capture(before[1]).Value(), {{0, "base", "second"}}}}})
                .Value();
        const std::array observations{SourcePathObservation{workspace.a.key.source, before[0]},
                                      SourcePathObservation{workspace.b.key.source, before[1]}};
        const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
        ReviewDecisions initial{proposal};
        REQUIRE(initial.Decide(plan, {0}, ReviewChoice::Accept).HasValue());
        const auto saved = initial.Encode();
        auto decisions = ReviewDecisions::Decode(proposal, plan, saved).Value();
        REQUIRE_FALSE(decisions.CanUndo());
        const auto changed = workspace.documents.Edit(workspace.a.instance, {before[0].Revision(), 0, 4, "manual"});
        REQUIRE(changed.HasValue());

        ReviewTarget next{1};
        SECTION("accept the next file") {}
        SECTION("accept an individual hunk") {
            next.hunk = 0;
        }
        const auto blocked = decisions.Decide(plan, next, ReviewChoice::Accept);
        REQUIRE(blocked.HasError());
        CHECK(blocked.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
        CHECK(decisions.Encode() == saved);
        CHECK_FALSE(decisions.CanUndo());
        CHECK(decisions.State({1}).Value() == ReviewState::Pending);

        REQUIRE(decisions.Decide(plan, {0}, ReviewChoice::Reject).HasValue());
        REQUIRE(decisions.Decide(plan, next, ReviewChoice::Accept).HasValue());
        CHECK(decisions.AcceptedFileCount() == 1);
        CHECK(ReviewDecisions::Decode(proposal, plan, decisions.Encode()).HasValue());
        REQUIRE(decisions.Undo(plan).Value());
        CHECK_FALSE(decisions.HasAcceptedChanges());
        CHECK(decisions.Undo(plan).HasError());
        const auto after = workspace.Snapshots();
        CHECK(after[0].SharesStateWith(changed.Value()));
        CHECK(after[1].SharesStateWith(before[1]));
        CHECK_FALSE(workspace.reviews.Status().canUndo);
    }

    TEST_CASE("Applied source validation follows exact changed buffers and retires after edits or undo", "[editor][source][review]") {
        SourceReviewTestWorkspace workspace;
        const auto before = workspace.Snapshots();
        CHECK_FALSE(workspace.reviews.IsAppliedSource(before[0]));
        REQUIRE(workspace.Process(workspace.Queue("validation", "changed")));
        workspace.Drain();
        const auto applied = workspace.Snapshots();
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
        CHECK_FALSE(workspace.reviews.IsAppliedSource(before[0]));
        CHECK(workspace.reviews.IsAppliedSource(applied[0]));
        CHECK(workspace.reviews.IsAppliedSource(applied[1]));
        CHECK(applied[0].Dirty());
        CHECK(applied[1].Dirty());

        SECTION("Editing one buffer retires only its validation receipt") {
            const auto edited = workspace.documents.Edit(workspace.a.instance, {applied[0].Revision(), 0, 1, "C"});
            REQUIRE(edited.HasValue());
            CHECK_FALSE(workspace.reviews.IsAppliedSource(applied[0]));
            CHECK_FALSE(workspace.reviews.IsAppliedSource(edited.Value()));
            CHECK(workspace.reviews.IsAppliedSource(applied[1]));
        }
        SECTION("Group undo retires all applied validation receipts") {
            SourceReviewCommand undo;
            REQUIRE(workspace.reviews.QueueUndo(workspace.lifetime.Token(), undo));
            REQUIRE(workspace.Process(undo));
            CHECK_FALSE(workspace.reviews.IsAppliedSource(applied[0]));
            CHECK_FALSE(workspace.reviews.IsAppliedSource(workspace.Snapshots()[0]));
        }
        SECTION("An empty deferred undo receipt preserves the applied review") {
            const SourceReviewCommand missing{std::shared_ptr<const SourceReviewUndoRequest>{}, workspace.lifetime.Token()};
            CHECK_FALSE(workspace.Process(missing));
            CHECK(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
            CHECK(workspace.reviews.Status().canUndo);
            CHECK(applied[0].IsCurrent());
            CHECK(applied[1].IsCurrent());
        }
    }

    TEST_CASE("Redacted source review history survives reopening without restoring edit authority", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        ProjectMutationCoordinator mutations{workspace.files};
        const auto command = workspace.Queue("private-provider-label", "agent replacement");
        REQUIRE(workspace.Process(command));
        workspace.Drain();
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
        const auto audit = workspace.reviews.Status().audit;
        REQUIRE(audit);
        workspace.reviews.RecordAppliedAudit(&workspace.jobs, workspace.project.directory, &mutations, &workspace.files);
        REQUIRE(workspace.reviews.Status().writingAudit);
        const auto waitForHistory = [&workspace, &mutations](SourceReviewTransactions &owner, const auto &pending) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (pending(owner.Status()) && std::chrono::steady_clock::now() < deadline) {
                owner.UpdateAuditHistory(&workspace.jobs, workspace.project.directory, &mutations, &workspace.files);
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
            REQUIRE_FALSE(pending(owner.Status()));
        };
        waitForHistory(workspace.reviews, [](const auto &state) {
            return state.writingAudit;
        });
        CHECK_FALSE(workspace.reviews.Status().auditHistoryError);

        auto expected = SourceReviewDisposition::Stale;
        SECTION("A history entry can survive an interrupted unsaved application") {
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Applied);
        }
        SECTION("Durable source saves advance the same historical transaction") {
            REQUIRE(workspace.documents.SaveAll(workspace.files).HasValue());
            expected = SourceReviewDisposition::Saved;
        }
        SECTION("Explicit group undo advances the same historical transaction") {
            SourceReviewCommand revert;
            REQUIRE(workspace.reviews.QueueUndo(workspace.lifetime.Token(), revert));
            REQUIRE(workspace.Process(revert));
            expected = SourceReviewDisposition::Reverted;
        }
        REQUIRE(workspace.reviews.DrainAuditHistory(&workspace.jobs, workspace.project.directory, &mutations, &workspace.files));
        CHECK_FALSE(workspace.reviews.Status().auditHistoryError);

        SourceReviewTransactions reopened;
        waitForHistory(reopened, [](const auto &state) {
            return !state.audit && !state.auditHistoryError;
        });
        const auto historical = reopened.Status();
        REQUIRE(historical.audit);
        CHECK(historical.audit->proposal.digest == audit->proposal.digest);
        CHECK(historical.audit->decisionDigest == audit->decisionDigest);
        CHECK(historical.feedback == SourceTransactionFeedback::None);
        CHECK(historical.disposition == expected);
        CHECK(historical.audit->historySequence == 1);
        CHECK_FALSE(historical.canUndo);
        SourceReviewCommand undo;
        CHECK_FALSE(reopened.QueueUndo(workspace.lifetime.Token(), undo));

        const auto historyPath = workspace.project.directory / ".horo/local/agent/source-review-history";
        std::ifstream stored(historyPath, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>{stored}, {}};
        for (const auto *sensitive : {"private-provider-label", "agent replacement", "a.cpp", "b.cpp", "provider"})
            CHECK(bytes.find(sensitive) == std::string::npos);
        std::ifstream disk(workspace.project.directory / "a.cpp", std::ios::binary);
        const std::string source{std::istreambuf_iterator<char>{disk}, {}};
        CHECK(source == (expected == SourceReviewDisposition::Saved ? "agent replacement" : "base"));
    }

    TEST_CASE("A prepared review waits for the previous application's audit update", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        ProjectMutationCoordinator mutations{workspace.files};
        const auto &root = workspace.project.directory;
        REQUIRE(workspace.Process(workspace.Queue("first-review", "first edit")));
        workspace.Drain();
        const auto first = workspace.reviews.Status().audit;
        REQUIRE(first);
        workspace.reviews.RecordAppliedAudit(&workspace.jobs, root, &mutations, &workspace.files);
        REQUIRE(workspace.reviews.DrainAuditHistory(&workspace.jobs, root, &mutations, &workspace.files));
        REQUIRE(workspace.documents.SaveAll(workspace.files).HasValue());
        const auto saved = workspace.Snapshots();

        REQUIRE(workspace.Process(workspace.Queue("second-review", "second edit")));
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Preparing);
        const auto jobs = workspace.jobs.SnapshotIfChanged(0);
        REQUIRE(jobs);
        REQUIRE_FALSE(jobs->jobs.empty());
        const auto preparation = jobs->jobs.back().id;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        auto prepared = workspace.jobs.Find(preparation);
        while (prepared && !prepared->terminalResult && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
            prepared = workspace.jobs.Find(preparation);
        }
        REQUIRE(prepared);
        REQUIRE(prepared->state == JobState::Succeeded);

        workspace.reviews.UpdateAuditHistory(&workspace.jobs, root, &mutations, &workspace.files);
        REQUIRE(workspace.reviews.Status().writingAudit);
        CHECK_FALSE(workspace.reviews.Poll(workspace.documents, &workspace.files));
        REQUIRE(saved[0].IsCurrent());
        REQUIRE(saved[1].IsCurrent());
        REQUIRE(workspace.reviews.DrainAuditHistory(&workspace.jobs, root, &mutations, &workspace.files));
        const auto durableFirst = ReadSourceReviewHistory(root);
        REQUIRE(durableFirst.HasValue());
        REQUIRE(durableFirst.Value());
        CHECK(durableFirst.Value()->proposal.digest == first->proposal.digest);
        CHECK(durableFirst.Value()->historySequence == 1);
        CHECK(durableFirst.Value()->disposition == SourceReviewDisposition::Saved);

        workspace.Drain();
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
        workspace.reviews.RecordAppliedAudit(&workspace.jobs, root, &mutations, &workspace.files);
        REQUIRE(workspace.reviews.DrainAuditHistory(&workspace.jobs, root, &mutations, &workspace.files));
        const auto durableSecond = ReadSourceReviewHistory(root);
        REQUIRE(durableSecond.HasValue());
        REQUIRE(durableSecond.Value());
        CHECK(durableSecond.Value()->proposal.digest == workspace.reviews.Status().audit->proposal.digest);
        CHECK(durableSecond.Value()->proposal.digest != first->proposal.digest);
        CHECK(durableSecond.Value()->historySequence == 2);
        CHECK(durableSecond.Value()->disposition == SourceReviewDisposition::Applied);
    }

    TEST_CASE("Orderly source review shutdown retries an unconfirmed outcome under the existing audit sequence",
              "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        ProjectMutationCoordinator mutations{workspace.files};
        const auto &root = workspace.project.directory;
        auto &reviews = workspace.reviews;
        const auto drain = [&] {
            return reviews.DrainAuditHistory(&workspace.jobs, root, &mutations, &workspace.files);
        };
        REQUIRE(workspace.Process(workspace.Queue("existing-audit", "approved text")));
        workspace.Drain();
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Applied);
        reviews.RecordAppliedAudit(&workspace.jobs, root, &mutations, &workspace.files);
        REQUIRE(drain());
        const auto initial = ReadSourceReviewHistory(root);
        REQUIRE(initial.HasValue());
        REQUIRE(initial.Value());
        REQUIRE(initial.Value()->disposition == SourceReviewDisposition::Applied);
        REQUIRE(workspace.documents.SaveAll(workspace.files).HasValue());

        auto expected = SourceReviewDisposition::Saved;
        SECTION("persist a durable save that raced with another project writer") {}
        SECTION("persist a grouped undo that raced with another project writer") {
            SourceReviewCommand undo;
            REQUIRE(reviews.QueueUndo(workspace.lifetime.Token(), undo));
            REQUIRE(workspace.Process(undo));
            REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Undone);
            expected = SourceReviewDisposition::Reverted;
        }
        {
            const auto competingWriter = mutations.TryAcquire({root, ProjectMutationOwner::Asset, "source-review-test"});
            REQUIRE(competingWriter.HasValue());
            CHECK_FALSE(drain());
            CHECK(reviews.Status().auditHistoryError);
            const auto blocked = ReadSourceReviewHistory(root);
            REQUIRE(blocked.HasValue());
            REQUIRE(blocked.Value());
            CHECK(blocked.Value()->disposition == SourceReviewDisposition::Applied);
        }
        REQUIRE(drain());
        CHECK_FALSE(reviews.Status().auditHistoryError);
        const auto recovered = ReadSourceReviewHistory(root);
        REQUIRE(recovered.HasValue());
        REQUIRE(recovered.Value());
        CHECK(recovered.Value()->historySequence == initial.Value()->historySequence);
        CHECK(recovered.Value()->proposal.digest == initial.Value()->proposal.digest);
        CHECK(recovered.Value()->disposition == expected);
        std::ifstream source(root / "a.cpp", std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>{source}, {}};
        CHECK(bytes == "approved text");
    }

    TEST_CASE("Source review shutdown retries the first audit without duplicating the application", "[editor][source][review][history]") {
        struct Files final : TestSupport::NativePublicationFiles {
            enum class Failure {
                None,
                BeforeCommit,
                AfterCommit
            };
            Failure next{};

            Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                             std::filesystem::perms mode) override {
                return native.WritePrivateDurable(path, bytes, created, mode);
            }

            Result<void> AtomicReplaceTracked(const std::filesystem::path &prepared, const std::filesystem::path &destination,
                                              AtomicFileReplacementReceipt &receipt) override {
                const auto failure = std::exchange(next, Failure::None);
                if (failure == Failure::BeforeCommit)
                    return Result<void>::Failure(MakeError(SourceDocumentErrors::ReadFailed));
                auto published = native.AtomicReplaceTracked(prepared, destination, receipt);
                if (failure == Failure::AfterCommit && receipt.WasCommitted())
                    return Result<void>::Failure(MakeError(SourceDocumentErrors::ReadFailed));
                return published;
            }
        } files;

        SourceReviewTestWorkspace workspace;
        ProjectMutationCoordinator mutations{files};
        const auto &root = workspace.project.directory;
        REQUIRE(workspace.Process(workspace.Queue("first-audit", "approved text")));
        workspace.Drain();
        auto &reviews = workspace.reviews;
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Applied);

        const auto failure = GENERATE(Files::Failure::BeforeCommit, Files::Failure::AfterCommit);
        files.next = failure;
        reviews.RecordAppliedAudit(&workspace.jobs, root, &mutations, &files);
        REQUIRE(reviews.Status().writingAudit);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (reviews.Status().writingAudit && std::chrono::steady_clock::now() < deadline) {
            reviews.UpdateAuditHistory(&workspace.jobs, root, &mutations, &files);
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE_FALSE(reviews.Status().writingAudit);
        REQUIRE(reviews.Status().auditHistoryError);
        const auto first = ReadSourceReviewHistory(root);
        REQUIRE(first.HasValue());
        REQUIRE(static_cast<bool>(first.Value()) == (failure == Files::Failure::AfterCommit));

        REQUIRE(workspace.documents.SaveAll(workspace.files).HasValue());
        REQUIRE(reviews.DrainAuditHistory(&workspace.jobs, root, &mutations, &files));
        const auto recovered = ReadSourceReviewHistory(root);
        REQUIRE(recovered.HasValue());
        REQUIRE(recovered.Value());
        CHECK(recovered.Value()->historySequence == 1);
        CHECK(recovered.Value()->disposition == SourceReviewDisposition::Saved);
        const auto historyPath = root / ".horo/local/agent/source-review-history";
        std::ifstream stored(historyPath, std::ios::binary);
        CHECK(std::count(std::istreambuf_iterator<char>{stored}, {}, '\n') == 2);
    }

    TEST_CASE("Recovered source history cannot be replayed or reassigned when recording Undo", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        ProjectMutationCoordinator mutations{workspace.files};
        const auto &root = workspace.project.directory;
        REQUIRE(workspace.Process(workspace.Queue("proposal", "reviewed")));
        workspace.Drain();
        const auto original = workspace.reviews.Status().audit;
        REQUIRE(original);
        REQUIRE(WriteSourceReviewHistory(root, *original, 0, SourceReviewDisposition::Applied, mutations, workspace.files).HasValue());
        const auto recovered = ReadSourceReviewHistory(root);
        REQUIRE(recovered.HasValue());
        REQUIRE(recovered.Value());
        const auto &record = *recovered.Value();
        REQUIRE_FALSE(record.revisions.empty());
        const auto sequence = record.historySequence;
        auto candidate = record;
        auto expected = sequence;
        SECTION("a recovered record is not a new application") {
            expected = 0;
        }
        SECTION("an Undo for a different source revision cannot replace the original evidence") {
            ++candidate.revisions.front().after;
        }
        const auto refused =
            WriteSourceReviewHistory(root, candidate, expected, SourceReviewDisposition::Reverted, mutations, workspace.files);
        REQUIRE(refused.HasError());
        const auto unchanged = ReadSourceReviewHistory(root);
        REQUIRE(unchanged.HasValue());
        REQUIRE(unchanged.Value());
        CHECK(unchanged.Value()->historySequence == sequence);
        CHECK(unchanged.Value()->disposition == SourceReviewDisposition::Applied);
        CHECK(unchanged.Value()->revisions.front().after == record.revisions.front().after);

        const auto undo = WriteSourceReviewHistory(root, record, sequence, SourceReviewDisposition::Reverted, mutations, workspace.files);
        REQUIRE(undo.HasValue());
        CHECK(undo.Value().sequence == sequence);
    }

    TEST_CASE("Source review history retains bounded records and preserves corrupt evidence", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        ProjectMutationCoordinator mutations{workspace.files};
        REQUIRE(workspace.Process(workspace.Queue("proposal", "reviewed")));
        workspace.Drain();
        REQUIRE(workspace.reviews.Status().audit);
        auto audit = *workspace.reviews.Status().audit;
        for (std::size_t index = 0; index <= SourceReviewHistoryCapacity; ++index) {
            audit.proposal.revision = index + 1;
            const auto written = WriteSourceReviewHistory(workspace.project.directory, audit, 0, SourceReviewDisposition::Applied,
                                                          mutations, workspace.files);
            REQUIRE(written.HasValue());
            CHECK(written.Value().sequence == index + 1);
            CHECK_FALSE(written.Value().durabilityError);
        }
        const auto latest = ReadSourceReviewHistory(workspace.project.directory);
        REQUIRE(latest.HasValue());
        REQUIRE(latest.Value());
        CHECK(latest.Value()->proposal.revision == SourceReviewHistoryCapacity + 1);
        constexpr auto historyName = ".horo/local/agent/source-review-history";
        const auto path = workspace.project.directory / historyName;
        {
            std::ifstream stored(path, std::ios::binary);
            CHECK(std::count(std::istreambuf_iterator<char>{stored}, {}, '\n') == SourceReviewHistoryCapacity + 1);
        }
        workspace.project.Put("interrupted", historyName);
        CHECK(ReadSourceReviewHistory(workspace.project.directory).HasError());
        CHECK(WriteSourceReviewHistory(workspace.project.directory, audit, 0, SourceReviewDisposition::Applied, mutations, workspace.files)
                  .HasError());
        std::ifstream stored(path, std::ios::binary);
        CHECK((std::string{std::istreambuf_iterator<char>{stored}, {}} == "interrupted"));
    }

    TEST_CASE("A reviewed creation stages an unsaved source with exact undo and explicit save", "[editor][source][review][create]") {
        TestSupport::SourceProject project;
        SourceFileOpenService open{project.directory};
        WorkspacePanelHost host;
        host.AttachDocumentIdentityRegistry(open.DocumentRegistry());
        NativeDurableFileSystem files;
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        SourceReviewTransactions reviews;
        CancellationSource lifetime;
        const auto path = SourceDocumentId::Parse("new.cpp").Value();
        const auto native = project.directory / path.Value();
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{path, false}}).Value();
        const auto proposal = ChangeSet::Capture(policy, {"proposal", 1, {"provider", "model", "request"}, {CreateFile{path, {}}}}).Value();
        const std::array observed{SourcePathObservation{path, SourcePathState::Absent}};
        const auto plan = std::make_shared<const WorkspaceEditPlan>(PlanWorkspaceEdits(proposal, policy, observed).Value());
        ReviewDecisions decisions{proposal};
        REQUIRE(decisions.Decide(*plan, {0}, ReviewChoice::Accept).HasValue());
        SourceReviewCommand apply;
        REQUIRE(QueueSourceReview(policy.Project(), decisions, policy, plan, lifetime.Token(), apply));
        REQUIRE(reviews.Process(apply, open.Documents(), &jobs, project.directory, &files, &open));
        std::optional<std::filesystem::path> occupied;
        enum class Destination {
            Vacant,
            Occupied,
            PortableAlias
        };
        const auto destination = GENERATE(Destination::Vacant, Destination::Occupied, Destination::PortableAlias);
        if (destination == Destination::Occupied) {
            project.Put("user file", path.Value().c_str());
            occupied = native;
        } else if (destination == Destination::PortableAlias) {
            const auto snapshot = jobs.SnapshotIfChanged(0);
            REQUIRE(snapshot);
            REQUIRE(snapshot->jobs.size() == 1);
            const auto preparation = snapshot->jobs.front().id;
            const auto timeout = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            auto prepared = jobs.Find(preparation);
            while (prepared && !prepared->terminalResult && std::chrono::steady_clock::now() < timeout) {
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
                prepared = jobs.Find(preparation);
            }
            REQUIRE(prepared);
            REQUIRE(prepared->state == JobState::Succeeded);
            project.Put("user file", "New.cpp");
            occupied = project.directory / "New.cpp";
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (reviews.Status().feedback == SourceTransactionFeedback::Preparing && std::chrono::steady_clock::now() < deadline) {
            static_cast<void>(reviews.Poll(open.Documents(), &files, &open, &host));
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        const auto id = open.DocumentRegistry().Find({DocumentKind::Source, path});
        if (occupied) {
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK_FALSE(id);
            CHECK(host.DocumentTabs().empty());
            CHECK_FALSE(reviews.Status().audit);
            std::ifstream existing(*occupied, std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{existing}, {}} == "user file"));
            return;
        }
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Applied);
        REQUIRE(id);
        CHECK(host.ActiveDocument() == id->instance);
        const auto draft = open.Documents().Snapshot(id->instance).Value();
        CHECK(draft.Dirty());
        CHECK(draft.BaseRevision() == 0);
        CHECK_FALSE(open.Documents().UpdateAutosave(120, 1, files));
        CHECK_FALSE(open.Documents().UpdateAutosave(120, 1, files));
        CHECK_FALSE(std::filesystem::exists(native));
        CHECK(EncodeSourceReviewAudit(*reviews.Status().audit).HasValue());

        SECTION("disk inspection distinguishes an absent draft from a competing empty file") {
            const auto absent = open.Documents().InspectDisk(id->instance);
            REQUIRE(absent.HasValue());
            CHECK(absent.Value().SharesStateWith(draft));
            CHECK(absent.Value().ExternalState() == SourceExternalState::InSync);
            CHECK(reviews.Status().canUndo);

            project.Put("", path.Value().c_str());
            const auto occupiedPath = open.Documents().InspectDisk(id->instance);
            REQUIRE(occupiedPath.HasValue());
            CHECK(occupiedPath.Value().ExternalState() == SourceExternalState::Changed);
            CHECK(occupiedPath.Value().Revision() == draft.Revision() + 1);
            CHECK(occupiedPath.Value().Dirty());
            CHECK_FALSE(draft.IsCurrent());
            CHECK_FALSE(reviews.Status().canUndo);
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Stale);
            const auto repeated = open.Documents().InspectDisk(id->instance);
            REQUIRE(repeated.HasValue());
            CHECK(repeated.Value().SharesStateWith(occupiedPath.Value()));

            REQUIRE(std::filesystem::remove(native));
            const auto vacant = open.Documents().InspectDisk(id->instance);
            REQUIRE(vacant.HasValue());
            CHECK(vacant.Value().ExternalState() == SourceExternalState::InSync);
            CHECK(vacant.Value().Revision() == draft.Revision() + 2);
            CHECK_FALSE(reviews.Status().canUndo);
            CHECK_FALSE(std::filesystem::exists(native));
        }
        SECTION("An explicit save materializes even an empty source") {
            const auto saved = open.Documents().Save({id->instance, draft.Revision(), {}}, files);
            REQUIRE(saved.HasValue());
            CHECK_FALSE(saved.Value().snapshot.Dirty());
            CHECK(std::filesystem::is_regular_file(native));
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Saved);
            const auto receipt = reviews.CaptureSavedReview(open.Documents());
            REQUIRE(receipt.HasValue());
            REQUIRE(receipt.Value().sources.size() == 1);
            CHECK(receipt.Value().sources.front().SharesStateWith(saved.Value().snapshot));
        }
        SECTION("Save All includes an empty approved draft and records it as saved") {
            const auto saved = open.Documents().SaveAll(files);
            REQUIRE(saved.HasValue());
            REQUIRE(saved.Value().size() == 1);
            CHECK(saved.Value().front().instance == id->instance);
            REQUIRE(saved.Value().front().result.HasValue());
            CHECK_FALSE(saved.Value().front().result.Value().snapshot.Dirty());
            REQUIRE(std::filesystem::is_regular_file(native));
            CHECK(std::filesystem::file_size(native) == 0);
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Saved);
        }
        SECTION("Undo retires the exact unsaved draft") {
            SourceReviewCommand undo;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), undo));
            REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Reverted);
            CHECK_FALSE(open.DocumentRegistry().Find(id->instance));
            host.RefreshDocuments();
            CHECK_FALSE(host.ActiveDocument());
            CHECK_FALSE(std::filesystem::exists(native));
        }
        SECTION("Undo cannot discard a different workspace's draft with the same identity and revision") {
            SourceReviewCommand undo;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), undo));
            SourceFileOpenService other{project.directory};
            const auto authored = other.StageNew(path, "user draft");
            REQUIRE(authored.HasValue());
            REQUIRE(authored.Value().Identity() == draft.Identity());
            REQUIRE(authored.Value().Revision() == draft.Revision());
            REQUIRE(reviews.Process(undo, other.Documents(), &jobs, project.directory, &files, &other));
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Applied);
            CHECK(reviews.Status().canUndo);
            CHECK(draft.IsCurrent());
            REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Reverted);
            CHECK_FALSE(draft.IsCurrent());
            const auto preserved = other.Documents().Snapshot(id->instance);
            REQUIRE(preserved.HasValue());
            CHECK(preserved.Value().SharesStateWith(authored.Value()));
            CHECK(preserved.Value().Text() == "user draft");
            CHECK_FALSE(std::filesystem::exists(native));
        }
        SECTION("An external file arriving before watcher notification blocks queued draft undo") {
            SourceReviewCommand undo;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), undo));
            project.Put("", "new.cpp");
            REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(draft.IsCurrent());
            CHECK(open.DocumentRegistry().IsCurrent(*id));
            CHECK(std::filesystem::is_regular_file(native));
        }
        SECTION("A stale undo cannot discard later authored text") {
            SourceReviewCommand undo;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), undo));
            REQUIRE(open.Documents().Edit(id->instance, {draft.Revision(), 0, 0, "authored"}).HasValue());
            REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(open.Documents().Snapshot(id->instance).Value().Text() == "authored");
        }
    }

    TEST_CASE("Source review applies and reverts edits and drafts together", "[editor][source][review][create]") {
        TestSupport::SourceProject project;
        project.Put("base");
        SourceFileOpenService open{project.directory};
        const auto source = *open.Open({.path = "code.cpp"}).Value().sourceSnapshot;
        const auto original = source.Identity();
        const auto first = SourceDocumentId::Parse("first.cpp").Value();
        const auto second = SourceDocumentId::Parse("second.cpp").Value();
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{original.key.source, false}, {first, false}, {second, false}}).Value();
        const auto proposal =
            ChangeSet::Capture(policy, {"drafts",
                                        1,
                                        {"provider", "model", "request"},
                                        {CreateFile{first, "first"}, EditFile{FileBase::Capture(source).Value(), {{0, "base", "edited"}}},
                                         CreateFile{second, ""}}})
                .Value();
        const std::array observed{SourcePathObservation{original.key.source, source}, SourcePathObservation{first, SourcePathState::Absent},
                                  SourcePathObservation{second, SourcePathState::Absent}};
        const auto plan = std::make_shared<const WorkspaceEditPlan>(PlanWorkspaceEdits(proposal, policy, observed).Value());
        ReviewDecisions decisions{proposal};
        REQUIRE(decisions.Decide(*plan, {}, ReviewChoice::Accept).HasValue());
        NativeDurableFileSystem files;
        enum class Scenario {
            OccupiedBeforeCommit,
            AliasBeforeUndo,
            EditedDraft,
            SuccessfulUndo
        };
        const auto scenario =
            GENERATE(Scenario::OccupiedBeforeCommit, Scenario::AliasBeforeUndo, Scenario::EditedDraft, Scenario::SuccessfulUndo);
        CAPTURE(scenario);
        if (scenario == Scenario::OccupiedBeforeCommit) {
            auto prepared = decisions.PrepareTransaction(policy, *plan);
            REQUIRE(prepared.HasValue());
            auto candidate = std::move(prepared).Value();
            REQUIRE(candidate.ObserveDisk(project.directory, files).HasValue());
            project.Put("other", "second.cpp");
            REQUIRE(candidate.CommitFileGroup(open, files).HasError());
            CHECK(source.IsCurrent());
            CHECK_FALSE(open.DocumentRegistry().Find({DocumentKind::Source, first}));
            CHECK_FALSE(open.DocumentRegistry().Find({DocumentKind::Source, second}));
            return;
        }

        WorkspacePanelHost host;
        host.AttachDocumentIdentityRegistry(open.DocumentRegistry());
        REQUIRE(host.OpenDocument(original.key).HasValue());
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        SourceReviewTransactions reviews;
        CancellationSource lifetime;
        SourceReviewCommand command;
        REQUIRE(QueueSourceReview("workspace", decisions, policy, plan, lifetime.Token(), command));
        REQUIRE(reviews.Process(command, open.Documents(), &jobs, project.directory, &files, &open));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (reviews.Status().feedback == SourceTransactionFeedback::Preparing && std::chrono::steady_clock::now() < deadline) {
            static_cast<void>(reviews.Poll(open.Documents(), &files, &open, &host));
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Applied);
        REQUIRE(host.DocumentTabs().size() == 3);
        REQUIRE(reviews.Status().audit);
        CHECK(EncodeSourceReviewAudit(*reviews.Status().audit).HasValue());
        const auto firstTab = open.DocumentRegistry().Find({DocumentKind::Source, first}).value();
        const auto secondTab = open.DocumentRegistry().Find({DocumentKind::Source, second}).value();
        const auto edited = open.Documents().Snapshot(original.instance).Value();
        CHECK(edited.Text() == "edited");
        CHECK(edited.DiskBase() == "base");
        CHECK(open.Documents().Snapshot(firstTab.instance).Value().Text() == "first");
        const auto empty = open.Documents().Snapshot(secondTab.instance).Value();
        CHECK(empty.Dirty());
        CHECK_FALSE(std::filesystem::exists(project.directory / "first.cpp"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "second.cpp"));
        SourceReviewCommand undo;
        REQUIRE(reviews.QueueUndo(lifetime.Token(), undo));
        if (scenario == Scenario::AliasBeforeUndo) {
            project.Put("external", "Second.cpp");
            REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(edited.IsCurrent());
            CHECK(empty.IsCurrent());
            CHECK(open.DocumentRegistry().IsCurrent(firstTab));
            CHECK(open.DocumentRegistry().IsCurrent(secondTab));
            CHECK(std::filesystem::file_size(project.directory / "Second.cpp") == 8);
            return;
        }
        if (scenario == Scenario::EditedDraft) {
            REQUIRE(open.Documents().Edit(secondTab.instance, {empty.Revision(), 0, 0, "authored"}).HasValue());
            REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(edited.IsCurrent());
            CHECK(open.DocumentRegistry().IsCurrent(firstTab));
            CHECK(open.Documents().Snapshot(secondTab.instance).Value().Text() == "authored");
            return;
        }
        REQUIRE(reviews.Process(undo, open.Documents(), &jobs, project.directory, &files, &open));
        CHECK(reviews.Status().feedback == SourceTransactionFeedback::Undone);
        CHECK(open.Documents().Snapshot(original.instance).Value().Text() == "base");
        host.RefreshDocuments();
        REQUIRE(host.DocumentTabs().size() == 1);
        CHECK(host.DocumentTabs().front().identity == original);
    }

    /** @brief Copy the path before Catch can consume a single-pass iterator when formatting successful assertions. */
    std::filesystem::path OnlyTrashEntry(const std::filesystem::path &trash) {
        auto entry = std::filesystem::directory_iterator{trash};
        REQUIRE((entry != std::filesystem::directory_iterator{}));
        const auto path = entry->path();
        ++entry;
        CHECK((entry == std::filesystem::directory_iterator{}));
        return path;
    }

    TEST_CASE("A confirmed deletion moves only the exact clean source and rolls back a failed move", "[editor][source][review][delete]") {
        struct Files final : TestSupport::NativePublicationFiles {
            bool failAfterCommit{};
            bool replaceSourceBeforeRollback{};
            bool failEveryDirectorySync{};
            mutable std::function<void()> onPayloadCheck;

            Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
                auto result = native.InspectEntry(path);
                if (onPayloadCheck && path.filename() == "payload")
                    std::exchange(onPayloadCheck, {})();
                return result;
            }

            Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                             std::filesystem::perms mode) override {
                return native.WritePrivateDurable(path, bytes, created, mode);
            }

            Result<void> MoveFileNoReplaceTracked(const std::filesystem::path &from, const std::filesystem::path &to,
                                                  AtomicFileReplacementReceipt &receipt) override {
                auto outcome = native.MoveFileNoReplaceTracked(from, to, receipt);
                if (receipt.WasCommitted() && (std::exchange(failAfterCommit, false) || failEveryDirectorySync)) {
                    if (replaceSourceBeforeRollback)
                        std::ofstream(from, std::ios::binary) << "new occupant";
                    return Result<void>::Failure(MakeError(SourceDocumentErrors::ReadFailed));
                }
                return outcome;
            }
        } files;

        TestSupport::SourceProject project;
        project.Put("saved content");
        SourceFileOpenService open{project.directory};
        const auto opened = open.Open({.path = "code.cpp"}).Value();
        const auto source = *opened.sourceSnapshot;
        const auto identity = source.Identity();
        const auto native = project.directory / "code.cpp";
        WorkspacePanelHost host;
        host.AttachDocumentIdentityRegistry(open.DocumentRegistry());
        REQUIRE(host.OpenDocument(identity.key).HasValue());
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        ProjectMutationCoordinator mutations{files};
        SourceReviewTransactions reviews;
        CancellationSource lifetime;
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{identity.key.source, false}}).Value();
        const auto proposal =
            ChangeSet::Capture(policy, {"proposal", 1, {"provider", "model", "request"}, {DeleteFile{FileBase::Capture(source).Value()}}})
                .Value();
        const std::array observed{SourcePathObservation{identity.key.source, source}};
        const auto plan = std::make_shared<const WorkspaceEditPlan>(PlanWorkspaceEdits(proposal, policy, observed).Value());
        ReviewDecisions decisions{proposal};
        REQUIRE(decisions.Decide(*plan, {0}, ReviewChoice::Accept).HasValue());
        CHECK(std::filesystem::is_regular_file(native));
        CHECK(source.IsCurrent());
        SourceReviewCommand apply;
        REQUIRE(QueueSourceReview("workspace", decisions, policy, plan, lifetime.Token(), apply));
        REQUIRE(reviews.Process(apply, open.Documents(), &jobs, project.directory, &files, &open));
        auto expected = SourceTransactionFeedback::Deleted;
        enum class Restoration {
            None,
            Original,
            Collision,
            DraftCollision,
            ReplacedPayload,
            FailedDurability
        };
        auto restoration = Restoration::None;
        SECTION("A newer user edit prevents removal") {
            REQUIRE(open.Documents().Edit(identity.instance, {source.Revision(), 0, 0, "authored "}).HasValue());
            expected = SourceTransactionFeedback::Conflict;
        }
        SECTION("Cancellation while checking the moved payload restores the original before closing its document") {
            files.onPayloadCheck = [&] {
                lifetime.RequestCancellation();
            };
            expected = SourceTransactionFeedback::Cancelled;
        }
        SECTION("A failed directory durability check restores the original path") {
            files.failAfterCommit = true;
            expected = SourceTransactionFeedback::ApplyFailed;
        }
        SECTION("A new occupant survives a failed rollback") {
            files.failAfterCommit = true;
            files.replaceSourceBeforeRollback = true;
            expected = SourceTransactionFeedback::DeleteRecovery;
        }
        SECTION("A visible rollback with unconfirmed durability keeps its manifest") {
            files.failEveryDirectorySync = true;
            expected = SourceTransactionFeedback::DeleteRecovery;
        }
        SECTION("Confirmation moves the exact saved source to Trash") {}
        SECTION("Review undo restores the file without creating a new draft") {
            restoration = Restoration::Original;
        }
        SECTION("Review undo preserves a case alias that now occupies the original name") {
            restoration = Restoration::Collision;
        }
        SECTION("Review undo preserves a draft staged while validating the Trash payload") {
            restoration = Restoration::DraftCollision;
        }
        SECTION("Review undo rejects a replaced Trash payload") {
            restoration = Restoration::ReplacedPayload;
        }
        SECTION("A failed restore returns the payload to Trash and can be retried") {
            restoration = Restoration::FailedDurability;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (reviews.Status().feedback == SourceTransactionFeedback::Preparing && std::chrono::steady_clock::now() < deadline) {
            static_cast<void>(reviews.Poll(open.Documents(), &files, &open, &host, &mutations));
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        CHECK(reviews.Status().feedback == expected);
        const auto trash = project.directory / ".horo/local/trash";
        if (expected == SourceTransactionFeedback::Cancelled) {
            CHECK(lifetime.Token().IsCancellationRequested());
            CHECK(source.IsCurrent());
            CHECK_FALSE(reviews.Status().audit);
            CHECK_FALSE(reviews.Status().canUndo);
        }
        if (files.failEveryDirectorySync) {
            CHECK(open.DocumentRegistry().Find(identity.instance) == identity);
            std::ifstream original(native, std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{original}, {}} == "saved content"));
            REQUIRE(std::filesystem::is_directory(trash));
            const auto entry = OnlyTrashEntry(trash);
            CHECK(std::filesystem::is_regular_file(entry / "source-review-manifest"));
            CHECK_FALSE(std::filesystem::exists(entry / "payload"));
            return;
        }
        if (expected == SourceTransactionFeedback::Deleted || expected == SourceTransactionFeedback::DeleteRecovery) {
            std::optional<SavedSourceReview> validation;
            if (expected == SourceTransactionFeedback::Deleted) {
                CHECK_FALSE(std::filesystem::exists(native));
                CHECK_FALSE(open.DocumentRegistry().Find(identity.instance));
                CHECK(reviews.Status().disposition == SourceReviewDisposition::Saved);
                auto receipt = reviews.CaptureSavedReview(open.Documents());
                REQUIRE(receipt.HasValue());
                CHECK(receipt.Value().sources.empty());
                REQUIRE(receipt.Value().removed.size() == 1);
                CHECK(receipt.Value().removed.front() == identity.key.source);
                CHECK(receipt.Value().VerifyDisk(project.directory, files, lifetime.Token()).HasValue());
                validation = std::move(receipt).Value();
            } else {
                CHECK(open.DocumentRegistry().Find(identity.instance) == identity);
                CHECK(reviews.Status().disposition == SourceReviewDisposition::Stale);
                std::ifstream occupant(native, std::ios::binary);
                CHECK((std::string{std::istreambuf_iterator<char>{occupant}, {}} == "new occupant"));
            }
            REQUIRE(reviews.Status().audit);
            CHECK(EncodeSourceReviewAudit(*reviews.Status().audit).HasValue());
            REQUIRE(std::filesystem::is_directory(trash));
            const auto item = OnlyTrashEntry(trash);
            const auto payload = item / "payload";
            {
                std::ifstream saved(payload, std::ios::binary);
                CHECK((std::string{std::istreambuf_iterator<char>{saved}, {}} == "saved content"));
            }
            CHECK(std::filesystem::is_regular_file(item / "source-review-manifest"));
            if (restoration == Restoration::None)
                return;
            const auto alias = project.directory / "Code.cpp";
            if (restoration == Restoration::Collision)
                std::ofstream(alias, std::ios::binary) << "other author";
            if (restoration == Restoration::ReplacedPayload) {
                REQUIRE(std::filesystem::remove(payload));
                std::ofstream(payload, std::ios::binary) << "saved content";
            }
            const auto undo = [&] {
                SourceReviewCommand revert;
                REQUIRE(reviews.QueueUndo(lifetime.Token(), revert));
                REQUIRE(reviews.Process(revert, open.Documents(), &jobs, project.directory, &files, &open, &mutations));
            };
            if (restoration == Restoration::DraftCollision) {
                std::optional<SourceDocumentSnapshot> draft;
                files.onPayloadCheck = [&] {
                    auto staged = open.StageNew(identity.key.source, "new draft");
                    if (staged.HasValue())
                        draft = std::move(staged).Value();
                };
                undo();
                REQUIRE(draft);
                CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
                CHECK(reviews.Status().canUndo);
                CHECK(draft->IsCurrent());
                CHECK(draft->Dirty());
                CHECK_FALSE(std::filesystem::exists(native));
                CHECK(std::filesystem::is_regular_file(payload));
                REQUIRE(open.CloseDocument(draft->Identity().instance, true).HasValue());
            }
            if (restoration == Restoration::FailedDurability) {
                files.failAfterCommit = true;
                undo();
                REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::UndoFailed);
                CHECK_FALSE(std::filesystem::exists(native));
                CHECK(std::filesystem::is_regular_file(payload));
            }
            undo();
            if (restoration == Restoration::Collision || restoration == Restoration::ReplacedPayload) {
                CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
                CHECK(std::filesystem::is_regular_file(payload));
                if (restoration == Restoration::Collision) {
                    std::ifstream disk(alias, std::ios::binary);
                    CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == "other author"));
                } else {
                    CHECK_FALSE(std::filesystem::exists(native));
                }
                return;
            }
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Undone);
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Reverted);
            CHECK_FALSE(reviews.Status().canUndo);
            CHECK_FALSE(std::filesystem::exists(payload));
            CHECK_FALSE(std::filesystem::exists(item));
            const auto reopened = open.Open({.path = "code.cpp"});
            REQUIRE(reopened.HasValue());
            REQUIRE(reopened.Value().sourceSnapshot);
            CHECK(reopened.Value().sourceSnapshot->Text() == "saved content");
            REQUIRE(validation);
            REQUIRE(std::filesystem::remove(native));
            const auto stale = validation->VerifyDisk(project.directory, files, lifetime.Token());
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
            CHECK_FALSE(reopened.Value().sourceSnapshot->Dirty());
        } else {
            CHECK(open.DocumentRegistry().Find(identity.instance) == identity);
            CHECK(std::filesystem::is_regular_file(native));
            std::ifstream original(native, std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{original}, {}} == "saved content"));
            CHECK_FALSE((std::filesystem::exists(trash) && !std::filesystem::is_empty(trash)));
        }
    }

    TEST_CASE("Confirmed rename keeps the active tab, authored text and history", "[editor][source][review][rename]") {
        struct Files final : TestSupport::NativePublicationFiles {
            bool failAfterCommit{};

            Result<void> MoveFileNoReplaceTracked(const std::filesystem::path &from, const std::filesystem::path &to,
                                                  AtomicFileReplacementReceipt &receipt) override {
                auto outcome = native.MoveFileNoReplaceTracked(from, to, receipt);
                if (receipt.WasCommitted() && std::exchange(failAfterCommit, false))
                    return Result<void>::Failure(MakeError(SourceDocumentErrors::ReadFailed));
                return outcome;
            }

            Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                             std::filesystem::perms mode) override {
                return native.WritePrivateDurable(path, bytes, created, mode);
            }
        } files;

        TestSupport::SourceProject project;
        project.Put("alpha beta");
        REQUIRE(std::filesystem::create_directory(project.directory / "nested"));
        SourceFileOpenService open{project.directory};
        const auto initial = *open.Open({.path = "code.cpp"}).Value().sourceSnapshot;
        const auto identity = initial.Identity();
        const auto edited = open.Documents().Edit(identity.instance, {initial.Revision(), 6, 4, "user"});
        REQUIRE(edited.HasValue());
        const auto source = edited.Value();
        const auto destination = SourceDocumentId::Parse("nested/moved.cpp").Value();
        WorkspacePanelHost host;
        host.AttachDocumentIdentityRegistry(open.DocumentRegistry());
        REQUIRE(host.OpenDocument(identity.key).HasValue());
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        ProjectMutationCoordinator mutations{files};
        SourceReviewTransactions reviews;
        CancellationSource lifetime;
        const auto policy = ProjectPolicy::Capture("workspace", 1, {{identity.key.source, false}, {destination, false}}).Value();
        const auto proposal =
            ChangeSet::Capture(policy, {"proposal",
                                        1,
                                        {"provider", "model", "request"},
                                        {RenameFile{FileBase::Capture(source).Value(), destination, {{0, "alpha", "renamed"}}}}})
                .Value();
        const std::array observed{SourcePathObservation{identity.key.source, source},
                                  SourcePathObservation{destination, SourcePathState::Absent}};
        const auto plan = std::make_shared<const WorkspaceEditPlan>(PlanWorkspaceEdits(proposal, policy, observed).Value());
        ReviewDecisions decisions{proposal};
        REQUIRE(decisions.Decide(*plan, {0}, ReviewChoice::Accept).HasValue());
        CHECK_FALSE(std::filesystem::exists(project.directory / "nested/moved.cpp"));
        SourceReviewCommand apply;
        REQUIRE(QueueSourceReview("workspace", decisions, policy, plan, lifetime.Token(), apply));
        REQUIRE(reviews.Process(apply, open.Documents(), &jobs, project.directory, &files, &open));
        const auto drain = [&] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (reviews.Status().feedback == SourceTransactionFeedback::Preparing && std::chrono::steady_clock::now() < deadline) {
                static_cast<void>(reviews.Poll(open.Documents(), &files, &open, &host, &mutations));
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
            REQUIRE(reviews.Status().feedback != SourceTransactionFeedback::Preparing);
            host.RefreshDocuments();
        };
        enum class RenameOutcome {
            Success,
            AliasCollision,
            DirectorySyncFailure
        };
        const auto outcome = GENERATE(RenameOutcome::Success, RenameOutcome::AliasCollision, RenameOutcome::DirectorySyncFailure);
        if (outcome == RenameOutcome::AliasCollision)
            project.Put("other author", "nested/Moved.cpp");
        files.failAfterCommit = outcome == RenameOutcome::DirectorySyncFailure;
        const auto expected = outcome == RenameOutcome::Success ? SourceTransactionFeedback::Renamed : SourceTransactionFeedback::Conflict;
        drain();
        REQUIRE(reviews.Status().feedback == expected);
        CHECK(host.ActiveDocument() == identity.instance);
        const auto current = open.Documents().Snapshot(identity.instance).Value();
        if (expected != SourceTransactionFeedback::Renamed) {
            CHECK(current.SharesStateWith(source));
            CHECK(open.DocumentRegistry().Find(identity.instance) == identity);
            CHECK(std::filesystem::is_regular_file(project.directory / "code.cpp"));
            const auto foreign = project.directory / "nested/Moved.cpp";
            if (std::filesystem::exists(foreign)) {
                std::ifstream existing(foreign, std::ios::binary);
                CHECK((std::string{std::istreambuf_iterator<char>{existing}, {}} == "other author"));
            }
            return;
        }
        CHECK(current.Identity().key.source == destination);
        CHECK(host.DocumentTabs().front().identity == current.Identity());
        CHECK(current.Text() == "renamed user");
        CHECK(current.DiskBase() == "alpha beta");
        CHECK(current.Dirty());
        CHECK_FALSE(std::filesystem::exists(project.directory / "code.cpp"));
        const auto movedPath = project.directory / "nested/moved.cpp";
        {
            std::ifstream disk(movedPath, std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == "alpha beta"));
        }
        SECTION("A saved rename records both the live destination and original path") {
            CHECK(reviews.CaptureSavedReview(open.Documents()).HasError());
            const auto saved = open.Documents().Save({identity.instance, current.Revision(), {}}, files);
            REQUIRE(saved.HasValue());
            const auto receipt = reviews.CaptureSavedReview(open.Documents());
            REQUIRE(receipt.HasValue());
            REQUIRE(receipt.Value().sources.size() == 1);
            CHECK(receipt.Value().sources.front().Identity().key.source == destination);
            REQUIRE(receipt.Value().removed.size() == 1);
            CHECK(receipt.Value().removed.front() == identity.key.source);
            REQUIRE(receipt.Value().VerifyDisk(project.directory, files, lifetime.Token()).HasValue());
            project.Put("replacement", "code.cpp");
            CHECK(receipt.Value().VerifyDisk(project.directory, files, lifetime.Token()).HasError());
        }
        SECTION("Document undo reverses text while the confirmed path stays current") {
            const auto undo = open.Documents().Undo(identity.instance, current.Revision());
            REQUIRE(undo.HasValue());
            CHECK(undo.Value().snapshot.Text() == "alpha user");
            CHECK(undo.Value().snapshot.Identity().key.source == destination);
            CHECK_FALSE(reviews.Status().canUndo);
        }
        SECTION("Review undo moves the saved file back and restores the pre-review dirty buffer") {
            SourceReviewCommand revert;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), revert));
            REQUIRE(reviews.Process(revert, open.Documents(), &jobs, project.directory, &files, &open));
            drain();
            REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Undone);
            CHECK(reviews.Status().disposition == SourceReviewDisposition::Reverted);
            CHECK_FALSE(reviews.Status().canUndo);
            CHECK_FALSE(std::filesystem::exists(movedPath));
            CHECK(host.ActiveDocument() == identity.instance);
            CHECK(host.DocumentTabs().front().identity == identity);
            const auto restored = open.Documents().Snapshot(identity.instance).Value();
            CHECK(restored.Text() == "alpha user");
            CHECK(restored.DiskBase() == "alpha beta");
            CHECK(restored.Dirty());
            std::ifstream disk(project.directory / "code.cpp", std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == "alpha beta"));
        }
        SECTION("Review undo rejects a source edit made after it was queued") {
            SourceReviewCommand revert;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), revert));
            REQUIRE(reviews.Process(revert, open.Documents(), &jobs, project.directory, &files, &open));
            const auto authored = open.Documents().Edit(identity.instance, {current.Revision(), 0, 7, "authored"});
            REQUIRE(authored.HasValue());
            drain();
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK_FALSE(reviews.Status().canUndo);
            CHECK(open.Documents().Snapshot(identity.instance).Value().SharesStateWith(authored.Value()));
            CHECK(std::filesystem::is_regular_file(movedPath));
            CHECK_FALSE(std::filesystem::exists(project.directory / "code.cpp"));
        }
        SECTION("Review undo leaves a new occupant of the original name intact") {
            project.Put("another source", "code.cpp");
            SourceReviewCommand revert;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), revert));
            REQUIRE(reviews.Process(revert, open.Documents(), &jobs, project.directory, &files, &open));
            drain();
            CHECK(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(reviews.Status().canUndo);
            CHECK(open.Documents().Snapshot(identity.instance).Value().SharesStateWith(current));
            CHECK(std::filesystem::is_regular_file(movedPath));
            std::ifstream original(project.directory / "code.cpp", std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{original}, {}} == "another source"));
        }
    }

    TEST_CASE("Reviewed deletions and renames publish together or restore every original path", "[editor][source][review][move]") {
        const bool includeDeletion = GENERATE(true, false);

        struct Files final : TestSupport::NativePublicationFiles {
            int failOnMove{};
            int moves{};
            const ErrorCodeDescriptor *nativeRefusal{};
            std::filesystem::path lateDraftOccupant;

            Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                             std::filesystem::perms mode) override {
                return native.WritePrivateDurable(path, bytes, created, mode);
            }

            Result<void> MoveFileNoReplaceTracked(const std::filesystem::path &from, const std::filesystem::path &to,
                                                  AtomicFileReplacementReceipt &receipt) override {
                ++moves;
                if (moves == failOnMove && nativeRefusal)
                    return Result<void>::Failure(MakeError(*nativeRefusal));
                auto moved = native.MoveFileNoReplaceTracked(from, to, receipt);
                if (moves == 1 && receipt.WasCommitted() && !lateDraftOccupant.empty()) {
                    std::ofstream external{lateDraftOccupant, std::ios::binary};
                    external << "external draft destination";
                }
                if (moves == failOnMove && receipt.WasCommitted())
                    return Result<void>::Failure(MakeError(SourceDocumentErrors::ReadFailed));
                return moved;
            }
        } files;

        TestSupport::SourceProject project;
        project.Put("alpha", "a.cpp");
        project.Put("beta", "b.cpp");
        project.Put("base", "edit.cpp");
        project.Put("remove", "delete.cpp");
        SourceFileOpenService open{project.directory};
        const auto a = *open.Open({.path = "a.cpp"}).Value().sourceSnapshot;
        const auto b = *open.Open({.path = "b.cpp"}).Value().sourceSnapshot;
        const auto edit = *open.Open({.path = "edit.cpp"}).Value().sourceSnapshot;
        const auto deletion = *open.Open({.path = "delete.cpp"}).Value().sourceSnapshot;
        const auto aPath = SourceDocumentId::Parse("new-a.cpp").Value();
        const auto bPath = SourceDocumentId::Parse("new-b.cpp").Value();
        const auto draft = SourceDocumentId::Parse("draft.cpp").Value();
        const auto policy = ProjectPolicy::Capture("workspace", 1,
                                                   {{a.Identity().key.source, false},
                                                    {b.Identity().key.source, false},
                                                    {edit.Identity().key.source, false},
                                                    {deletion.Identity().key.source, false},
                                                    {aPath, false},
                                                    {bPath, false},
                                                    {draft, false}})
                                .Value();
        const auto proposal = ChangeSet::Capture(policy, {"rename-group",
                                                          1,
                                                          {"provider", "model", "request"},
                                                          {RenameFile{FileBase::Capture(a).Value(), aPath, {{0, "alpha", "reviewed"}}},
                                                           RenameFile{FileBase::Capture(b).Value(), bPath, {}}, CreateFile{draft, "draft"},
                                                           EditFile{FileBase::Capture(edit).Value(), {{0, "base", "edited"}}},
                                                           DeleteFile{FileBase::Capture(deletion).Value()}}})
                                  .Value();
        const std::array observed{SourcePathObservation{a.Identity().key.source, a},
                                  SourcePathObservation{b.Identity().key.source, b},
                                  SourcePathObservation{edit.Identity().key.source, edit},
                                  SourcePathObservation{deletion.Identity().key.source, deletion},
                                  SourcePathObservation{aPath, SourcePathState::Absent},
                                  SourcePathObservation{bPath, SourcePathState::Absent},
                                  SourcePathObservation{draft, SourcePathState::Absent}};
        const auto plan = std::make_shared<const WorkspaceEditPlan>(PlanWorkspaceEdits(proposal, policy, observed).Value());
        ReviewDecisions decisions{proposal};
        REQUIRE(decisions.Decide(*plan, {}, ReviewChoice::Accept).HasValue());
        if (!includeDeletion) {
            const auto filesInReview = proposal.Files();
            const auto removal = std::ranges::find_if(filesInReview, [](const auto &file) {
                return std::holds_alternative<DeleteFile>(file);
            });
            REQUIRE(removal != filesInReview.end());
            REQUIRE(decisions.Decide(*plan, {static_cast<std::size_t>(removal - filesInReview.begin())}, ReviewChoice::Reject).HasValue());
        }
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        ProjectMutationCoordinator mutations{files};
        SourceReviewTransactions reviews;
        WorkspacePanelHost host;
        host.AttachDocumentIdentityRegistry(open.DocumentRegistry());
        REQUIRE(host.OpenDocument(a.Identity().key).HasValue());
        REQUIRE(host.OpenDocument(deletion.Identity().key).HasValue());
        CancellationSource lifetime;
        SourceReviewCommand command;
        REQUIRE(QueueSourceReview("workspace", decisions, policy, plan, lifetime.Token(), command));
        REQUIRE(reviews.Process(command, open.Documents(), &jobs, project.directory, &files, &open));
        bool cancelledBeforeMove = false;
        SECTION("Cancellation before publication starts preserves every original") {
            lifetime.RequestCancellation();
            cancelledBeforeMove = true;
        }
        SECTION("The second visible move cannot confirm durability") {
            files.failOnMove = 2;
        }
        SECTION("A cross-volume rejection retains its message after rolling back the first move") {
            files.failOnMove = 2;
            files.nativeRefusal = &DurableFileErrors::CrossVolume;
        }
        SECTION("A filesystem without exclusive moves reports platform support") {
            files.failOnMove = 2;
            files.nativeRefusal = &DurableFileErrors::MoveUnsupported;
        }
        SECTION("An external draft destination appears during the first visible move") {
            files.lateDraftOccupant = project.directory / "draft.cpp";
        }
        if (includeDeletion) {
            SECTION("The Trash move fails after completing both renames") {
                files.failOnMove = 3;
            }
        }
        SECTION("Every move reaches durability") {}
        const auto drain = [&] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (reviews.Status().feedback == SourceTransactionFeedback::Preparing && std::chrono::steady_clock::now() < deadline) {
                static_cast<void>(reviews.Poll(open.Documents(), &files, &open, &host, &mutations));
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
            host.RefreshDocuments();
        };
        drain();
        const auto trash = project.directory / ".horo/local/trash";
        if (cancelledBeforeMove || files.failOnMove || !files.lateDraftOccupant.empty()) {
            auto expected = SourceTransactionFeedback::Conflict;
            if (cancelledBeforeMove)
                expected = SourceTransactionFeedback::Cancelled;
            else if (files.nativeRefusal == &DurableFileErrors::CrossVolume)
                expected = SourceTransactionFeedback::CrossVolume;
            else if (files.nativeRefusal == &DurableFileErrors::MoveUnsupported)
                expected = SourceTransactionFeedback::MoveUnsupported;
            CHECK(reviews.Status().feedback == expected);
            if (files.lateDraftOccupant.empty()) {
                CHECK(files.moves == 2 * files.failOnMove - static_cast<int>(files.nativeRefusal != nullptr));
            } else {
                CHECK(files.moves == (includeDeletion ? 6 : 4));
                std::ifstream external{files.lateDraftOccupant, std::ios::binary};
                CHECK(std::string(std::istreambuf_iterator<char>{external}, {}) == "external draft destination");
            }
            CHECK_FALSE(reviews.Status().audit);
            CHECK(a.IsCurrent());
            CHECK(b.IsCurrent());
            CHECK(edit.IsCurrent());
            CHECK(deletion.IsCurrent());
            CHECK(open.DocumentRegistry().IsCurrent(a.Identity()));
            CHECK(open.DocumentRegistry().IsCurrent(b.Identity()));
            CHECK_FALSE(open.DocumentRegistry().Find({DocumentKind::Source, draft}));
            const auto read = [&](const char *name) {
                std::ifstream disk{project.directory / name, std::ios::binary};
                return std::string(std::istreambuf_iterator<char>{disk}, {});
            };
            CHECK(read("a.cpp") == "alpha");
            CHECK(read("b.cpp") == "beta");
            CHECK(read("edit.cpp") == "base");
            CHECK(read("delete.cpp") == "remove");
            if (files.lateDraftOccupant.empty())
                CHECK_FALSE(std::filesystem::exists(project.directory / "draft.cpp"));
            CHECK_FALSE(std::filesystem::exists(project.directory / "new-a.cpp"));
            CHECK_FALSE(std::filesystem::exists(project.directory / "new-b.cpp"));
            CHECK((!std::filesystem::exists(trash) || std::filesystem::is_empty(trash)));
            return;
        }
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Applied);
        CHECK(files.moves == (includeDeletion ? 3 : 2));
        CHECK(open.DocumentRegistry().Find(a.Identity().instance)->key.source == aPath);
        CHECK(open.DocumentRegistry().Find(b.Identity().instance)->key.source == bPath);
        CHECK(host.DocumentTabs().front().identity.key.source == aPath);
        const auto renamed = open.Documents().Snapshot(a.Identity().instance).Value();
        CHECK(renamed.Text() == "reviewed");
        CHECK(renamed.DiskBase() == "alpha");
        CHECK(open.Documents().Snapshot(edit.Identity().instance).Value().Text() == "edited");
        CHECK_FALSE(std::filesystem::exists(project.directory / "draft.cpp"));
        CHECK(std::filesystem::is_regular_file(project.directory / "new-a.cpp"));
        CHECK(std::filesystem::is_regular_file(project.directory / "new-b.cpp"));
        REQUIRE(reviews.Status().audit);
        CHECK(EncodeSourceReviewAudit(*reviews.Status().audit).HasValue());
        const auto deletedPath = project.directory / "delete.cpp";
        if (includeDeletion) {
            CHECK_FALSE(open.DocumentRegistry().Find(deletion.Identity().instance));
            CHECK_FALSE(deletion.IsCurrent());
            CHECK_FALSE(std::filesystem::exists(deletedPath));
            std::ifstream file(OnlyTrashEntry(trash) / "payload", std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{file}, {}} == "remove"));
        }
        const auto undo = [&] {
            SourceReviewCommand reverse;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), reverse));
            REQUIRE(reviews.Process(reverse, open.Documents(), &jobs, project.directory, &files, &open));
            drain();
        };
        project.Put("external", "draft.cpp");
        undo();
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
        CHECK(files.moves == (includeDeletion ? 3 : 2));
        CHECK(renamed.IsCurrent());
        CHECK(open.DocumentRegistry().Find({DocumentKind::Source, draft}).has_value());
        REQUIRE(std::filesystem::remove(project.directory / "draft.cpp"));
        project.Put("new occupant", "b.cpp");
        undo();
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
        CHECK(files.moves == (includeDeletion ? 3 : 2));
        {
            std::ifstream file(project.directory / "b.cpp", std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{file}, {}} == "new occupant"));
        }
        REQUIRE(std::filesystem::remove(project.directory / "b.cpp"));
        files.failOnMove = files.moves + 2;
        undo();
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Conflict);
        CHECK(open.DocumentRegistry().Find(a.Identity().instance)->key.source == aPath);
        CHECK(open.DocumentRegistry().Find(b.Identity().instance)->key.source == bPath);
        CHECK(open.DocumentRegistry().Find({DocumentKind::Source, draft}).has_value());
        CHECK(open.Documents().Snapshot(edit.Identity().instance).Value().Text() == "edited");
        CHECK(std::filesystem::is_regular_file(project.directory / "new-a.cpp"));
        CHECK(std::filesystem::is_regular_file(project.directory / "new-b.cpp"));
        CHECK(std::filesystem::exists(deletedPath) != includeDeletion);
        files.failOnMove = 0;
        undo();
        REQUIRE(reviews.Status().feedback == SourceTransactionFeedback::Undone);
        CHECK(open.DocumentRegistry().IsCurrent(a.Identity()));
        CHECK(open.DocumentRegistry().IsCurrent(b.Identity()));
        CHECK_FALSE(open.DocumentRegistry().Find({DocumentKind::Source, draft}));
        CHECK(open.Documents().Snapshot(a.Identity().instance).Value().Text() == "alpha");
        CHECK(open.Documents().Snapshot(edit.Identity().instance).Value().Text() == "base");
        CHECK(std::filesystem::is_regular_file(project.directory / "a.cpp"));
        CHECK(std::filesystem::is_regular_file(project.directory / "b.cpp"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "new-a.cpp"));
        CHECK_FALSE(std::filesystem::exists(project.directory / "new-b.cpp"));
        CHECK(std::filesystem::is_regular_file(deletedPath));
        if (includeDeletion) {
            CHECK(std::filesystem::is_empty(trash));
            CHECK_FALSE(open.DocumentRegistry().Find(deletion.Identity().instance));
            std::ifstream file(deletedPath, std::ios::binary);
            CHECK((std::string{std::istreambuf_iterator<char>{file}, {}} == "remove"));
        }
    }

    TEST_CASE("Overlapping review applications and group undo produce deterministic revisions", "[editor][source][review][concurrency]") {
        SourceReviewTestWorkspace workspace;
        constexpr std::uint64_t rounds = 24;
        for (std::uint64_t index = 0; index < rounds; ++index) {
            const auto alpha = workspace.Queue("alpha", "alpha");
            const auto beta = workspace.Queue("beta", "beta");
            const bool alphaFirst = index % 2 == 0;
            REQUIRE(workspace.Process(alphaFirst ? alpha : beta));
            workspace.Drain();
            REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Applied);
            const auto applied = workspace.Snapshots();
            CHECK(applied[0].Text() == (alphaFirst ? "alpha" : "beta"));
            CHECK(applied[0].Text() == applied[1].Text());
            CHECK(applied[0].Revision() == 2 + 2 * index);
            CHECK(applied[0].Revision() == applied[1].Revision());
            REQUIRE(workspace.Process(alphaFirst ? beta : alpha));
            workspace.Drain();
            CHECK(workspace.reviews.Status().feedback == SourceTransactionFeedback::Conflict);
            CHECK(applied[0].IsCurrent());
            CHECK(applied[1].IsCurrent());
            SourceReviewCommand undo;
            REQUIRE(workspace.reviews.QueueUndo(workspace.lifetime.Token(), undo));
            REQUIRE(workspace.Process(undo));
            CHECK(workspace.reviews.Status().feedback == SourceTransactionFeedback::Undone);
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Reverted);
            const auto restored = workspace.Snapshots();
            CHECK(restored[0].Text() == "base");
            CHECK(restored[1].Text() == "base");
            CHECK(restored[0].Revision() == 3 + 2 * index);
            CHECK(restored[0].Revision() == restored[1].Revision());
        }
    }

    TEST_CASE("A competing proposal cannot replace completed preparation before publication", "[editor][source][review][concurrency]") {
        SourceReviewTestWorkspace workspace;
        const auto first = workspace.Queue("first", "first");
        const auto second = workspace.Queue("second", "other");
        REQUIRE(workspace.Process(first));
        workspace.AwaitPrepared();
        const auto before = workspace.Snapshots();

        REQUIRE(workspace.Process(second));
        CHECK(workspace.reviews.Status().feedback == SourceTransactionFeedback::Preparing);
        CHECK(before[0].IsCurrent());
        CHECK(before[1].IsCurrent());
        workspace.Drain();

        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
        for (const auto &source : workspace.Snapshots()) {
            CHECK(source.Text() == "first");
            CHECK(source.Revision() == 2);
        }
        REQUIRE(workspace.Process(second));
        workspace.Drain();
        CHECK(workspace.reviews.Status().feedback == SourceTransactionFeedback::Conflict);
        for (const auto &source : workspace.Snapshots()) {
            CHECK(source.Text() == "first");
            CHECK(source.Revision() == 2);
        }
    }

    TEST_CASE("Source review disposition requires exact in-place saves for the entire applied group", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        REQUIRE(workspace.Process(workspace.Queue("proposal", "agent")));
        workspace.Drain();
        const auto applied = workspace.Snapshots();
        REQUIRE(workspace.reviews.Status().disposition == SourceReviewDisposition::Applied);
        CHECK(workspace.reviews.CaptureSavedReview(workspace.documents).HasError());
        REQUIRE(workspace.documents.Save({workspace.a.instance, applied[0].Revision(), {}}, workspace.files).HasValue());
        CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Applied);
        CHECK(workspace.reviews.CaptureSavedReview(workspace.documents).HasError());
        SECTION("Every changed source was saved at the applied revision") {
            REQUIRE(workspace.documents.Save({workspace.b.instance, applied[1].Revision(), {}}, workspace.files).HasValue());
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Saved);
            const auto receipt = workspace.reviews.CaptureSavedReview(workspace.documents);
            REQUIRE(receipt.HasValue());
            CHECK(receipt.Value().audit == workspace.reviews.Status().audit);
            REQUIRE(receipt.Value().sources.size() == 2);
            CHECK(receipt.Value().removed.empty());
            CHECK(std::ranges::all_of(receipt.Value().sources, &SourceDocumentSnapshot::IsCurrent));
            REQUIRE(receipt.Value().VerifyDisk(workspace.project.directory, workspace.files, workspace.lifetime.Token()).HasValue());
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            const auto stopped = receipt.Value().VerifyDisk(workspace.project.directory, workspace.files, cancelled.Token());
            REQUIRE(stopped.HasError());
            CHECK(stopped.ErrorValue().code.Value() == SourceDocumentErrors::Cancelled.code.Value());
            workspace.project.Put("other", "b.cpp");
            CHECK(receipt.Value().VerifyDisk(workspace.project.directory, workspace.files, workspace.lifetime.Token()).HasError());
            CHECK(receipt.Value().sources.back().IsCurrent());
            workspace.project.Put("agent", "b.cpp");
            REQUIRE(workspace.documents.Close(workspace.a.instance).HasValue());
            REQUIRE(workspace.documents.Close(workspace.b.instance).HasValue());
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Saved);
            CHECK(workspace.reviews.CaptureSavedReview(workspace.documents).HasError());
            CHECK(receipt.Value().VerifyDisk(workspace.project.directory, workspace.files, workspace.lifetime.Token()).HasError());
        }
        SECTION("Editing and restoring identical bytes invalidates the saved validation revision") {
            const auto saved = workspace.documents.Save({workspace.b.instance, applied[1].Revision(), {}}, workspace.files);
            REQUIRE(saved.HasValue());
            const auto revision = saved.Value().snapshot.Revision();
            REQUIRE(workspace.documents.Edit(workspace.b.instance, {revision, 0, 5, "user"}).HasValue());
            REQUIRE(workspace.documents.Edit(workspace.b.instance, {revision + 1, 0, 4, "agent"}).HasValue());
            CHECK_FALSE(workspace.Snapshots()[1].Dirty());
            CHECK(workspace.reviews.CaptureSavedReview(workspace.documents).HasError());
        }
        SECTION("An intervening user edit invalidates the unsaved review") {
            const auto edited = workspace.documents.Edit(workspace.b.instance, {applied[1].Revision(), 0, 5, "user"});
            REQUIRE(edited.HasValue());
            REQUIRE(workspace.documents.Save({workspace.b.instance, edited.Value().Revision(), {}}, workspace.files).HasValue());
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Stale);
        }
        CHECK_FALSE(workspace.reviews.Status().canUndo);
    }

    TEST_CASE("Saved review validation cannot borrow matching revisions from another workspace", "[editor][source][review][validation]") {
        SourceReviewTestWorkspace original;
        SourceReviewTestWorkspace other;
        const auto applyAndSave = [](SourceReviewTestWorkspace &workspace, const std::string &text) {
            REQUIRE(workspace.Process(workspace.Queue("proposal", text)));
            workspace.Drain();
            REQUIRE(workspace.documents.SaveAll(workspace.files).HasValue());
            REQUIRE(workspace.reviews.Status().disposition == SourceReviewDisposition::Saved);
        };
        applyAndSave(original, "reviewed");
        applyAndSave(other, GENERATE(false, true) ? "reviewed" : "different");
        const auto saved = original.Snapshots();
        const auto foreign = other.Snapshots();
        for (std::size_t i = 0; i < saved.size(); ++i) {
            REQUIRE(saved[i].Identity() == foreign[i].Identity());
            REQUIRE(saved[i].Revision() == foreign[i].Revision());
            REQUIRE(saved[i].BaseRevision() == foreign[i].BaseRevision());
        }
        const auto rejected = original.reviews.CaptureSavedReview(other.documents);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == Proposals::Errors::StaleBase.code.Value());
        const auto valid = original.reviews.CaptureSavedReview(original.documents);
        REQUIRE(valid.HasValue());
        CHECK(valid.Value().VerifyDisk(original.project.directory, original.files, original.lifetime.Token()).HasValue());
    }

    /** @brief Saves both approved revisions and checks their scan order before injecting file events. */
    SavedSourceReview SaveReviewForValidation(SourceReviewTestWorkspace &workspace) {
        REQUIRE(workspace.Process(workspace.Queue("proposal", "agent")));
        workspace.Drain();
        const auto applied = workspace.Snapshots();
        REQUIRE(workspace.documents.Save({workspace.a.instance, applied[0].Revision(), {}}, workspace.files).HasValue());
        REQUIRE(workspace.documents.Save({workspace.b.instance, applied[1].Revision(), {}}, workspace.files).HasValue());
        auto receipt = workspace.reviews.CaptureSavedReview(workspace.documents);
        REQUIRE(receipt.HasValue());
        REQUIRE(receipt.Value().sources.size() == 2);
        REQUIRE(receipt.Value().sources.front().Identity().key.source == workspace.a.key.source);
        return std::move(receipt).Value();
    }

    TEST_CASE("Cancelled multi-file review validation can retry the same saved revisions", "[editor][source][review][validation]") {
        struct Files final : TestSupport::NativePublicationFiles {
            mutable CancellationSource stop;

            Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
                if (path.filename() == "b.cpp")
                    stop.RequestCancellation();
                return native.InspectEntry(path);
            }
        } files;

        SourceReviewTestWorkspace workspace;
        const auto receipt = SaveReviewForValidation(workspace);

        const auto stopped = receipt.VerifyDisk(workspace.project.directory, files, files.stop.Token());
        REQUIRE(stopped.HasError());
        CHECK(stopped.ErrorValue().code.Value() == SourceDocumentErrors::Cancelled.code.Value());
        CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Saved);
        CHECK(std::ranges::all_of(receipt.sources, &SourceDocumentSnapshot::IsCurrent));
        CHECK(receipt.VerifyDisk(workspace.project.directory, workspace.files, workspace.lifetime.Token()).HasValue());
    }

    TEST_CASE("Saved multi-file validation rejects an earlier file changed during the scan", "[editor][source][review][validation]") {
        struct Files final : TestSupport::NativePublicationFiles {
            std::filesystem::path first;
            mutable bool changed{};

            Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
                if (!changed && path.filename() == "b.cpp") {
                    std::ofstream stream{first, std::ios::binary | std::ios::trunc};
                    stream << "external change";
                    changed = static_cast<bool>(stream);
                }
                return native.InspectEntry(path);
            }
        };

        SourceReviewTestWorkspace workspace;
        const auto receipt = SaveReviewForValidation(workspace);

        Files files;
        files.first = workspace.project.directory / "a.cpp";
        const auto verified = receipt.VerifyDisk(workspace.project.directory, files, workspace.lifetime.Token());
        REQUIRE(files.changed);
        REQUIRE(verified.HasError());
        CHECK(verified.ErrorValue().code.Value() == SourceDocumentErrors::SaveConflict.code.Value());
        CHECK(workspace.Snapshots()[0].Text() == "agent");
        CHECK(workspace.Snapshots()[1].Text() == "agent");
        std::ifstream external{files.first, std::ios::binary};
        const std::string disk{std::istreambuf_iterator<char>{external}, {}};
        CHECK(disk == "external change");
    }

    TEST_CASE("Source edits and retired workspace requests preserve all live documents", "[editor][source][review][concurrency]") {
        SourceReviewTestWorkspace workspace;
        const auto command = workspace.Queue("proposal", "agent");
        auto before = workspace.Snapshots();
        auto expected = SourceTransactionFeedback::Conflict;
        SECTION("A newer user edit") {
            REQUIRE(workspace.documents.Edit(workspace.b.instance, {1, 0, 4, "user"}).HasValue());
            before = workspace.Snapshots();
            CHECK(before[1].Text() == "user");
        }
        SECTION("Newer disk bytes before the next watcher observation") {
            workspace.project.Put("external", "b.cpp");
            REQUIRE(before[1].IsCurrent());
        }
        SECTION("The workspace is retired after the user queued Apply") {
            workspace.lifetime.RequestCancellation();
            expected = SourceTransactionFeedback::Cancelled;
        }
        REQUIRE(workspace.Process(command));
        workspace.Drain();
        CHECK(workspace.reviews.Status().feedback == expected);
        CHECK_FALSE(workspace.reviews.Status().canUndo);
        CHECK(before[0].IsCurrent());
        CHECK(before[1].IsCurrent());
    }

    TEST_CASE("The editor keeps source ownership during background review preparation", "[editor][source][review][concurrency]") {
        SourceReviewTestWorkspace workspace;
        const auto command = workspace.Queue("proposal", "agent");
        const auto before = workspace.Snapshots();
        REQUIRE(workspace.Process(command));
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Preparing);
        CHECK(before[0].IsCurrent());
        CHECK(before[1].IsCurrent());
        auto expected = SourceTransactionFeedback::Conflict;
        SECTION("A user edit arrives before publication") {
            REQUIRE(workspace.documents.Edit(workspace.b.instance, {1, 0, 4, "user"}).HasValue());
        }
        SECTION("The workspace is retired before publication") {
            workspace.lifetime.RequestCancellation();
            expected = SourceTransactionFeedback::Cancelled;
        }
        workspace.Drain();
        CHECK(workspace.reviews.Status().feedback == expected);
        CHECK(before[0].IsCurrent());
        CHECK(workspace.Snapshots()[1].Text() == (expected == SourceTransactionFeedback::Conflict ? "user" : "base"));
    }

    TEST_CASE("Source publication checks worker evidence after a same-size external rewrite", "[editor][source][review][concurrency]") {
        SourceReviewTestWorkspace workspace;
        const auto before = workspace.Snapshots();
        const auto evidence = SourceBatchDiskEvidence::Capture(workspace.project.directory, before, workspace.files);
        REQUIRE(evidence.HasValue());
        const std::array edits{SourceBatchEdit{before[0], {1, 0, 4, "new A"}}, SourceBatchEdit{before[1], {1, 0, 4, "new B"}}};
        const auto path = workspace.project.directory / "b.cpp";
        const auto previousTime = std::filesystem::last_write_time(path);
        workspace.project.Put("disk", "b.cpp");
        std::filesystem::last_write_time(path, previousTime);
        REQUIRE((std::filesystem::last_write_time(path) == previousTime));
        const auto applied = workspace.documents.EditBatchWithEvidence(edits, evidence.Value(), workspace.files);
        REQUIRE(applied.HasError());
        CHECK(applied.ErrorValue().code.Value() == SourceDocumentErrors::SaveConflict.code.Value());
        CHECK(before[0].IsCurrent());
        CHECK(before[1].IsCurrent());
    }

    TEST_CASE("Prepared source proposals still require live authority and unchanged files", "[editor][source][review][concurrency]") {
        SourceReviewTestWorkspace workspace;
        const auto command = workspace.Queue("proposal", "agent");
        const auto before = workspace.Snapshots();
        REQUIRE(workspace.Process(command));
        workspace.AwaitPrepared();
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Preparing);

        const auto path = workspace.project.directory / "b.cpp";
        auto expectedFeedback = SourceTransactionFeedback::Conflict;
        std::string_view expectedDisk = "disk";
        SECTION("same-size external rewrite with the original timestamp") {
            const auto previousTime = std::filesystem::last_write_time(path);
            workspace.project.Put(expectedDisk, "b.cpp");
            std::filesystem::last_write_time(path, previousTime);
            REQUIRE((std::filesystem::last_write_time(path) == previousTime));
        }
        SECTION("workspace closes after the worker completes") {
            workspace.lifetime.RequestCancellation();
            expectedFeedback = SourceTransactionFeedback::Cancelled;
            expectedDisk = "base";
        }

        CHECK_FALSE(workspace.reviews.Poll(workspace.documents, &workspace.files));
        const auto status = workspace.reviews.Status();
        CHECK(status.feedback == expectedFeedback);
        CHECK_FALSE(status.canUndo);
        CHECK_FALSE(status.audit);
        for (const auto &source : before) {
            CHECK(source.IsCurrent());
            CHECK_FALSE(source.Dirty());
            CHECK(source.Text() == "base");
        }
        const auto first = workspace.files.ReadFileBounded(workspace.project.directory / "a.cpp", 16, {});
        const auto second = workspace.files.ReadFileBounded(path, 16, {});
        REQUIRE(first.HasValue());
        REQUIRE(second.HasValue());
        CHECK(std::ranges::equal(first.Value(), std::string_view{"base"}));
        CHECK(std::ranges::equal(second.Value(), expectedDisk));
    }

    TEST_CASE("Source review applies the file limit atomically and preserves rejected sources", "[editor][source][review][concurrency]") {
        TestSupport::SourceProject project;
        SourceDocumentService documents{project.directory};
        SourceReviewTransactions reviews;
        NativeDurableFileSystem files;
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        CancellationSource lifetime;

        const auto maximumFiles = Limits{}.maximumFiles;
        const std::string original(16 * 1024, 'a');
        const std::string proposed(original.size(), 'b');
        const std::string externalEdit(original.size(), 'c');
        std::vector<PathRule> rules;
        std::vector<SourcePathObservation> observations;
        std::vector<SourceDocumentSnapshot> before;
        Draft draft{"full-review", 1, {"provider", "model", "request"}, {}};
        for (std::size_t index = 0; index < maximumFiles; ++index) {
            const auto name = "source-" + std::to_string(index) + ".cpp";
            const auto identity = project.Identity(name.c_str(), index + 1);
            project.Put(original, name.c_str());
            REQUIRE(documents.Open(identity, project.directory / name).HasValue());
            const auto captured = documents.Snapshot(identity.instance);
            REQUIRE(captured.HasValue());
            const auto &snapshot = before.emplace_back(captured.Value());
            rules.push_back({identity.key.source, false});
            observations.emplace_back(identity.key.source, snapshot);
            auto base = FileBase::Capture(snapshot);
            REQUIRE(base.HasValue());
            draft.files.emplace_back(EditFile{std::move(base).Value(), {{0, original, proposed}}});
        }
        const auto policy = ProjectPolicy::Capture("workspace", 1, std::move(rules));
        REQUIRE(policy.HasValue());
        const auto proposal = ChangeSet::Capture(policy.Value(), std::move(draft));
        REQUIRE(proposal.HasValue());
        auto planned = PlanWorkspaceEdits(proposal.Value(), policy.Value(), observations);
        REQUIRE(planned.HasValue());
        const auto plan = std::make_shared<const WorkspaceEditPlan>(std::move(planned).Value());
        ReviewDecisions decisions{proposal.Value()};
        REQUIRE(decisions.Decide(*plan, {}, ReviewChoice::Accept).HasValue());
        constexpr std::size_t rejected = 0;
        REQUIRE(decisions.Decide(*plan, {rejected}, ReviewChoice::Reject).HasValue());
        SourceReviewCommand apply;
        REQUIRE(QueueSourceReview(policy.Value().Project(), decisions, policy.Value(), plan, lifetime.Token(), apply));
        REQUIRE(reviews.Process(apply, documents, &jobs, project.directory, &files));

        using Feedback = SourceTransactionFeedback;
        auto expected = Feedback::Applied;
        const auto lastPath = project.directory / before.back().Identity().key.source.Value();
        SECTION("all accepted sources are current") {}
        SECTION("the last accepted source changes before publication") {
            project.Put(externalEdit, lastPath.filename().string().c_str());
            expected = Feedback::Conflict;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (reviews.Status().feedback == Feedback::Preparing && std::chrono::steady_clock::now() < deadline) {
            static_cast<void>(reviews.Poll(documents, &files));
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE(reviews.Status().feedback == expected);
        CHECK(reviews.Status().canUndo == (expected == Feedback::Applied));
        for (std::size_t index = 0; index < before.size(); ++index) {
            CAPTURE(index);
            const auto &snapshot = before[index];
            const auto current = documents.Snapshot(snapshot.Identity().instance);
            REQUIRE(current.HasValue());
            const bool changed = expected == Feedback::Applied && index != rejected;
            CHECK(current.Value().Text() == (changed ? proposed : original));
            CHECK(current.Value().Dirty() == changed);
            CHECK(snapshot.IsCurrent() == !changed);
            const auto file = files.ReadFileBounded(project.directory / snapshot.Identity().key.source.Value(), original.size(), {});
            REQUIRE(file.HasValue());
            const bool external = expected == Feedback::Conflict && index + 1 == before.size();
            CHECK(std::ranges::equal(file.Value(), external ? externalEdit : original));
        }
        if (expected == Feedback::Applied) {
            SourceReviewCommand undo;
            REQUIRE(reviews.QueueUndo(lifetime.Token(), undo));
            REQUIRE(reviews.Process(undo, documents, &jobs, project.directory, &files));
            REQUIRE(reviews.Status().feedback == Feedback::Undone);
            for (const auto &snapshot : before) {
                const auto restored = documents.Snapshot(snapshot.Identity().instance);
                REQUIRE(restored.HasValue());
                CHECK(restored.Value().Text() == original);
                CHECK_FALSE(restored.Value().Dirty());
            }
        }
    }
}  // namespace
