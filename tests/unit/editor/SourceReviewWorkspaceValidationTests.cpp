#include "../../../apps/HoroEditor/app/EditorLocalAgentPatch.h"
#include "../../../apps/HoroEditor/app/EditorLocalAgentPatchCheckpoint.h"
#include "../../support/GatedFailedReviewBuild.h"
#include "../../support/NativePublicationFiles.h"
#include "../../support/SourceReviewTestWorkspace.h"
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Application/GameplayTestService.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "editor/screens/workspace/source/EditorSourceReviewCommands.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <fstream>
#include <iterator>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Proposals;
    using Horo::TestSupport::GatedFailedReviewBuild;
    using Horo::TestSupport::SourceReviewTestWorkspace;

    /** @brief Cancels the replacement after durable staging, before publication of the new decisions. */
    struct CancelStagedCheckpoint final : TestSupport::NativePublicationFiles {
        CancellationSource stop;
        std::filesystem::path staged;

        Result<void> WritePrivateDurable(const std::filesystem::path &path, std::span<const std::byte> bytes, bool &created,
                                         std::filesystem::perms permissions) override {
            auto result = native.WritePrivateDurable(path, bytes, created, permissions);
            if (result.HasValue()) {
                staged = path;
                stop.RequestCancellation();
            }
            return result;
        }
    };

    TEST_CASE("Recovered multi-file reviews apply only the approved text", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        const auto original = workspace.Snapshots();
        constexpr std::string_view patch = R"({"version":1,"files":[
            {"kind":"edit","path":"a.cpp","hunks":[{"offset":0,"before":"ba","after":"ca"},{"offset":2,"before":"se","after":"rt"}]},
            {"kind":"edit","path":"b.cpp","hunks":[{"offset":0,"before":"base","after":"agent"}]}
        ]})";
        auto offered = PrepareEditorLocalPatchReview(patch, {{original[0], original[1]}, "test", 1}, workspace.policy.Project(), 1);
        REQUIRE(offered.HasValue());
        auto review = std::move(offered).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {0, 0}, ReviewChoice::Accept).HasValue());
        REQUIRE(review.decisions.Decide(*review.plan, {0, 1}, ReviewChoice::Reject).HasValue());
        REQUIRE(review.decisions.Decide(*review.plan, {1}, ReviewChoice::Reject).HasValue());
        const auto lifetime = workspace.lifetime.Token();
        const auto &root = workspace.project.directory;
        REQUIRE(SaveEditorPatchCheckpoint(workspace.files, root, {review.proposal, review.decisions, review.offeredPaths}, lifetime)
                    .HasValue());

        const bool cancelReplacement = GENERATE(false, true);
        CAPTURE(cancelReplacement);
        if (cancelReplacement) {
            CancelStagedCheckpoint interrupted;
            ReviewDecisions replacement{review.proposal};
            REQUIRE(replacement.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
            const auto saved =
                SaveEditorPatchCheckpoint(interrupted, root, {review.proposal, replacement, review.offeredPaths}, interrupted.stop.Token());
            REQUIRE(saved.HasError());
            CHECK(saved.ErrorValue().code.Value() == Assets::AssetSourceErrors::Cancelled.code.Value());
            REQUIRE_FALSE(interrupted.staged.empty());
            CHECK_FALSE(std::filesystem::exists(interrupted.staged));
            const auto current = workspace.Snapshots();
            CHECK(current[0].SharesStateWith(original[0]));
            CHECK(current[1].SharesStateWith(original[1]));
        }

        const auto edited = workspace.documents.Edit(workspace.b.instance, {original[1].Revision(), 0, 4, "user"});
        REQUIRE(edited.HasValue());
        auto recovered = LoadEditorPatchCheckpoint(root, workspace.policy.Project(), workspace.Snapshots(), lifetime, &workspace.files);
        REQUIRE(recovered.HasValue());
        REQUIRE(recovered.Value());
        const auto &restored = *recovered.Value();
        REQUIRE(ValidateRestoredEditorPatchCheckpoint(restored).HasValue());
        CHECK(restored.decisions.Encode() == review.decisions.Encode());
        SourceReviewCommand apply;
        REQUIRE(QueueSourceReview(workspace.policy.Project(), restored.decisions, workspace.policy, restored.plan, lifetime, apply));
        REQUIRE(workspace.Process(apply));
        workspace.Drain();
        REQUIRE(workspace.reviews.Status().feedback == SourceTransactionFeedback::Applied);
        const auto applied = workspace.Snapshots();
        CHECK(applied[0].Text() == "case");
        CHECK(applied[0].Dirty());
        CHECK(applied[1].SharesStateWith(edited.Value()));
        CHECK_FALSE(workspace.reviews.IsAppliedSource(applied[1]));

        const auto readDisk = [&](const char *name) {
            std::ifstream source(root / name, std::ios::binary);
            REQUIRE(source.is_open());
            return std::string{std::istreambuf_iterator<char>{source}, {}};
        };
        CHECK(readDisk("a.cpp") == "base");
        SECTION("Undo restores only the applied buffer") {
            SourceReviewCommand undo;
            REQUIRE(workspace.reviews.QueueUndo(lifetime, undo));
            REQUIRE(workspace.Process(undo));
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Reverted);
            CHECK(workspace.Snapshots()[0].Text() == "base");
            CHECK(readDisk("a.cpp") == "base");
        }
        SECTION("An explicit save publishes only the approved hunk") {
            REQUIRE(workspace.documents.Save({workspace.a.instance, applied[0].Revision(), {}}, workspace.files).HasValue());
            CHECK(workspace.reviews.Status().disposition == SourceReviewDisposition::Saved);
            CHECK(readDisk("a.cpp") == "case");
        }
        CHECK(edited.Value().IsCurrent());
        CHECK(workspace.Snapshots()[1].Text() == "user");
        CHECK(readDisk("b.cpp") == "base");
    }

    TEST_CASE("An occupied rename destination during checkpoint recovery invalidates the accepted move",
              "[editor][source][review][history]") {
        struct Files final : TestSupport::NativePublicationFiles {
            std::filesystem::path occupant;
            mutable bool written{};

            Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
                if (!written && path.filename() == "a.cpp") {
                    std::ofstream output{occupant, std::ios::binary};
                    output << "external";
                    written = static_cast<bool>(output);
                }
                return native.InspectEntry(path);
            }
        };

        SourceReviewTestWorkspace workspace;
        const auto &root = workspace.project.directory;
        const auto lifetime = workspace.lifetime.Token();
        const auto sources = workspace.Snapshots();
        const std::array paths{SourceDocumentId::Parse("new.cpp").Value()};
        const EditorPatchReviewFiles destination{paths, root, workspace.files, lifetime};
        constexpr auto patch = R"({"version":1,"files":[{"kind":"rename","path":"a.cpp","destination":"new.cpp","hunks":[]}]})";
        auto prepared = PrepareEditorLocalPatchReview(patch, {{sources[0]}, "test", 1}, workspace.policy.Project(), 1, &destination);
        REQUIRE(prepared.HasValue());
        auto review = std::move(prepared).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
        REQUIRE(SaveEditorPatchCheckpoint(workspace.files, root, {review.proposal, review.decisions, review.offeredPaths}, lifetime)
                    .HasValue());

        Files files;
        files.occupant = root / GENERATE("new.cpp", "New.cpp");
        const auto blocked = LoadEditorPatchCheckpoint(root, workspace.policy.Project(), sources, lifetime, &files);
        REQUIRE(files.written);
        REQUIRE(blocked.HasError());
        CHECK(blocked.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
        CHECK(sources[0].IsCurrent());
        CHECK(std::filesystem::file_size(files.occupant) == 8);
        REQUIRE(std::filesystem::remove(files.occupant));
        const auto retry = LoadEditorPatchCheckpoint(root, workspace.policy.Project(), sources, lifetime, &workspace.files);
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value());
        CHECK(retry.Value()->decisions.Encode() == review.decisions.Encode());
    }

    TEST_CASE("Restoring a structural review respects drafts opened after the checkpoint", "[editor][source][review][history]") {
        SourceReviewTestWorkspace workspace;
        const auto original = workspace.Snapshots();
        const auto &root = workspace.project.directory;
        const auto lifetime = workspace.lifetime.Token();
        const std::array paths{SourceDocumentId::Parse("new.cpp").Value()};
        const EditorPatchReviewFiles destination{paths, root, workspace.files, lifetime};
        const auto patch = GENERATE(R"({"version":1,"files":[{"kind":"create","path":"new.cpp","text":"generated"}]})",
                                    R"({"version":1,"files":[{"kind":"rename","path":"a.cpp","destination":"new.cpp","hunks":[]}]})");
        auto offered = PrepareEditorLocalPatchReview(patch, {{original[0]}, "test", 1}, workspace.policy.Project(), 1, &destination);
        REQUIRE(offered.HasValue());
        auto review = std::move(offered).Value();
        REQUIRE(review.decisions.Decide(*review.plan, {}, ReviewChoice::Accept).HasValue());
        REQUIRE(SaveEditorPatchCheckpoint(workspace.files, root, {review.proposal, review.decisions, review.offeredPaths}, lifetime)
                    .HasValue());

        const auto directory = root / "new.cpp";
        REQUIRE(std::filesystem::create_directory(directory));
        const auto identity = workspace.project.Identity("new.cpp/user.cpp", 3);
        const auto draft = workspace.documents.StageNew(identity, directory / "user.cpp", "private draft");
        REQUIRE(draft.HasValue());
        REQUIRE(std::filesystem::remove(directory));
        const std::array sources{original[0], original[1], draft.Value()};
        const auto blocked = LoadEditorPatchCheckpoint(root, workspace.policy.Project(), sources, lifetime, &workspace.files);
        REQUIRE(blocked.HasError());
        CHECK(blocked.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
        CHECK(draft.Value().IsCurrent());
        CHECK(draft.Value().Text() == "private draft");
        CHECK_FALSE(std::filesystem::exists(directory));

        REQUIRE(workspace.documents.Close(identity.instance).HasValue());
        const auto retry = LoadEditorPatchCheckpoint(root, workspace.policy.Project(), workspace.Snapshots(), lifetime, &workspace.files);
        REQUIRE(retry.HasValue());
        REQUIRE(retry.Value());
        CHECK(retry.Value()->decisions.Encode() == review.decisions.Encode());
        CHECK(retry.Value()->offeredPaths == review.offeredPaths);
        CHECK(original[0].IsCurrent());
        CHECK(original[1].IsCurrent());
        CHECK_FALSE(std::filesystem::exists(directory));
    }

    /** @brief Drives the production workspace commands with isolated application service owners. */
    struct ReviewBuildWorkspace final {
        using Command = EditorWorkspaceViewCommand;
        using Validation = SourceReviewValidation;

        ReviewBuildWorkspace() {
            project.Put("int value = 1;\n", "source.cpp");
            REQUIRE(scene.Startup(lifetime.Token()).HasValue());
            const EditorWorkspaceDependencies dependencies{.mutations = &mutations,
                                                           .durableFiles = &files,
                                                           .jobs = &jobs,
                                                           .gameplay = {.builds = &builds,
                                                                        .environment = {.gameplaySdkPackage = project.directory},
                                                                        .tests = &tests,
                                                                        .testEnvironment = {.ctest = "ctest"}}};
            workspace =
                std::make_unique<EditorWorkspaceController>(project.directory, scene, Assets::AssetRegistrySnapshot{}, dependencies);
        }

        ~ReviewBuildWorkspace() {
            // Release held work before owner teardown, including when an assertion fails with the gate closed.
            process.Release();
        }

        /** @brief Apply the exact reviewed change and capture approval for its live audit. */
        EditorWorkspaceViewCommandData ApplyReview(
            const std::string_view patch =
                R"({"version":1,"files":[{"kind":"edit","path":"source.cpp","hunks":[{"offset":12,"before":"1","after":"2"}]}]})",
            const EditorPatchReviewFiles *destination = nullptr, const Validation expected = Validation::SaveRequired) {
            workspace->ProcessCommand(
                {.command = Command::OpenSourceFile,
                 .sourceOpenRequest = SourceOpenRequest{.path = project.directory / "source.cpp", .mode = SourceOpenMode::EmbeddedOnly}});
            REQUIRE(workspace->ViewModel().Source().documents.size() == 1);
            const auto source = workspace->ViewModel().Source().documents.front();
            auto proposal = PrepareEditorLocalPatchReview(patch, {{source}, "test", 1}, "validation-workspace", 1, destination);
            REQUIRE(proposal.HasValue());
            auto review = std::move(proposal).Value();
            REQUIRE(std::holds_alternative<FilePreview>(review.plan->entries.front()));
            std::vector<PathRule> rules;
            for (const auto &path : review.offeredPaths)
                rules.push_back({path, false});
            const auto policy = ProjectPolicy::Capture("validation-workspace", review.proposal.PolicyRevision(), std::move(rules));
            REQUIRE(policy.HasValue());
            const auto accepted = destination ? ReviewTarget{0} : ReviewTarget{};
            REQUIRE(review.decisions.Decide(*review.plan, accepted, ReviewChoice::Accept).HasValue());
            EditorWorkspaceViewCommandData command;
            REQUIRE(QueueSourceReviewApplication("validation-workspace", review.decisions, policy.Value(), review.plan, lifetime.Token(),
                                                 command));
            workspace->ProcessCommand(command);
            AwaitValidation(expected);
            const auto audit = workspace->ReadSourceReviewStatus().audit;
            REQUIRE(audit);
            return {.command = Command::BuildSourceReview, .sourceReviewLifetime = lifetime.Token(), .sourceReviewValidationAudit = audit};
        }

        /** @brief Pumps owner work while awaiting a status; the deadline reports a stalled fixture. */
        void AwaitValidation(const Validation expected) {
            REQUIRE(WaitUntil([&] {
                workspace->UpdateSourceAutosave(0, 0);
                return workspace->ReadSourceReviewStatus().validation == expected;
            }));
        }

        [[nodiscard]] bool HasBuildOperation() const {
            const auto snapshot = operations.SnapshotIfChanged(0);
            return snapshot && !snapshot->operations.empty();
        }

        /** @brief Waits for the only admitted isolated build to publish the expected terminal state. */
        void AwaitBuildTerminal(const OperationState expected) const {
            REQUIRE(WaitUntil([&] {
                const auto snapshot = operations.SnapshotIfChanged(0);
                return snapshot && snapshot->operations.size() == 1 && snapshot->operations.front().kind == OperationKind::Build &&
                       snapshot->operations.front().state == expected;
            }));
        }

        /** @brief Restores the structural transaction through the workspace's regular owner pump. */
        void AwaitReviewUndo() {
            REQUIRE(WaitUntil([&] {
                workspace->UpdateSourceAutosave(0, 0);
                return workspace->ReadSourceReviewStatus().feedback == SourceTransactionFeedback::Undone;
            }));
        }

        TestSupport::SourceProject project;
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        OperationStore operations{8, 8};
        BuildOutputStore output{32};
        GatedFailedReviewBuild process;
        Application::GameplayBuildService builds{process, jobs, files, &output, &operations};
        Application::GameplayTestService tests{process, jobs, files, operations, output};
        Runtime::RuntimeSceneService scene;
        CancellationSource lifetime;
        std::unique_ptr<EditorWorkspaceController> workspace;

    private:
        /** @brief Observes completion only; invocation ordering is controlled by the process gate. */
        template <typename Predicate> static bool WaitUntil(const Predicate &check) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
            do {
                if (check())
                    return true;
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            } while (std::chrono::steady_clock::now() < deadline);
            return false;
        }
    };

    TEST_CASE("Workspace review build runs only for approval of the exact saved source", "[editor][source][review][validation]") {
        using Validation = ReviewBuildWorkspace::Validation;
        ReviewBuildWorkspace fixture;
        auto &workspace = *fixture.workspace;
        auto &process = fixture.process;
        const auto approved = fixture.ApplyReview();
        workspace.ProcessCommand(approved);
        CHECK(process.Calls() == 0U);
        CHECK_FALSE(fixture.HasBuildOperation());
        REQUIRE(workspace.SaveSourceDocuments().HasValue());
        fixture.AwaitValidation(Validation::Ready);
        auto wrongReview = approved;
        wrongReview.sourceReviewValidationAudit = std::make_shared<const SourceReviewAudit>(*approved.sourceReviewValidationAudit);
        workspace.ProcessCommand(wrongReview);
        CHECK(process.Calls() == 0U);
        CHECK_FALSE(fixture.HasBuildOperation());
        workspace.ProcessCommand(approved);
        REQUIRE(process.WaitForInvocation());
        process.Release();
        fixture.AwaitValidation(Validation::BuildFailed);
        CHECK(process.Calls() == 1U);
        CHECK_FALSE(workspace.ReadSourceReviewStatus().canRunTests);
        CHECK(workspace.ViewModel().Source().documents.front().Text() == "int value = 2;\n");
    }

    TEST_CASE("Failed approved workspace build preserves a newer dirty review buffer", "[editor][source][review][validation]") {
        using Command = ReviewBuildWorkspace::Command;
        using Validation = ReviewBuildWorkspace::Validation;
        ReviewBuildWorkspace fixture;
        auto &workspace = *fixture.workspace;
        auto &process = fixture.process;
        auto approved = fixture.ApplyReview();
        const auto instance = workspace.ViewModel().Source().documents.front().Identity().instance;
        REQUIRE(workspace.SaveSourceDocuments().HasValue());
        fixture.AwaitValidation(Validation::Ready);
        workspace.ProcessCommand(approved);
        REQUIRE(process.WaitForInvocation());
        REQUIRE(workspace.ReadSourceReviewStatus().validation == Validation::Building);
        const auto saved = workspace.SourceDocuments().Snapshot(instance).Value();
        REQUIRE_FALSE(saved.Dirty());
        const auto edited = workspace.SourceDocuments().Edit(instance, {saved.Revision(), 12, 1, "3"});
        REQUIRE(edited.HasValue());
        CHECK(workspace.ReadSourceReviewStatus().validation == Validation::Stale);

        process.Release();
        fixture.AwaitBuildTerminal(OperationState::Failed);
        const auto stale = workspace.ReadSourceReviewStatus();
        CHECK(stale.validation == Validation::Stale);
        CHECK_FALSE(stale.canRunTests);
        approved.command = Command::TestSourceReview;
        workspace.ProcessCommand(approved);
        REQUIRE(fixture.operations.SnapshotIfChanged(0)->operations.size() == 1);
        CHECK(process.Calls() == 1U);
        const auto retained = workspace.SourceDocuments().Snapshot(instance).Value();
        CHECK(retained.Dirty());
        CHECK(retained.Revision() == edited.Value().Revision());
        CHECK(retained.Text() == "int value = 3;\n");
        std::ifstream disk(fixture.project.directory / "source.cpp", std::ios::binary);
        REQUIRE(disk);
        CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == "int value = 2;\n");
    }

    TEST_CASE("Undoing a saved source rename cancels its approved build before restoring files",
              "[editor][source][review][qualification]") {
        using Command = ReviewBuildWorkspace::Command;
        using Validation = ReviewBuildWorkspace::Validation;
        ReviewBuildWorkspace fixture;
        auto &workspace = *fixture.workspace;
        auto &process = fixture.process;
        const auto original = fixture.project.directory / "source.cpp";
        REQUIRE(std::filesystem::create_directory(fixture.project.directory / "nested"));
        const auto renamed = fixture.project.directory / "nested/renamed.cpp";
        const std::array paths{SourceDocumentId::Parse("nested/renamed.cpp").Value()};
        const EditorPatchReviewFiles destination{paths, fixture.project.directory, fixture.files, fixture.lifetime.Token()};
        REQUIRE(ObserveSourceDestination(paths.front(), destination.root, destination.files, destination.stop) == SourcePathState::Absent);
        constexpr auto patch =
            R"({"version":1,"files":[{"kind":"rename","path":"source.cpp","destination":"nested/renamed.cpp","hunks":[]}]})";
        auto approved = fixture.ApplyReview(patch, &destination, Validation::Ready);
        REQUIRE(workspace.ReadSourceReviewStatus().disposition == SourceReviewDisposition::Saved);
        REQUIRE_FALSE(std::filesystem::exists(original));
        const auto renamedSource = workspace.ViewModel().Source().documents.front();
        REQUIRE(renamedSource.Identity().key.source == paths.front());
        REQUIRE_FALSE(renamedSource.Dirty());
        {
            std::ifstream disk(renamed, std::ios::binary);
            REQUIRE(disk);
            CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == "int value = 1;\n");
        }
        workspace.ProcessCommand(approved);
        REQUIRE(process.WaitForInvocation());
        REQUIRE(workspace.ReadSourceReviewStatus().validation == Validation::Building);
        EditorWorkspaceViewCommandData undo;
        REQUIRE(workspace.QueueSourceReviewUndo(fixture.lifetime.Token(), undo));
        workspace.ProcessCommand(undo);
        REQUIRE(workspace.ReadSourceReviewStatus().feedback == SourceTransactionFeedback::Preparing);
        REQUIRE(process.CancellationRequested());
        process.Release();
        fixture.AwaitReviewUndo();
        fixture.AwaitBuildTerminal(OperationState::Cancelled);

        const auto status = workspace.ReadSourceReviewStatus();
        CHECK(status.disposition == SourceReviewDisposition::Reverted);
        CHECK_FALSE(status.canRunTests);
        workspace.ProcessCommand(approved);
        approved.command = Command::TestSourceReview;
        workspace.ProcessCommand(approved);
        REQUIRE(fixture.operations.SnapshotIfChanged(0)->operations.size() == 1);
        CHECK(process.Calls() == 1U);
        const auto restored = workspace.SourceDocuments().Snapshot(renamedSource.Identity().instance).Value();
        CHECK(restored.Identity().key.source.Value() == "source.cpp");
        CHECK(restored.Text() == "int value = 1;\n");
        CHECK_FALSE(restored.Dirty());
        CHECK_FALSE(std::filesystem::exists(renamed));
        std::ifstream disk(original, std::ios::binary);
        REQUIRE(disk);
        CHECK(std::string(std::istreambuf_iterator<char>{disk}, {}) == "int value = 1;\n");
    }
}  // namespace
