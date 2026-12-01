#pragma once

/** @file SourceReviewTestWorkspace.h @brief Shared detached review transaction fixture. */

#include "SourceDocumentTestProject.h"
#include "editor/source_editor/SourceReviewApplication.h"

#include <array>
#include <chrono>
#include <thread>

namespace Horo::TestSupport {
    /** @brief Owns an isolated source project with two current source leases and one review worker. */
    struct SourceReviewTestWorkspace final {
        SourceProject project;
        Editor::SourceDocumentService documents{project.directory};
        Editor::DocumentIdentity a = project.Identity("a.cpp", 1);
        Editor::DocumentIdentity b = project.Identity("b.cpp", 2);
        Editor::Proposals::ProjectPolicy policy =
            Editor::Proposals::ProjectPolicy::Capture("workspace", 1, {{a.key.source, false}, {b.key.source, false}}).Value();
        Editor::SourceReviewTransactions reviews;
        NativeDurableFileSystem files;
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
        CancellationSource lifetime;

        SourceReviewTestWorkspace() {
            project.Put("base", "a.cpp");
            project.Put("base", "b.cpp");
            REQUIRE(documents.Open(a, project.directory / "a.cpp").HasValue());
            REQUIRE(documents.Open(b, project.directory / "b.cpp").HasValue());
        }

        /** @brief Captures a second independent accepted proposal against the currently visible source leases. */
        Editor::SourceReviewCommand Queue(const std::string &id, const std::string &text) {
            using namespace Editor::Proposals;
            const auto first = documents.Snapshot(a.instance).Value();
            const auto second = documents.Snapshot(b.instance).Value();
            const auto proposal =
                ChangeSet::Capture(policy, {id,
                                            1,
                                            {"provider", "model", "request"},
                                            {EditFile{FileBase::Capture(first).Value(), {{0, std::string{first.Text()}, text}}},
                                             EditFile{FileBase::Capture(second).Value(), {{0, std::string{second.Text()}, text}}}}})
                    .Value();
            const std::array observations{SourcePathObservation{a.key.source, first}, SourcePathObservation{b.key.source, second}};
            const auto planned = PlanWorkspaceEdits(proposal, policy, observations);
            REQUIRE(planned.HasValue());
            const auto plan = std::make_shared<const WorkspaceEditPlan>(planned.Value());
            ReviewDecisions decisions{proposal};
            REQUIRE(decisions.Decide(*plan, {}, ReviewChoice::Accept).HasValue());
            Editor::SourceReviewCommand command;
            REQUIRE(QueueSourceReview(policy.Project(), decisions, policy, plan, lifetime.Token(), command));
            CHECK_FALSE(QueueSourceReview(policy.Project(), decisions, policy, plan, lifetime.Token(), command));
            return command;
        }

        /** @brief Reads both roots at the same owner-lane checkpoint. */
        auto Snapshots() {
            return std::array{documents.Snapshot(a.instance).Value(), documents.Snapshot(b.instance).Value()};
        }

        /** @brief Drains the exact worker publication with a finite fixture deadline. */
        void Drain() {
            using Editor::Proposals::SourceTransactionFeedback;
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (reviews.Status().feedback == SourceTransactionFeedback::Preparing && std::chrono::steady_clock::now() < deadline) {
                static_cast<void>(reviews.Poll(documents, &files));
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
            REQUIRE(reviews.Status().feedback != SourceTransactionFeedback::Preparing);
        }

        /** @brief Waits until the sole preparation worker finishes, without publishing on the owner lane. */
        void AwaitPrepared() {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
            while (std::chrono::steady_clock::now() < deadline) {
                const auto snapshot = jobs.SnapshotIfChanged(0);
                if (snapshot && snapshot->jobs.size() == 1 && snapshot->jobs.front().terminalResult) {
                    REQUIRE(snapshot->jobs.front().state == JobState::Succeeded);
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
            FAIL("Source review preparation did not finish");
        }

        /** @brief Dispatches through the same authority used to verify publication. */
        bool Process(const Editor::SourceReviewCommand &command) {
            return reviews.Process(command, documents, &jobs, project.directory, &files);
        }
    };
}  // namespace Horo::TestSupport
