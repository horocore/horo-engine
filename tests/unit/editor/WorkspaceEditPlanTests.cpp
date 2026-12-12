#include "../../support/NativePublicationFiles.h"
#include "../../support/SourceDocumentTestProject.h"
#include "Horo/Editor/ProposedChangeSet.h"
#include "Horo/Foundation/Platform.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <nlohmann/json.hpp>
#include <span>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Editor::Proposals;

    SourceDocumentId Path(std::string_view name) {
        return SourceDocumentId::Parse(name).Value();
    }

    struct Workspace final {
        TestSupport::SourceProject project;
        SourceDocumentService documents{project.directory};
        ProjectPolicy policy = ProjectPolicy::Capture("workspace", 1, {{Path("src"), true}}).Value();

        Workspace() {
            std::filesystem::create_directory(project.directory / "src");
        }

        SourceDocumentSnapshot Open(const char *name, std::string_view text, std::uint64_t instance = 1) {
            project.Put(text, name);
            return documents.Open(project.Identity(name, instance), project.directory / name).Value();
        }

        ChangeSet Build(std::vector<FileOperation> files) const {
            return ChangeSet::Capture(policy, {"proposal", 1, {"provider", "model", "request"}, std::move(files)}).Value();
        }
    };

    struct ReviewBatchFixture final {
        std::string before;
        std::string after;
        std::vector<SourceDocumentSnapshot> originals;
        std::vector<SourcePathObservation> observations;
        std::vector<FileOperation> edits;
    };

    /** @brief Opens a proposal-sized batch with an independent hunk on every line. */
    ReviewBatchFixture OpenReviewBatch(Workspace &workspace, const Limits &limits) {
        ReviewBatchFixture batch;
        std::vector<TextHunk> hunks;
        for (std::size_t index = 0; index < limits.maximumHunksPerFile; ++index) {
            hunks.emplace_back(batch.before.size(), "old", "new");
            batch.before += "old\n";
            batch.after += "new\n";
        }
        for (std::size_t index = 0; index < limits.maximumFiles; ++index) {
            const auto name = std::format("src/review-{}.cpp", 100 + index);
            const auto source = workspace.Open(name.c_str(), batch.before, index + 1);
            batch.originals.push_back(source);
            batch.observations.emplace_back(source.Identity().key.source, source);
            batch.edits.emplace_back(EditFile{FileBase::Capture(source).Value(), hunks});
        }
        return batch;
    }

    /** @brief Verifies every reviewed file still contains the bytes that were admitted. */
    void CheckReviewDisk(const Workspace &workspace, const ReviewBatchFixture &batch) {
        for (const auto &source : batch.originals) {
            const auto path = workspace.project.directory / source.Identity().key.source.Value();
            std::ifstream disk(path, std::ios::binary);
            REQUIRE(disk.good());
            CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == batch.before));
        }
    }
}  // namespace

TEST_CASE("Unified review preserves the matched mixed-ending source lines", "[editor][proposal][patch]") {
    std::string_view original, patch, removed, replacement, expected;
    SECTION("CRLF transport replaces an LF line after an initial CRLF line") {
        original = "first\r\nsecond\nthird\r\n";
        patch = "--- a/src/edit.cpp\r\n+++ b/src/edit.cpp\r\n@@ -2 +2 @@\r\n-second\r\n+changed\r\n";
        removed = "second\n";
        replacement = "changed\n";
        expected = "first\r\nchanged\nthird\r\n";
    }
    SECTION("CRLF transport replaces a CRLF line after an initial LF line") {
        original = "first\nsecond\r\nthird\n";
        patch = "--- a/src/edit.cpp\r\n+++ b/src/edit.cpp\r\n@@ -2 +2 @@\r\n-second\r\n+changed\r\n";
        removed = "second\r\n";
        replacement = "changed\r\n";
        expected = "first\nchanged\r\nthird\n";
    }
    SECTION("LF framing retains an explicitly proposed CRLF line") {
        original = "first\r\nsecond\nthird\r\n";
        patch = "--- a/src/edit.cpp\n+++ b/src/edit.cpp\n@@ -2 +2 @@\n-second\n+changed\r\n";
        removed = "second\n";
        replacement = "changed\r\n";
        expected = "first\r\nchanged\r\nthird\r\n";
    }
    SECTION("CRLF transport pairs a mixed run and preserves fallback for an extra insertion") {
        original = "first\r\nlow\nhigh\r\nlast\n";
        patch = "--- a/src/edit.cpp\r\n+++ b/src/edit.cpp\r\n@@ -2,2 +2,3 @@\r\n-low\r\n-high\r\n+lower\r\n+higher\r\n+extra\r\n";
        removed = "low\nhigh\r\n";
        replacement = "lower\nhigher\r\nextra\r\n";
        expected = "first\r\nlower\nhigher\r\nextra\r\nlast\n";
    }
    SECTION("CRLF transport pairs mixed replacements even when additions precede removals") {
        original = "first\r\nlow\nhigh\r\nlast\n";
        patch = "--- a/src/edit.cpp\r\n+++ b/src/edit.cpp\r\n@@ -2,2 +2,3 @@\r\n+lower\r\n-low\r\n+higher\r\n-high\r\n+extra\r\n";
        removed = "low\nhigh\r\n";
        replacement = "lower\nhigher\r\nextra\r\n";
        expected = "first\r\nlower\nhigher\r\nextra\r\nlast\n";
    }
    SECTION("CRLF transport preserves an explicit missing final newline in an inverted run") {
        original = "first\r\nsecond\n";
        patch = "--- a/src/edit.cpp\r\n+++ b/src/edit.cpp\r\n@@ -2 +2 @@\r\n+changed\r\n\\ No newline at end of file\r\n-second\r\n";
        removed = "second\n";
        replacement = "changed";
        expected = "first\r\nchanged";
    }
    Workspace workspace;
    const auto source = workspace.Open("src/edit.cpp", original);
    REQUIRE(source.Metadata().newlines == SourceNewlines::Mixed);
    const std::array sources{source};
    const auto decoded = DecodeUnifiedPatch(patch, workspace.policy, {"proposal", 1, {"provider", "model", "request"}}, sources);
    REQUIRE(decoded.HasValue());
    REQUIRE(decoded.Value().Files().size() == 1);
    const auto *edit = std::get_if<EditFile>(&decoded.Value().Files().front());
    REQUIRE(edit);
    REQUIRE(edit->hunks.size() == 1);
    CHECK(edit->hunks.front().before == removed);
    CHECK(edit->hunks.front().after == replacement);

    const std::array observations{SourcePathObservation{source.Identity().key.source, source}};
    const auto plan = PlanWorkspaceEdits(decoded.Value(), workspace.policy, observations);
    REQUIRE(plan.HasValue());
    REQUIRE(plan.Value().entries.size() == 1);
    const auto *preview = std::get_if<FilePreview>(&plan.Value().entries.front());
    REQUIRE(preview);
    REQUIRE(preview->after);
    CHECK(*preview->after == expected);
    CHECK(preview->before.SharesStateWith(source));
    CHECK(workspace.documents.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
    std::ifstream disk(workspace.project.directory / "src/edit.cpp", std::ios::binary);
    REQUIRE(disk.good());
    CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == original));
}

TEST_CASE("Review decisions target exact hunks and undo an entire decision batch", "[editor][proposal][review]") {
    Workspace workspace;
    const auto source = workspace.Open("src/edit.cpp", "one two\n");
    const auto path = source.Identity().key.source;
    const auto proposal = workspace.Build({EditFile{FileBase::Capture(source).Value(), {{0, "one", "first"}, {4, "two", "second"}}}});
    const std::array observations{SourcePathObservation{path, source}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
    ReviewDecisions decisions{proposal};
    CHECK(decisions.State().Value() == ReviewState::Pending);
    REQUIRE(decisions.Decide(plan, {0, 1}, ReviewChoice::Accept).HasValue());
    CHECK(decisions.State({0, 1}).Value() == ReviewState::Accepted);
    CHECK(decisions.State({0, 0}).Value() == ReviewState::Pending);
    CHECK(decisions.State({0}).Value() == ReviewState::Mixed);
    REQUIRE(decisions.Decide(plan, {0}, ReviewChoice::Reject).HasValue());
    CHECK(decisions.State().Value() == ReviewState::Rejected);
    REQUIRE(decisions.Undo(plan).Value());
    CHECK(decisions.State({0, 1}).Value() == ReviewState::Accepted);
    CHECK(decisions.State({0, 0}).Value() == ReviewState::Pending);
    REQUIRE(decisions.Undo(plan).Value());
    CHECK(decisions.State().Value() == ReviewState::Pending);
    CHECK_FALSE(decisions.Undo(plan).Value());
    CHECK(workspace.documents.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
    CHECK(source.DiskBase() == "one two\n");
    std::ifstream disk(workspace.project.directory / "src/edit.cpp", std::ios::binary);
    CHECK((std::string{std::istreambuf_iterator<char>{disk}, {}} == "one two\n"));
}

TEST_CASE("Partial review preserves the output bound when a deletion offsets growth", "[editor][proposal][review]") {
    Workspace workspace;
    const Limits limits{.maximumTextBytes = 8};
    const auto source = workspace.Open("src/edit.cpp", "xxxxxxxx");
    const auto base = FileBase::Capture(source).Value();
    const auto proposal = workspace.Build({EditFile{base, {{0, "x", "yy"}, {3, "x", ""}}}});
    const std::array observations{SourcePathObservation{base.path, source}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations, limits).Value();
    ReviewDecisions decisions{proposal};

    SECTION("a narrower plan rechecks both undo history and prepared text") {
        const auto wider = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
        REQUIRE(decisions.Decide(wider, {0, 0}, ReviewChoice::Accept).HasValue());
        REQUIRE(decisions.PrepareAccepted(workspace.policy, wider).HasValue());
        REQUIRE(decisions.PrepareAccepted(workspace.policy, plan).HasError());
        REQUIRE(decisions.Decide(wider, {0}, ReviewChoice::Accept).HasValue());
        REQUIRE(decisions.Undo(plan).HasError());
        CHECK(decisions.State().Value() == ReviewState::Accepted);
        CHECK(decisions.Undo(wider).Value());
    }
    SECTION("the active plan bounds each partial decision") {
        const auto isolated = decisions.Decide(plan, {0, 0}, ReviewChoice::Accept);
        REQUIRE(isolated.HasError());
        CHECK(isolated.ErrorValue().code.Value() == Errors::Bounds.code.Value());
        CHECK(decisions.State().Value() == ReviewState::Pending);
        CHECK_FALSE(decisions.Undo(plan).Value());

        REQUIRE(decisions.Decide(plan, {0}, ReviewChoice::Accept).HasValue());
        const auto unbalanced = decisions.Decide(plan, {0, 1}, ReviewChoice::Reject);
        REQUIRE(unbalanced.HasError());
        CHECK(unbalanced.ErrorValue().code.Value() == Errors::Bounds.code.Value());
        CHECK(decisions.State().Value() == ReviewState::Accepted);

        // Older builds could persist a correctly checksummed selection with the deletion rejected.
        auto legacy = decisions.Encode();
        const auto row = legacy.find("++\n");
        REQUIRE(row != std::string::npos);
        legacy[row + 1] = '-';
        legacy.resize(row + 3);
        legacy += FormatSha256(ComputeSha256(std::as_bytes(std::span{legacy})));
        const auto restored = ReviewDecisions::Decode(proposal, plan, legacy);
        REQUIRE(restored.HasError());
        CHECK(restored.ErrorValue().code.Value() == Errors::Bounds.code.Value());
        REQUIRE(decisions.Undo(plan).Value());
        CHECK(decisions.State().Value() == ReviewState::Pending);
        CHECK(source.IsCurrent());
    }
}

TEST_CASE("Partial review counts structural changes against the combined output bound", "[editor][proposal][review]") {
    Workspace workspace;
    const auto source = workspace.Open("src/edit.cpp", "xxxx");
    const auto base = FileBase::Capture(source).Value();
    const auto created = Path("src/new.cpp");
    const auto proposal = workspace.Build({EditFile{base, {{0, "x", "yy"}, {3, "x", ""}}}, CreateFile{created, "text"}});
    const std::array observations{SourcePathObservation{base.path, source}, SourcePathObservation{created, SourcePathState::Absent}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations, {.maximumTotalTextBytes = 8}).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {1}, ReviewChoice::Accept).HasValue());
    const auto overflow = decisions.Decide(plan, {0, 0}, ReviewChoice::Accept);
    REQUIRE(overflow.HasError());
    CHECK(overflow.ErrorValue().code.Value() == Errors::Bounds.code.Value());
    REQUIRE(decisions.Decide(plan, {0}, ReviewChoice::Accept).HasValue());
    CHECK(decisions.PrepareTransaction(workspace.policy, plan).HasValue());
}

TEST_CASE("A substituted source preview cannot authorize a different replacement", "[editor][proposal][review]") {
    Workspace workspace;
    const auto source = workspace.Open("src/edit.cpp", "one two\n");
    const auto proposal = workspace.Build({EditFile{FileBase::Capture(source).Value(), {{4, "two", "second"}}}});
    const std::array observations{SourcePathObservation{source.Identity().key.source, source}};
    const auto canonical = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
    auto replaced = canonical;
    std::get<FilePreview>(replaced.entries.front()).after = "one masked\n";

    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(replaced, {0, 0}, ReviewChoice::Accept).HasError());
    CHECK(decisions.State().Value() == ReviewState::Pending);
    REQUIRE(decisions.Decide(canonical, {0, 0}, ReviewChoice::Accept).HasValue());
    CHECK(decisions.PrepareAccepted(workspace.policy, replaced).HasError());
    CHECK(ReviewDecisions::Decode(proposal, replaced, decisions.Encode()).HasError());
    CHECK(workspace.documents.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
}

TEST_CASE("Bulk acceptance fails atomically when any selected operation conflicts", "[editor][proposal][review]") {
    Workspace workspace;
    const auto a = workspace.Open("src/a.cpp", "one");
    const auto b = workspace.Open("src/b.cpp", "two", 2);
    const auto proposal =
        workspace.Build({EditFile{FileBase::Capture(a).Value(), {{0, "one", "first"}}}, DeleteFile{FileBase::Capture(b).Value()}});
    const std::array observations{SourcePathObservation{a.Identity().key.source, a}, SourcePathObservation{b.Identity().key.source, b}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
    ReviewDecisions decisions{proposal};
    CHECK(decisions.Decide(plan, {1, 0}, ReviewChoice::Reject).HasError());
    CHECK(decisions.State({1, 0}).HasError());
    REQUIRE(workspace.documents.Edit(b.Identity().instance, {b.Revision(), 0, 3, "changed"}).HasValue());
    const auto blocked = decisions.Decide(plan, {}, ReviewChoice::Accept);
    REQUIRE(blocked.HasError());
    CHECK(blocked.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
    CHECK(decisions.State().Value() == ReviewState::Pending);
    REQUIRE(decisions.Decide(plan, {0}, ReviewChoice::Accept).HasValue());
    CHECK(decisions.State({0}).Value() == ReviewState::Accepted);
    REQUIRE(decisions.Decide(plan, {}, ReviewChoice::Reject).HasValue());
    CHECK(decisions.State().Value() == ReviewState::Rejected);
    CHECK(workspace.documents.Snapshot(a.Identity().instance).Value().SharesStateWith(a));
    CHECK(std::filesystem::exists(workspace.project.directory / "src/b.cpp"));
}

TEST_CASE("Review recovery rejects corruption and stale accepted units", "[editor][proposal][review]") {
    Workspace workspace;
    const auto source = workspace.Open("src/edit.cpp", "original");
    const auto path = source.Identity().key.source;
    const auto proposal = workspace.Build({EditFile{FileBase::Capture(source).Value(), {{0, "original", "replacement"}}}});
    const std::array observations{SourcePathObservation{path, source}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {}, ReviewChoice::Accept).HasValue());
    const auto accepted = decisions.Encode();
    CHECK(accepted.find("replacement") == std::string::npos);
    CHECK(accepted.find("src/edit.cpp") == std::string::npos);
    auto decoded = ReviewDecisions::Decode(proposal, plan, accepted);
    REQUIRE(decoded.HasValue());
    auto restored = std::move(decoded).Value();
    CHECK(restored.State().Value() == ReviewState::Accepted);
    CHECK(restored.Encode() == accepted);
    CHECK_FALSE(restored.Undo(plan).Value());
    auto corrupt = accepted;
    corrupt.back() = corrupt.back() == '0' ? '1' : '0';
    CHECK(ReviewDecisions::Decode(proposal, plan, corrupt).HasError());
    CHECK(ReviewDecisions::Decode(proposal, plan, accepted + "extra").HasError());
    const auto different = workspace.Build({EditFile{FileBase::Capture(source).Value(), {{0, "original", "different"}}}});
    CHECK(ReviewDecisions::Decode(different, plan, accepted).HasError());
    REQUIRE(decisions.Decide(plan, {}, ReviewChoice::Reject).HasValue());
    REQUIRE(workspace.documents.Edit(source.Identity().instance, {source.Revision(), 0, 8, "new"}).HasValue());
    CHECK(ReviewDecisions::Decode(proposal, plan, accepted).HasError());
    CHECK(ReviewDecisions::Decode(proposal, plan, decisions.Encode()).HasValue());
    CHECK(decisions.Undo(plan).HasError());
    CHECK(decisions.State().Value() == ReviewState::Rejected);
}

TEST_CASE("Mixed review preparation keeps exact accepted text and structural evidence together", "[editor][proposal][apply]") {
    Workspace workspace;
    const auto removed = workspace.Open("src/delete.cpp", "delete", 1);
    const auto edited = workspace.Open("src/edit.cpp", "one two", 2);
    const auto renamed = workspace.Open("src/rename.cpp", "old name", 3);
    const auto creation = Path("src/create.cpp");
    const auto destination = Path("src/moved.cpp");
    const auto proposal = workspace.Build({
        RenameFile{FileBase::Capture(renamed).Value(), destination, {{0, "old", "new"}}},
        EditFile{FileBase::Capture(edited).Value(), {{0, "one", "first"}, {4, "two", "second"}}},
        CreateFile{creation, "new file"},
        DeleteFile{FileBase::Capture(removed).Value()},
    });
    const std::array observed{SourcePathObservation{creation, SourcePathState::Absent},
                              SourcePathObservation{destination, SourcePathState::Absent},
                              SourcePathObservation{removed.Identity().key.source, removed},
                              SourcePathObservation{edited.Identity().key.source, edited},
                              SourcePathObservation{renamed.Identity().key.source, renamed}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observed).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {}, ReviewChoice::Accept).HasValue());
    REQUIRE(decisions.Decide(plan, {2, 1}, ReviewChoice::Reject).HasValue());
    auto prepared = decisions.PrepareTransaction(workspace.policy, plan);
    REQUIRE(prepared.HasValue());
    auto candidate = std::move(prepared).Value();
    REQUIRE(candidate.TextEdits().size() == 1);
    CHECK(candidate.TextEdits().front().source.SharesStateWith(edited));
    CHECK(candidate.TextEdits().front().replacement == "first two");
    const auto files = candidate.FileOperations();
    REQUIRE(files.size() == 3);
    const auto &create = std::get<PreparedSourceCreate>(files[0]);
    const auto &deletion = std::get<PreparedSourceDelete>(files[1]);
    const auto &rename = std::get<PreparedSourceRename>(files[2]);
    CHECK(create.file.path == creation);
    CHECK(deletion.source.SharesStateWith(removed));
    CHECK(rename.source.SharesStateWith(renamed));
    CHECK(rename.destination == destination);
    CHECK(rename.text == "new name");
    CHECK(create.audit == deletion.audit);
    CHECK(create.audit == rename.audit);
    REQUIRE(create.audit);
    CHECK(create.audit->revisions.size() == 4);
    CHECK_FALSE(std::move(candidate).TakeSingleFileOperation());

    NativeDurableFileSystem native;
    SECTION("Every operation has valid inputs, but neither text-only entry point can publish a partial group") {
        REQUIRE(candidate.ObserveDisk(workspace.project.directory, native).HasValue());
        CHECK(candidate.Commit(workspace.documents).HasError());
        CHECK(candidate.CommitObserved(workspace.documents, native).HasError());
        CHECK(workspace.documents.Snapshot(edited.Identity().instance).Value().SharesStateWith(edited));
        CHECK(std::filesystem::exists(workspace.project.directory / "src/delete.cpp"));
        CHECK_FALSE(std::filesystem::exists(workspace.project.directory / "src/create.cpp"));
    }
    SECTION("A late rename destination collision invalidates the full candidate") {
        workspace.project.Put("external", "src/moved.cpp");
        const auto result = candidate.ObserveDisk(workspace.project.directory, native);
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == Errors::StaleBase.code.Value());
        CHECK(workspace.documents.Snapshot(edited.Identity().instance).Value().SharesStateWith(edited));
        CHECK(std::filesystem::exists(workspace.project.directory / "src/rename.cpp"));
    }
}

TEST_CASE("Applying accepted proposal hunks stages one unsaved buffer transaction", "[editor][proposal][apply]") {
    Workspace workspace;
    const auto a = workspace.Open("src/a.cpp", "one two end");
    const auto b = workspace.Open("src/b.cpp", "three", 2);
    const auto proposal = workspace.Build({
        EditFile{FileBase::Capture(a).Value(), {{0, "one", "first"}, {4, "two", "second"}, {8, "end", "last"}}},
        EditFile{FileBase::Capture(b).Value(), {{0, "three", "third"}}},
    });
    const std::array observations{SourcePathObservation{a.Identity().key.source, a}, SourcePathObservation{b.Identity().key.source, b}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {0, 0}, ReviewChoice::Accept).HasValue());
    REQUIRE(decisions.Decide(plan, {0, 1}, ReviewChoice::Reject).HasValue());
    REQUIRE(decisions.Decide(plan, {1}, ReviewChoice::Accept).HasValue());
    const auto revisedPolicy = ProjectPolicy::Capture("workspace", 2, {{Path("src"), true}}).Value();
    const auto denied = decisions.ApplyAccepted(workspace.documents, revisedPolicy, plan);
    REQUIRE(denied.HasError());
    CHECK(denied.ErrorValue().code.Value() == Errors::PolicyDenied.code.Value());
    CHECK(a.IsCurrent());
    CHECK(b.IsCurrent());

    const auto applied = decisions.ApplyAccepted(workspace.documents, workspace.policy, plan);
    REQUIRE(applied.HasValue());
    REQUIRE(applied.Value().Items().size() == 2);
    CHECK(applied.Value().Items()[0].snapshot.Text() == "first two end");
    CHECK(applied.Value().Items()[1].snapshot.Text() == "third");
    CHECK(applied.Value().Items()[0].snapshot.Dirty());
    CHECK(applied.Value().Items()[1].snapshot.Dirty());
    CHECK(decisions.ApplyAccepted(workspace.documents, workspace.policy, plan).HasError());
    const auto undone = workspace.documents.UndoBatch(applied.Value());
    REQUIRE(undone.HasValue());
    CHECK(undone.Value()[0].Text() == a.Text());
    CHECK(undone.Value()[1].Text() == b.Text());
}

TEST_CASE("Workspace review rejects a split CRLF before admitting a multi-file apply", "[editor][proposal][review]") {
    Workspace workspace;
    const auto first = workspace.Open("src/a.cpp", "one\n");
    const auto second = workspace.Open("src/b.cpp", "two\r\n", 2);
    const auto firstBase = FileBase::Capture(first).Value();
    const auto secondBase = FileBase::Capture(second).Value();
    const std::array observations{SourcePathObservation{firstBase.path, first}, SourcePathObservation{secondBase.path, second}};
    const auto build = [&](TextHunk ending) {
        return workspace.Build({EditFile{firstBase, {{0, "one", "new"}}}, EditFile{secondBase, {std::move(ending)}}});
    };
    const auto invalid = build({3, "\r", ""});
    const auto rejected = PlanWorkspaceEdits(invalid, workspace.policy, observations);
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == Errors::Invalid.code.Value());
    CHECK(first.IsCurrent());
    CHECK(second.IsCurrent());

    const auto valid = build({3, "\r\n", "\n"});
    const auto plan = PlanWorkspaceEdits(valid, workspace.policy, observations);
    REQUIRE(plan.HasValue());
    ReviewDecisions decisions{valid};
    REQUIRE(decisions.Decide(plan.Value(), {}, ReviewChoice::Accept).HasValue());
    const auto applied = decisions.ApplyAccepted(workspace.documents, workspace.policy, plan.Value());
    REQUIRE(applied.HasValue());
    const auto edits = applied.Value().Items();
    REQUIRE(edits.size() == 2);
    CHECK(edits[0].snapshot.Text() == "new\n");
    CHECK(edits[1].snapshot.Text() == "two\n");
    CHECK(edits[1].snapshot.DiskBase() == second.DiskBase());
    const auto undone = workspace.documents.UndoBatch(applied.Value());
    REQUIRE(undone.HasValue());
    CHECK(undone.Value()[0].Text() == first.Text());
    CHECK(undone.Value()[1].Text() == second.Text());
}

TEST_CASE("Accepted edits exclude nested buffer mutations until the entire batch settles", "[editor][proposal][apply]") {
    struct Files final : TestSupport::NativePublicationFiles {
        std::function<void(const std::filesystem::path &)> onInspect;

        Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
            if (onInspect)
                onInspect(path);
            return native.InspectEntry(path);
        }
    } files;

    Workspace workspace;
    const auto batch = OpenReviewBatch(workspace, {.maximumFiles = 2, .maximumHunksPerFile = 1});
    const auto proposal = workspace.Build(batch.edits);
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, batch.observations).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {}, ReviewChoice::Accept).HasValue());
    auto candidate = decisions.PrepareAccepted(workspace.policy, plan).Value();
    REQUIRE(candidate.ObserveDisk(workspace.project.directory, files).HasValue());

    CancellationSource cancellation;
    bool cancel{};
    SECTION("only the two reviewed edits publish") {}
    SECTION("cancellation during the final callback leaves both buffers untouched") {
        cancel = true;
    }
    const auto &first = batch.originals.front();
    bool inspected{};
    files.onInspect = [&](const std::filesystem::path &path) {
        if (path.filename() != std::filesystem::path{batch.originals.back().Identity().key.source.Value()}.filename())
            return;
        inspected = true;
        const auto nested = workspace.documents.Edit(first.Identity().instance, {first.Revision(), 0, 3, "manual"});
        REQUIRE(nested.HasError());
        CHECK(nested.ErrorValue().code.Value() == SourceDocumentErrors::Busy.code.Value());
        if (cancel)
            cancellation.RequestCancellation();
    };
    const auto applied = candidate.CommitObserved(workspace.documents, files, cancellation.Token());
    REQUIRE(inspected);
    if (cancel) {
        REQUIRE(applied.HasError());
        CHECK(applied.ErrorValue().code.Value() == SourceDocumentErrors::Cancelled.code.Value());
    } else {
        REQUIRE(applied.HasValue());
        CHECK(applied.Value().batch.Items().size() == batch.originals.size());
    }
    for (const auto &original : batch.originals) {
        const auto current = workspace.documents.Snapshot(original.Identity().instance).Value();
        CHECK(current.Revision() == original.Revision() + (cancel ? 0U : 1U));
        CHECK(current.Text() == (cancel ? batch.before : batch.after));
        CHECK(current.Dirty() == !cancel);
    }
    CheckReviewDisk(workspace, batch);
}

TEST_CASE("Reviewed source batches stay atomic at the file and hunk limits", "[editor][proposal][scale]") {
    Workspace workspace;
    auto batch = OpenReviewBatch(workspace, Limits{});
    const auto proposal = workspace.Build(std::move(batch.edits));
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, batch.observations).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {}, ReviewChoice::Accept).HasValue());
    auto prepared = decisions.PrepareAccepted(workspace.policy, plan);
    REQUIRE(prepared.HasValue());
    auto candidate = std::move(prepared).Value();
    NativeDurableFileSystem files;
    REQUIRE(candidate.ObserveDisk(workspace.project.directory, files).HasValue());

    SECTION("The entire accepted batch publishes once and undo restores every buffer") {
        const auto result = candidate.CommitObserved(workspace.documents, files);
        REQUIRE(result.HasValue());
        const auto &applied = result.Value().batch;
        REQUIRE(applied.Items().size() == batch.originals.size());
        for (const auto &item : applied.Items()) {
            CHECK(item.snapshot.Text() == batch.after);
            CHECK(item.snapshot.Dirty());
        }
        const auto undone = workspace.documents.UndoBatch(applied);
        REQUIRE(undone.HasValue());
        REQUIRE(undone.Value().size() == batch.originals.size());
        for (const auto &restored : undone.Value()) {
            CHECK(restored.Text() == batch.before);
            CHECK_FALSE(restored.Dirty());
        }
    }

    SECTION("A user edit to the final file after preparation prevents all publication") {
        const auto &last = batch.originals.back();
        const auto live = workspace.documents.Edit(last.Identity().instance, {last.Revision(), 0, 3, "user"});
        REQUIRE(live.HasValue());
        const auto rejected = candidate.CommitObserved(workspace.documents, files);
        REQUIRE(rejected.HasError());
        CHECK(workspace.documents.Snapshot(last.Identity().instance).Value().SharesStateWith(live.Value()));
        for (const auto &source : std::span{batch.originals}.first(batch.originals.size() - 1))
            CHECK(workspace.documents.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
    }

    SECTION("Cancellation after observing all files preserves every original buffer") {
        CancellationSource cancellation;
        cancellation.RequestCancellation();
        const auto rejected = candidate.CommitObserved(workspace.documents, files, cancellation.Token());
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == SourceDocumentErrors::Cancelled.code.Value());
        for (const auto &source : batch.originals)
            CHECK(workspace.documents.Snapshot(source.Identity().instance).Value().SharesStateWith(source));
    }

    CheckReviewDisk(workspace, batch);
}

TEST_CASE("Applied source review audit round-trips without recovery source or authority", "[editor][proposal][audit]") {
    Workspace workspace;
    const auto source = workspace.Open("src/private.cpp", "one two");
    const auto proposal = workspace.Build({EditFile{FileBase::Capture(source).Value(), {{0, "one", "first"}, {4, "two", "second"}}}});
    const std::array observations{SourcePathObservation{source.Identity().key.source, source}};
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations).Value();
    ReviewDecisions decisions{proposal};
    REQUIRE(decisions.Decide(plan, {0, 0}, ReviewChoice::Accept).HasValue());
    REQUIRE(decisions.Decide(plan, {0, 1}, ReviewChoice::Reject).HasValue());
    auto prepared = decisions.PrepareAccepted(workspace.policy, plan);
    REQUIRE(prepared.HasValue());
    auto candidate = std::move(prepared).Value();
    NativeDurableFileSystem files;
    REQUIRE(candidate.ObserveDisk(workspace.project.directory, files).HasValue());
    const auto applied = candidate.CommitObserved(workspace.documents, files);
    REQUIRE(applied.HasValue());

    const auto encoded = EncodeSourceReviewAudit(*applied.Value().audit);
    REQUIRE(encoded.HasValue());
    for (const auto *privateValue : {"src/private.cpp", "one two", "first", "second", "provider"})
        CHECK(encoded.Value().find(privateValue) == std::string::npos);
    auto restored = DecodeSourceReviewAudit(encoded.Value());
    REQUIRE(restored.HasValue());
    CHECK(restored.Value().proposal.digest == proposal.Digest());
    CHECK(restored.Value().proposal.policy == proposal.PolicyDigest());
    CHECK(restored.Value().decisionDigest == applied.Value().audit->decisionDigest);
    CHECK(restored.Value().choices == applied.Value().audit->choices);
    REQUIRE(restored.Value().revisions.size() == 1);
    CHECK(restored.Value().revisions[0].file == 0);
    CHECK(restored.Value().revisions[0].before == source.Revision());
    CHECK(restored.Value().revisions[0].after == applied.Value().batch.Items()[0].snapshot.Revision());
    CHECK(EncodeSourceReviewAudit(restored.Value()).Value() == encoded.Value());
    CHECK(DecodeAudit(encoded.Value()).HasError());

    auto legacy = nlohmann::json::parse(encoded.Value());
    auto &legacyPayload = legacy.at("payload");
    legacyPayload.erase("sequence");
    legacyPayload.erase("disposition");
    const auto canonicalLegacy = legacyPayload.dump();
    legacy["version"] = 1;
    legacy["commitment"] = FormatSha256(ComputeSha256(std::as_bytes(std::span{canonicalLegacy})));
    const auto decodedLegacy = DecodeSourceReviewAudit(legacy.dump());
    REQUIRE(decodedLegacy.HasValue());
    CHECK(decodedLegacy.Value().disposition == SourceReviewDisposition::Historical);

    auto corrupt = encoded.Value();
    const auto digest = FormatSha256(restored.Value().decisionDigest);
    const auto committedValue = corrupt.find(digest);
    REQUIRE(committedValue != std::string::npos);
    auto &lastDigit = corrupt[committedValue + digest.size() - 1];
    lastDigit = lastDigit == '0' ? '1' : '0';
    CHECK(DecodeSourceReviewAudit(corrupt).HasError());
    CHECK(DecodeSourceReviewAudit(std::string(MaximumSourceReviewAuditBytes + 1, ' ')).HasError());
    auto mismatched = std::move(restored).Value();
    mismatched.revisions[0].file = 1;
    CHECK(EncodeSourceReviewAudit(mismatched).HasError());
    CHECK(workspace.documents.Snapshot(source.Identity().instance).Value().Text() == "first two");
}

TEST_CASE("Workspace plans preserve exact text and use canonical operation order", "[editor][proposal][plan]") {
    Workspace workspace;
    const std::string_view original = "\xef\xbb\xbf"
                                      "hello\r\nworld\r\n";
    const auto edit = workspace.Open("src/edit.cpp", original);
    const auto old = workspace.Open("src/old.cpp", "old\n", 2);
    const auto removed = workspace.Open("src/removed.cpp", "delete\n", 3);
    const auto createdPath = Path("src/created.cpp");
    const auto renamedPath = Path("src/renamed.cpp");
    const auto proposal = workspace.Build({
        DeleteFile{FileBase::Capture(removed).Value()},
        RenameFile{FileBase::Capture(old).Value(), renamedPath, {{0, "old", "renamed"}}},
        EditFile{FileBase::Capture(edit).Value(), {{10, "world", "wide world"}, {3, "hello", "hi"}}},
        CreateFile{createdPath, ""},
    });
    std::array observations{
        SourcePathObservation{renamedPath, SourcePathState::Absent}, SourcePathObservation{Path("src/edit.cpp"), edit},
        SourcePathObservation{createdPath, SourcePathState::Absent}, SourcePathObservation{Path("src/old.cpp"), old},
        SourcePathObservation{Path("src/removed.cpp"), removed},
    };
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations);
    REQUIRE(plan.HasValue());
    CHECK(plan.Value().proposal == proposal.Digest());
    const auto &entries = plan.Value().entries;
    REQUIRE(entries.size() == 4);
    CHECK(std::get<FilePreview>(entries[0]).before.Revision() == 0);
    CHECK(std::get<FilePreview>(entries[0]).after == "");
    CHECK(std::get<FilePreview>(entries[1]).before.SharesStateWith(edit));
    CHECK(std::get<FilePreview>(entries[1]).after == "\xef\xbb\xbf"
                                                     "hi\r\nwide world\r\n");
    CHECK(std::get<FilePreview>(entries[2]).after == "renamed\n");
    CHECK_FALSE(std::get<FilePreview>(entries[3]).after.has_value());
    std::ranges::reverse(observations);
    const auto reorder = PlanWorkspaceEdits(proposal, workspace.policy, observations);
    REQUIRE(reorder.HasValue());
    for (std::size_t index = 0; index != entries.size(); ++index)
        CHECK(std::get<FilePreview>(entries[index]).after == std::get<FilePreview>(reorder.Value().entries[index]).after);
    CHECK(workspace.documents.Snapshot(edit.Identity().instance).Value().SharesStateWith(edit));
    CHECK(edit.Text() == original);
    CHECK(edit.DiskBase() == original);
    CHECK_FALSE(std::filesystem::exists(workspace.project.directory / createdPath.Value()));
    CHECK_FALSE(std::filesystem::exists(workspace.project.directory / renamedPath.Value()));
    CHECK(std::filesystem::exists(workspace.project.directory / "src/removed.cpp"));
}

TEST_CASE("Structural review protects dirty deletions and reports portable rename aliases", "[editor][proposal][plan]") {
    Workspace workspace;
    const auto original = workspace.Open("src/code.cpp", "base");
    const auto path = original.Identity().key.source;

    SECTION("A current proposal still cannot accept deletion of authored unsaved text") {
        const auto edited = workspace.documents.Edit(original.Identity().instance, {original.Revision(), 0, 4, "authored"});
        REQUIRE(edited.HasValue());
        const auto source = edited.Value();
        const auto proposal = workspace.Build({DeleteFile{FileBase::Capture(source).Value()}});
        const std::array observations{SourcePathObservation{path, source}};
        const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations);
        REQUIRE(plan.HasValue());
        REQUIRE(std::holds_alternative<PlanConflict>(plan.Value().entries.front()));
        CHECK(std::get<PlanConflict>(plan.Value().entries.front()).reason == PlanConflictReason::DirtyDelete);
        const WorkspaceEditPlan replacedPreview{proposal.Digest(), {FilePreview{source, {}}}};
        ReviewDecisions decisions{proposal};
        CHECK(decisions.Decide(replacedPreview, {0}, ReviewChoice::Accept).HasError());
        CHECK(source.IsCurrent());
        CHECK(source.Text() == "authored");
        CHECK(source.DiskBase() == "base");
    }

    SECTION("Case-only spellings remain visible as rejected rename prerequisites") {
        const auto destination = Path("src/Code.cpp");
        const auto base = FileBase::Capture(original).Value();
        const auto proposal = workspace.Build({RenameFile{base, destination, {}}});
        const std::array observations{SourcePathObservation{path, original}};
        const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations);
        REQUIRE(plan.HasValue());
        REQUIRE(std::holds_alternative<PlanConflict>(plan.Value().entries.front()));
        const auto &conflict = std::get<PlanConflict>(plan.Value().entries.front());
        CHECK(conflict.reason == PlanConflictReason::CaseOnlyRename);
        CHECK(conflict.path == destination);
        const WorkspaceEditPlan replacedPreview{proposal.Digest(), {FilePreview{original, std::string{original.Text()}}}};
        ReviewDecisions decisions{proposal};
        CHECK(decisions.Decide(replacedPreview, {0}, ReviewChoice::Accept).HasError());
        CHECK(ChangeSet::Capture(workspace.policy, {"proposal",
                                                    1,
                                                    {"provider", "model", "request"},
                                                    {RenameFile{base, destination, {}}, CreateFile{destination, {}}}})
                  .HasError());
        CHECK(original.IsCurrent());
    }
}

TEST_CASE("Workspace plans distinguish stale, missing, relocated and external sources", "[editor][proposal][plan]") {
    Workspace workspace;
    const auto before = workspace.Open("src/edit.cpp", "old\n");
    const auto instance = before.Identity().instance;
    const auto proposal = workspace.Build({EditFile{FileBase::Capture(before).Value(), {{0, "old", "new"}}}});
    std::vector observations{SourcePathObservation{Path("src/edit.cpp"), before}};
    auto expected = PlanConflictReason::SourceStale;
    SECTION("local edits supersede a retained lease") {
        REQUIRE(workspace.documents.Edit(instance, {before.Revision(), 0, 3, "authored"}).HasValue());
    }
    SECTION("a valid newer publication still fails the original base fence") {
        observations[0].evidence = workspace.documents.Edit(instance, {before.Revision(), 0, 3, "authored"}).Value();
    }
    SECTION("external changes are explicit conflicts") {
        workspace.project.Put("external\n", "src/edit.cpp");
        observations[0].evidence = workspace.documents.InspectDisk(instance).Value();
        expected = PlanConflictReason::SourceChangedOnDisk;
    }
    SECTION("observed removals preserve resident text") {
        REQUIRE(std::filesystem::remove(workspace.project.directory / "src/edit.cpp"));
        REQUIRE(workspace.documents.InspectDisk(instance).HasError());
        observations[0].evidence = workspace.documents.Snapshot(instance).Value();
        expected = PlanConflictReason::SourceMissing;
    }
    SECTION("unreadable files do not appear as clean previews") {
        workspace.project.Put(std::string_view{"new\0", 4}, "src/edit.cpp");
        REQUIRE(workspace.documents.InspectDisk(instance).HasError());
        observations[0].evidence = workspace.documents.Snapshot(instance).Value();
        expected = PlanConflictReason::SourceUnavailable;
    }
    SECTION("an exact host relocation observation prevents rebasing onto another path") {
        observations[0].evidence = SourcePathState::Moved;
        expected = PlanConflictReason::SourceMoved;
    }
    SECTION("a missing observation cannot silently open a document") {
        observations.clear();
        expected = PlanConflictReason::Unobserved;
    }
    const auto current = workspace.documents.Snapshot(instance).Value();
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations);
    REQUIRE(plan.HasValue());
    const auto &conflict = std::get<PlanConflict>(plan.Value().entries.front());
    CHECK(conflict.reason == expected);
    CHECK(conflict.path == Path("src/edit.cpp"));
    CHECK(workspace.documents.Snapshot(instance).Value().SharesStateWith(current));
}

TEST_CASE("Workspace plans reject ambiguous evidence and conflicting destinations", "[editor][proposal][plan]") {
    Workspace workspace;
    const auto before = workspace.Open("src/old.cpp", "old");
    const auto old = Path("src/old.cpp");
    const auto destination = Path("src/new.cpp");
    const auto rename = workspace.Build({RenameFile{FileBase::Capture(before).Value(), destination, {}}});
    std::array observations{SourcePathObservation{old, before}, SourcePathObservation{destination, SourcePathState::Absent}};
    SECTION("an observed portable alias occupies a destination") {
        observations[1] = {Path("src/New.cpp"), SourcePathState::Occupied};
        const auto plan = PlanWorkspaceEdits(rename, workspace.policy, observations);
        REQUIRE(plan.HasValue());
        CHECK(std::get<PlanConflict>(plan.Value().entries.front()).reason == PlanConflictReason::DestinationAlias);
    }
    SECTION("an open document with an alternate spelling is also a portable alias") {
        const auto alias = workspace.Open("src/New.cpp", "open", 2);
        observations[1] = {alias.Identity().key.source, alias};
        const auto plan = PlanWorkspaceEdits(rename, workspace.policy, observations);
        REQUIRE(plan.HasValue());
        CHECK(std::get<PlanConflict>(plan.Value().entries.front()).reason == PlanConflictReason::DestinationAlias);
    }
    SECTION("canonical aliases cannot supply competing observations") {
        observations[1] = {Path("src/Old.cpp"), SourcePathState::Occupied};
        CHECK(PlanWorkspaceEdits(rename, workspace.policy, observations).ErrorValue().code.Value() == Errors::Invalid.code.Value());
    }
    SECTION("file operands cannot also be ancestors of other operands") {
        const auto nested = Path("src/new.cpp/nested.txt");
        const auto overlap = workspace.Build({CreateFile{destination, ""}, CreateFile{nested, ""}});
        const auto plan = PlanWorkspaceEdits(overlap, workspace.policy, {});
        REQUIRE(plan.HasValue());
        REQUIRE(plan.Value().entries.size() == 2);
        for (const auto &entry : plan.Value().entries)
            CHECK(std::get<PlanConflict>(entry).reason == PlanConflictReason::OverlappingPaths);
    }
    SECTION("a newer project policy invalidates the plan") {
        const auto policy = ProjectPolicy::Capture("workspace", 2, {{Path("src"), true}}).Value();
        CHECK(PlanWorkspaceEdits(rename, policy, observations).ErrorValue().code.Value() == Errors::PolicyDenied.code.Value());
    }
}

TEST_CASE("Structural review uses the final destination inspection after listing", "[editor][proposal][plan]") {
    struct ChangedDestination final : TestSupport::NativePublicationFiles {
        std::filesystem::path changed;
        std::optional<FileEntryInfo> replacement;
        CancellationSource stop;
        bool cancel{};

        Result<std::optional<FileEntryInfo>> InspectEntry(const std::filesystem::path &path) const override {
            if (path != changed)
                return native.InspectEntry(path);
            if (cancel)
                stop.RequestCancellation();
            return Result<std::optional<FileEntryInfo>>::Success(replacement);
        }
    } files;

    Workspace workspace;
    const auto &root = workspace.project.directory;
    const auto target = Path("src/new.cpp");
    files.changed = root / "src";
    auto expected = PlanConflictReason::DestinationRedirect;
    SECTION("a parent is replaced by a redirect") {
        files.replacement = FileEntryInfo{.kind = FileEntryKind::Redirect};
    }
    SECTION("a parent disappears") {
        expected = PlanConflictReason::DestinationParentMissing;
    }
    SECTION("a redirect appears at a previously absent leaf") {
        files.changed /= "new.cpp";
        files.replacement = FileEntryInfo{.kind = FileEntryKind::Redirect};
    }
    SECTION("cancellation during the final inspection cannot confirm absence") {
        files.changed /= "new.cpp";
        files.cancel = true;
        expected = PlanConflictReason::DestinationUnavailable;
    }
    const auto observed = ObserveSourceDestination(target, root, files, files.stop.Token());
    const std::array observations{SourcePathObservation{target, observed}};
    const auto proposal = workspace.Build({CreateFile{target, "generated"}});
    const auto plan = PlanWorkspaceEdits(proposal, workspace.policy, observations);
    REQUIRE(plan.HasValue());
    const auto &entry = plan.Value().entries.front();
    REQUIRE(std::holds_alternative<PlanConflict>(entry));
    CHECK(std::get<PlanConflict>(entry).reason == expected);
    ReviewDecisions decisions{proposal};
    CHECK(decisions.Decide(plan.Value(), {}, ReviewChoice::Accept).HasError());
    CHECK_FALSE(std::filesystem::exists(root / "src/new.cpp"));
}

TEST_CASE("Workspace plans protect a removed directory needed by an open draft outside the proposal", "[editor][proposal][plan]") {
    Workspace workspace;
    const auto &root = workspace.project.directory;
    const auto directory = root / "src/generated.cpp";
    REQUIRE(std::filesystem::create_directory(directory));
    const auto identity = workspace.project.Identity("src/generated.cpp/user.cpp", 2);
    const auto draft = workspace.documents.StageNew(identity, directory / "user.cpp", "unsaved");
    REQUIRE(draft.HasValue());
    REQUIRE(std::filesystem::remove(directory));

    const auto destination = Path("src/generated.cpp");
    const auto sibling = Path("src/generated.cpp.bak");
    const NativeDurableFileSystem files;
    const auto absent = ObserveSourceDestination(destination, root, files);
    REQUIRE(absent == SourcePathState::Absent);
    const std::array observations{SourcePathObservation{identity.key.source, draft.Value()}, SourcePathObservation{destination, absent},
                                  SourcePathObservation{sibling, ObserveSourceDestination(sibling, root, files)}};
    const auto proposal = workspace.Build({CreateFile{destination, "replacement"}, CreateFile{sibling, "sibling"}});
    for (const auto planner : {PlanWorkspaceEdits, PlanRecoveredWorkspaceEdits}) {
        const auto plan = planner(proposal, workspace.policy, observations, {});
        REQUIRE(plan.HasValue());
        const auto &conflict = std::get<PlanConflict>(plan.Value().entries.at(0));
        CHECK(conflict.reason == PlanConflictReason::OverlappingPaths);
        CHECK(conflict.path == destination);
        CHECK(std::get<FilePreview>(plan.Value().entries.at(1)).after == "sibling");
    }
    CHECK(workspace.documents.Snapshot(identity.instance).Value().SharesStateWith(draft.Value()));
    CHECK_FALSE(std::filesystem::exists(directory));
}

TEST_CASE("Workspace plans enforce aggregate source and preview reservations", "[editor][proposal][plan]") {
    Workspace workspace;
    const std::array paths{Path("src/a.cpp"), Path("src/b.cpp")};
    Limits limits;
    limits.maximumTextBytes = 8;
    limits.maximumTotalTextBytes = 12;
    SECTION("source hashing is bounded before building previews") {
        const auto a = workspace.Open("src/a.cpp", "abcdef");
        const auto b = workspace.Open("src/b.cpp", "abcdef", 2);
        const auto proposal = workspace.Build({DeleteFile{FileBase::Capture(a).Value()}, DeleteFile{FileBase::Capture(b).Value()}});
        const std::array observations{SourcePathObservation{paths[0], a}, SourcePathObservation{paths[1], b}};
        CHECK(PlanWorkspaceEdits(proposal, workspace.policy, observations, limits).ErrorValue().code.Value() ==
              Errors::Bounds.code.Value());
    }
    SECTION("the preview cap covers all result strings") {
        const auto proposal = workspace.Build({CreateFile{paths[0], "abcdefgh"}, CreateFile{paths[1], "abcdefgh"}});
        const std::array observations{SourcePathObservation{paths[0], SourcePathState::Absent},
                                      SourcePathObservation{paths[1], SourcePathState::Absent}};
        CHECK(PlanWorkspaceEdits(proposal, workspace.policy, observations, limits).ErrorValue().code.Value() ==
              Errors::Bounds.code.Value());
    }
}
